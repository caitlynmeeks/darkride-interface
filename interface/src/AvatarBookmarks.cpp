//
//  AvatarBookmarks.cpp
//  interface/src
//
//  Created by Triplelexx on 23/03/17.
//  Copyright 2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "AvatarBookmarks.h"

#include <QAction>
#include <QInputDialog>
#include <QMessageBox>
#include <QStandardPaths>
#include <QQmlContext>
#include <QList>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QThread>
#include <QtCore/QTimer>

#include <functional>

#include <AccountManager.h>
#include <NetworkingConstants.h>

#include <shared/QtHelpers.h>
#include <SettingHandle.h>
#include <Application.h>
#include <OffscreenUi.h>
#include <PathUtils.h>
#include <avatar/AvatarManager.h>
#include <EntityItemID.h>
#include <EntityTree.h>
#include <ModelEntityItem.h>
#include <PhysicalEntitySimulation.h>
#include <EntityEditPacketSender.h>
#include <PlainScriptValue.h>
#include <ScriptCaller.h>

#include "MainWindow.h"
#include "InterfaceLogging.h"
#include "editor/ui/UserFiles.h"

#include "QVariantGLM.h"

#include <QtQuick/QQuickWindow>
#include <memory>

void addAvatarEntities(const QVariantList& avatarEntities) {
    auto nodeList = DependencyManager::get<NodeList>();
    const QUuid myNodeID = nodeList->getSessionUUID();
    EntityTreePointer entityTree = DependencyManager::get<EntityTreeRenderer>()->getTree();
    if (!entityTree) {
        return;
    }
    EntitySimulationPointer entitySimulation = entityTree->getSimulation();
    PhysicalEntitySimulationPointer physicalEntitySimulation = std::static_pointer_cast<PhysicalEntitySimulation>(entitySimulation);
    EntityEditPacketSender* entityPacketSender = physicalEntitySimulation->getPacketSender();
    for (int index = 0; index < avatarEntities.count(); index++) {
        const QVariantMap& avatarEntityProperties = avatarEntities.at(index).toMap();
        QVariant variantProperties = avatarEntityProperties["properties"];
        QVariantMap asMap = variantProperties.toMap();
        EntityItemProperties entityProperties;
        entityProperties.copyFromScriptValue(PlainScriptValue::fromVariant(asMap), false);

        entityProperties.setParentID(myNodeID);
        entityProperties.setEntityHostType(entity::HostType::AVATAR);
        entityProperties.setOwningAvatarID(myNodeID);
        entityProperties.markAllChanged();

        EntityItemID id = EntityItemID(QUuid::createUuid());
        bool success = true;
        entityTree->withWriteLock([&entityTree, id, &entityProperties, &success] {
            EntityItemPointer entity = entityTree->addEntity(id, entityProperties);
            if (entity) {
                if (entityProperties.queryAACubeRelatedPropertyChanged()) {
                    // due to parenting, the server may not know where something is in world-space, so include the bounding cube.
                    bool success;
                    AACube queryAACube = entity->getQueryAACube(success);
                    if (success) {
                        entityProperties.setQueryAACube(queryAACube);
                    }
                }

                entity->setLastBroadcast(usecTimestampNow());
                if (entityProperties.getDynamic()) {
                    // since we're creating a dynamic object we volunteer immediately to own its simulation
                    entity->upgradeScriptSimulationPriority(VOLUNTEER_SIMULATION_PRIORITY);
                }
                entityProperties.setLastEdited(entity->getLastEdited());
            } else {
                qCDebug(entities) << "AvatarEntitiesBookmark failed to add new Entity to local Octree";
                success = false;
            }
        });

        if (success) {
            entityPacketSender->queueEditEntityMessage(PacketType::EntityAdd, entityTree, id, entityProperties);
        }
    }
}

AvatarBookmarks::AvatarBookmarks() {
    QDir directory(PathUtils::getAppDataPath());
    if (!directory.exists()) {
        directory.mkpath(".");
    }

    _bookmarksFilename = PathUtils::getAppDataPath() + "/" + AVATARBOOKMARKS_FILENAME;
    if(!QFile::exists(_bookmarksFilename)) {
        auto defaultBookmarksFilename = PathUtils::resourcesPath() + QString("avatar/bookmarks") + "/" + AVATARBOOKMARKS_FILENAME;
        if (!QFile::exists(defaultBookmarksFilename)) {
            qDebug() << defaultBookmarksFilename << "doesn't exist!";
        }

        if (!QFile::copy(defaultBookmarksFilename, _bookmarksFilename)) {
            qDebug() << "failed to copy" << defaultBookmarksFilename << "to" << _bookmarksFilename;
        } else {
            QFile bookmarksFile(_bookmarksFilename);
            bookmarksFile.setPermissions(bookmarksFile.permissions() | QFile::WriteUser);
        }
    }
    readFromFile();

    // the username is known once the profile is in (at start for a saved sign-in, or at sign-in)
    if (auto accountManager = DependencyManager::get<AccountManager>()) {
        connect(accountManager.data(), &AccountManager::usernameChanged, this, [this] { useStableLinks(); });
        connect(accountManager.data(), &AccountManager::logoutComplete, this, [this] { _stableLinksDoneFor.clear(); });
    }
    QTimer::singleShot(0, this, [this] { useStableLinks(); });
}

void AvatarBookmarks::addBookmark(const QString& bookmarkName) {
    if (QThread::currentThread() != thread()) {
        BLOCKING_INVOKE_METHOD(this, "addBookmark", Q_ARG(QString, bookmarkName));
        return;
    }
    QVariantMap bookmark = getAvatarDataToBookmark();
    insert(bookmarkName, bookmark);

    emit bookmarkAdded(bookmarkName);
}

// The Avatar panel's star on an avatar that isn't worn (Darkride, 2026-11-08): its link alone, at scale 1, with no
// wearables, so wearing it later keeps the wearables worn then (the panel wears such a favourite by its link, not
// through loadBookmark, which replaces them). Never over another favourite of the same name. A world's script gets a
// stand-in for this object (ScriptApiPolicy); the check here is read before any hop to another thread, which would
// lose the caller's mark (ScriptCaller).
bool AvatarBookmarks::addBookmarkForLink(const QString& bookmarkName, const QString& avatarUrl) {
    if (ScriptCaller::isWorld()) {
        qCDebug(interfaceapp) << "AvatarBookmarks.addBookmarkForLink refused: a world's script";
        return false;
    }
    if (QThread::currentThread() != thread()) {
        bool added = false;
        BLOCKING_INVOKE_METHOD(this, "addBookmarkForLink", Q_RETURN_ARG(bool, added), Q_ARG(QString, bookmarkName),
                               Q_ARG(QString, avatarUrl));
        return added;
    }
    const QString url = avatarUrl.trimmed();
    if (bookmarkName.trimmed().isEmpty() || url.isEmpty() || contains(bookmarkName)) {
        return false;
    }
    QVariantMap bookmark;
    bookmark.insert(ENTRY_VERSION, AVATAR_BOOKMARK_VERSION);
    bookmark.insert(ENTRY_AVATAR_URL, url);
    bookmark.insert(ENTRY_AVATAR_SCALE, 1.0f);
    insert(bookmarkName, bookmark);

    emit bookmarkAdded(bookmarkName);
    return contains(bookmarkName);
}

void AvatarBookmarks::saveBookmark(const QString& bookmarkName) {
    if (QThread::currentThread() != thread()) {
        BLOCKING_INVOKE_METHOD(this, "saveBookmark", Q_ARG(QString, bookmarkName));
        return;
    }
    if (contains(bookmarkName)) {
        QVariantMap bookmark = getAvatarDataToBookmark();
        insert(bookmarkName, bookmark);
    }
}

void AvatarBookmarks::removeBookmark(const QString& bookmarkName) {
    if (QThread::currentThread() != thread()) {
        BLOCKING_INVOKE_METHOD(this, "removeBookmark", Q_ARG(QString, bookmarkName));
        return;
    }

    remove(bookmarkName);
    emit bookmarkDeleted(bookmarkName);
}

void AvatarBookmarks::deleteBookmark() {
}

void AvatarBookmarks::updateAvatarEntities(const QVariantList &avatarEntities) {
    auto myAvatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    auto currentAvatarEntities = myAvatar->getAvatarEntityDataNonDefault();
    std::set<QUuid> newAvatarEntities;

    // Update or add all the new avatar entities
    for (auto& avatarEntityVariant : avatarEntities) {
        auto avatarEntityVariantMap = avatarEntityVariant.toMap();
        auto idItr = avatarEntityVariantMap.find("id");
        if (idItr != avatarEntityVariantMap.end()) {
            auto propertiesItr = avatarEntityVariantMap.find("properties");
            if (propertiesItr != avatarEntityVariantMap.end()) {
                EntityItemID id = idItr.value().toUuid();
                newAvatarEntities.insert(id);
                // the properties come from a script or a bookmark as a map; a JSON document is taken as it is
                const QVariant& properties = propertiesItr.value();
                const QJsonDocument propertiesDocument = properties.userType() == QMetaType::QJsonDocument
                    ? properties.toJsonDocument() : QJsonDocument::fromVariant(properties);
                myAvatar->updateAvatarEntity(id, propertiesDocument.toJson(QJsonDocument::Compact));
            }
        }
    }

    // Remove any old entities not in the new list
    for (auto& avatarEntityID : currentAvatarEntities.keys()) {
        if (newAvatarEntities.find(avatarEntityID) == newAvatarEntities.end()) {
            myAvatar->removeWornAvatarEntity(avatarEntityID);
        }
    }
}

/**jsdoc
 * Details of an avatar bookmark.
 * @typedef {object} AvatarBookmarks.BookmarkData
 * @property {number} version - The version of the bookmark data format.
 * @property {string} avatarUrl - The URL of the avatar model.
 * @property {number} avatarScale - The target scale of the avatar.
 * @property {Array<Object<"properties",Entities.EntityProperties>>} [avatarEntites] - The avatar entities included with the 
 *     bookmark.
 * @property {AttachmentData[]} [attachments] - The attachments included with the bookmark.
 *     <p class="important">Deprecated: Use avatar entities instead.
 */

void AvatarBookmarks::loadBookmark(const QString& bookmarkName) {
    if (QThread::currentThread() != thread()) {
        BLOCKING_INVOKE_METHOD(this, "loadBookmark", Q_ARG(QString, bookmarkName));
        return;
    }

    auto bookmarkEntry = _bookmarks.find(bookmarkName);

    if (bookmarkEntry != _bookmarks.end()) {
        QVariantMap bookmark = bookmarkEntry.value().toMap();
        if (bookmark.empty()) { // compatibility with bookmarks like this: "Wooden Doll": "http://mpassets.highfidelity.com/7fe80a1e-f445-4800-9e89-40e677b03bee-v1/mannequin.fst?noDownload=false",
            auto avatarUrl = bookmarkEntry.value().toString();
            if (!avatarUrl.isEmpty()) {
                bookmark.insert(ENTRY_AVATAR_URL, avatarUrl);
            }
        }

        if (!bookmark.empty()) {
            auto myAvatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
            auto treeRenderer = DependencyManager::get<EntityTreeRenderer>();
            EntityTreePointer entityTree = treeRenderer ? treeRenderer->getTree() : nullptr;

            // Once the skeleton URL has been loaded, add the Avatar Entities.
            // We have to wait, because otherwise the avatar entities will try to get attached to the joints
            // of the *current* avatar at first. But the current avatar might have a different joints scheme
            // from the new avatar, and that would cause the entities to be attached to the wrong joints.

            std::shared_ptr<QMetaObject::Connection> connection1 = std::make_shared<QMetaObject::Connection>();
            *connection1 = connect(myAvatar.get(), &MyAvatar::onLoadComplete, [this, bookmark, bookmarkName, myAvatar, connection1]() {
                qCDebug(interfaceapp) << "Finish loading avatar bookmark" << bookmarkName;
                QObject::disconnect(*connection1);
                myAvatar->clearWornAvatarEntities();
                const float& qScale = bookmark.value(ENTRY_AVATAR_SCALE, 1.0f).toFloat();
                myAvatar->setAvatarScale(qScale);
                QList<QVariant> attachments = bookmark.value(ENTRY_AVATAR_ATTACHMENTS, QList<QVariant>()).toList();
                myAvatar->setAttachmentsVariant(attachments);
                QVariantList avatarEntities = bookmark.value(ENTRY_AVATAR_ENTITIES, QVariantList()).toList();
                addAvatarEntities(avatarEntities);
                emit bookmarkLoaded(bookmarkName);
            });

            qCDebug(interfaceapp) << "Start loading avatar bookmark" << bookmarkName;

            const QString& avatarUrl = bookmark.value(ENTRY_AVATAR_URL, "").toString();
            myAvatar->useFullAvatarURL(avatarUrl);
        }
    }
}

namespace {
// Path links into the user's own files that a listing had no file for (a favourite of a file deleted or moved away
// since), per account: a start or sign-in with only those left asks for no listing. Looked for again after a week.
const qint64 NOT_FOUND_KEPT_MSECS = 7 * 24 * 60 * 60 * 1000LL;
QStringList notFoundSettingPath(const QString& me) {
    return { "private", "avatarBookmarks", "stableLinksNotFound",
             QString(QCryptographicHash::hash(me.toUtf8(), QCryptographicHash::Md5).toHex()) };
}
// a path link as UserFiles::withStableLinks records one it has no file for: without punctuation that ends a sentence
QString withoutTrailingPunctuation(QString link) {
    static const QString TRAILING = QStringLiteral(".,;:!?)]}");
    while (!link.isEmpty() && TRAILING.contains(link.back())) {
        link.chop(1);
    }
    return link;
}
}

void AvatarBookmarks::useStableLinks() {
    auto accountManager = DependencyManager::get<AccountManager>();
    if (!accountManager || !accountManager->isLoggedIn()) {
        return;
    }
    const QString me = accountManager->getAccountInfo().getUsername().toLower();
    if (me.isEmpty() || _stableLinksDoneFor == me) {
        return;
    }
    _stableLinksDoneFor = me;
    // a favourite with a link into the user's own files by path: only then is the listing fetched. The files host
    // with any port (a local metaverse's files host has one), as withStableLinks compares hosts without ports
    const QRegularExpression ownPathLink(
        "https?://" + QRegularExpression::escape("files." + NetworkingConstants::METAVERSE_SERVER_URL().host()) +
            "(:\\d+)?/" + QRegularExpression::escape(me) + "/[^\\s\"'<>\\\\]*",
        QRegularExpression::CaseInsensitiveOption);
    QSet<QString> notFound;
    {
        Setting::Handle<QString> notFoundSetting(notFoundSettingPath(me), QString());
        const QJsonObject kept = QJsonDocument::fromJson(notFoundSetting.get().toUtf8()).object();
        const qint64 at = (qint64)kept.value("at").toDouble();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (at > 0 && at <= now && now - at < NOT_FOUND_KEPT_MSECS) {
            for (const QJsonValue& link : kept.value("links").toArray()) {
                notFound.insert(link.toString());
            }
        }
    }
    bool any = false;
    std::function<void(const QVariant&)> look = [&](const QVariant& value) {
        if (any) {
            return;
        }
        if (value.userType() == QMetaType::QVariantMap) {
            for (const QVariant& inner : value.toMap()) {
                look(inner);
            }
        } else if (value.userType() == QMetaType::QVariantList) {
            for (const QVariant& inner : value.toList()) {
                look(inner);
            }
        } else if (value.userType() == QMetaType::QString) {
            auto links = ownPathLink.globalMatch(value.toString());
            while (links.hasNext() && !any) {
                any = !notFound.contains(withoutTrailingPunctuation(links.next().captured(0)));
            }
        }
    };
    for (const QVariant& bookmark : _bookmarks) {
        look(bookmark);
    }
    if (!any) {
        return;
    }

    auto files = new UserFiles(this);
    connect(files, &UserFiles::listingFailed, this, [this, files](const QString&) {
        files->deleteLater();
        _stableLinksDoneFor.clear();   // tried again at the next sign-in or start
    });
    connect(files, &UserFiles::listed, this, [this, files, me] {
        files->deleteLater();
        if (!files->hasListing()) {
            return;
        }
        // the account changed while the listing was on its way: that listing is another user's files
        auto accountManager = DependencyManager::get<AccountManager>();
        if (!accountManager || !accountManager->isLoggedIn() ||
            accountManager->getAccountInfo().getUsername().toLower() != me) {
            if (_stableLinksDoneFor == me) {
                _stableLinksDoneFor.clear();
            }
            return;
        }
        int rewritten = 0;
        QStringList missing;   // a link to a file no longer in My Files stays as it is
        // every text in a favourite (the avatar's link, its wearables' models and textures), other types kept as they are
        std::function<QVariant(const QVariant&)> stable = [&](const QVariant& value) -> QVariant {
            if (value.userType() == QMetaType::QVariantMap) {
                QVariantMap map = value.toMap();
                for (auto it = map.begin(); it != map.end(); ++it) {
                    it.value() = stable(it.value());
                }
                return map;
            }
            if (value.userType() == QMetaType::QVariantList) {
                QVariantList list = value.toList();
                for (QVariant& inner : list) {
                    inner = stable(inner);
                }
                return list;
            }
            if (value.userType() == QMetaType::QString) {
                int found = 0;
                const QString text = files->withStableLinks(value.toString(), found, missing);
                if (found > 0) {
                    rewritten += found;
                    return text;
                }
            }
            return value;
        };
        for (const QString& name : _bookmarks.keys()) {
            const int before = rewritten;
            const QVariant updated = stable(_bookmarks.value(name));
            if (rewritten > before) {
                insert(name, updated);   // saved to the favourites' file
            }
        }
        if (rewritten > 0) {
            qCDebug(interfaceapp) << "Favorites:" << rewritten << "links to your own files now use their stable (id) links";
        }
        Setting::Handle<QString> notFoundSetting(notFoundSettingPath(me), QString());
        if (missing.isEmpty()) {
            notFoundSetting.remove();
        } else {
            QJsonObject kept;
            kept["links"] = QJsonArray::fromStringList(missing);
            kept["at"] = (double)QDateTime::currentMSecsSinceEpoch();
            notFoundSetting.set(QString::fromUtf8(QJsonDocument(kept).toJson(QJsonDocument::Compact)));
        }
    });
    files->refresh();
}

void AvatarBookmarks::readFromFile() {
    // migrate old avatarbookmarks.json, used to be in 'local' folder on windows
    QString oldConfigPath = PathUtils::getAppLocalDataPath() + AVATARBOOKMARKS_FILENAME;
    QFile oldConfig(oldConfigPath);

    // I imagine that in a year from now, this code for migrating (as well as the two lines above)
    // may be removed since all bookmarks should have been migrated by then
    // - Robbie Uvanni (6.8.2017)
    if (oldConfig.exists()) {
        if (QDir().rename(oldConfigPath, _bookmarksFilename)) {
            qCDebug(interfaceapp) << "Successfully migrated" << AVATARBOOKMARKS_FILENAME;
        } else {
            qCDebug(interfaceapp) << "Failed to migrate" << AVATARBOOKMARKS_FILENAME;
        }
    }

    Bookmarks::readFromFile();
}

QVariantMap AvatarBookmarks::getBookmark(const QString &bookmarkName)
{
    if (QThread::currentThread() != thread()) {
        QVariantMap result;
        BLOCKING_INVOKE_METHOD(this, "getBookmark", Q_RETURN_ARG(QVariantMap, result), Q_ARG(QString, bookmarkName));
        return result;
    }

    QVariantMap bookmark;

    auto bookmarkEntry = _bookmarks.find(bookmarkName);

    if (bookmarkEntry != _bookmarks.end()) {
        bookmark = bookmarkEntry.value().toMap();
    }

    return bookmark;
}

QVariantMap AvatarBookmarks::getAvatarDataToBookmark() {
    auto myAvatar = DependencyManager::get<AvatarManager>()->getMyAvatar();

    const QString& avatarUrl = myAvatar->getSkeletonModelURL().toString();
    const QVariant& avatarScale = myAvatar->getAvatarScale();

    // If Avatar attachments ever change, this is where to update them, when saving remember to also append to AVATAR_BOOKMARK_VERSION
    QVariantMap bookmark;
    bookmark.insert(ENTRY_VERSION, AVATAR_BOOKMARK_VERSION);
    bookmark.insert(ENTRY_AVATAR_URL, avatarUrl);
    bookmark.insert(ENTRY_AVATAR_SCALE, avatarScale);

    QVariantList wearableEntities;
    auto treeRenderer = DependencyManager::get<EntityTreeRenderer>();
    EntityTreePointer entityTree = treeRenderer ? treeRenderer->getTree() : nullptr;

    if (entityTree) {
        PlainScriptEngine scriptEngine;
        auto avatarEntities = myAvatar->getAvatarEntityDataNonDefault();
        for (auto entityID : avatarEntities.keys()) {
            auto entity = entityTree->findEntityByID(entityID);
            if (!entity || !isWearableEntity(entity)) {
                continue;
            }

            QVariantMap avatarEntityData;

            EncodeBitstreamParams params;
            auto desiredProperties = entity->getEntityProperties(params);
            desiredProperties += PROP_LOCAL_POSITION;
            desiredProperties += PROP_LOCAL_ROTATION;
            desiredProperties -= PROP_JOINT_ROTATIONS_SET;
            desiredProperties -= PROP_JOINT_ROTATIONS;
            desiredProperties -= PROP_JOINT_TRANSLATIONS_SET;
            desiredProperties -= PROP_JOINT_TRANSLATIONS;

            EntityItemProperties entityProperties = entity->getProperties(desiredProperties);
            avatarEntityData["properties"] = entityProperties.copyToScriptValue(&scriptEngine, false).toVariant();
            wearableEntities.append(QVariant(avatarEntityData));
        }
    }
    bookmark.insert(ENTRY_AVATAR_ENTITIES, wearableEntities);
    return bookmark;
}
