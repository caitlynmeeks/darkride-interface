//
//  EntityClipboard.cpp
//  interface/src
//
//  The entities' clipboard (see EntityClipboard.h). The code of Application's exportEntities, importEntities and
//  pasteEntities, with Application reached through qApp for the world's entities, the window and the entity edit
//  packet sender.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "EntityClipboard.h"

#include <AddressManager.h>
#include <ContentAddresses.h>
#include <MainWindow.h>
#include <ScriptNetworkPolicy.h>

#include "Application.h"
#include "avatar/AvatarManager.h"
#include "InterfaceLogging.h"

// Application's getMyAvatar is private; this is the same call
static std::shared_ptr<MyAvatar> getMyAvatar() {
    return DependencyManager::get<AvatarManager>()->getMyAvatar();
}

// The world is a file on this computer opened as a world of its own (no domain server, never a domain world): the
// visitor's own, as its file's addresses are (DomainSession::prepareServerlessDomainContents). A world from a link
// (http, atp) isn't.
static bool worldIsAFileHere() {
    return qApp->isServerlessMode() &&
           ContentAddresses::isOnThisComputer(DependencyManager::get<AddressManager>()->getDomainURL().toString());
}

EntityClipboard::EntityClipboard() : _tree(new EntityTree()) {
    _tree->createRootElement();
}

void EntityClipboard::shutdown() {
    _tree->eraseAllOctreeElements();
    _tree.reset();
}

bool EntityClipboard::exportEntities(const QString& filename,
                                     const QVector<QUuid>& entityIDs,
                                     const glm::vec3* givenOffset) {
    QHash<EntityItemID, EntityItemPointer> entities;

    auto nodeList = DependencyManager::get<NodeList>();
    const QUuid myAvatarID = nodeList->getSessionUUID();

    auto entityTree = qApp->getEntities()->getTree();
    auto exportTree = std::make_shared<EntityTree>();
    exportTree->setMyAvatar(getMyAvatar());
    exportTree->createRootElement();
    glm::vec3 root(TREE_SCALE, TREE_SCALE, TREE_SCALE);
    bool success = true;
    entityTree->withReadLock([entityIDs, entityTree, givenOffset, myAvatarID, &root, &entities, &success, &exportTree] {
        for (auto entityID : entityIDs) { // Gather entities and properties.
            auto entityItem = entityTree->findEntityByEntityItemID(entityID);
            if (!entityItem) {
                qCWarning(interfaceapp) << "Skipping export of" << entityID << "that is not in scene.";
                continue;
            }

            if (!givenOffset) {
                EntityItemID parentID = entityItem->getParentID();
                bool parentIsAvatar = (parentID == AVATAR_SELF_ID || parentID == myAvatarID);
                if (!parentIsAvatar && (parentID.isInvalidID() ||
                                        !entityIDs.contains(parentID) ||
                                        !entityTree->findEntityByEntityItemID(parentID))) {
                    // If parent wasn't selected, we want absolute position, which isn't in properties.
                    auto position = entityItem->getWorldPosition();
                    root.x = glm::min(root.x, position.x);
                    root.y = glm::min(root.y, position.y);
                    root.z = glm::min(root.z, position.z);
                }
            }
            entities[entityID] = entityItem;
        }

        if (entities.size() == 0) {
            success = false;
            return;
        }

        if (givenOffset) {
            root = *givenOffset;
        }
        for (EntityItemPointer& entityDatum : entities) {
            auto properties = entityDatum->getProperties();
            EntityItemID parentID = properties.getParentID();
            bool parentIsAvatar = (parentID == AVATAR_SELF_ID || parentID == myAvatarID);
            if (parentIsAvatar) {
                properties.setParentID(AVATAR_SELF_ID);
            } else {
                if (parentID.isInvalidID()) {
                    properties.setPosition(properties.getPosition() - root);
                } else if (!entities.contains(parentID)) {
                    entityDatum->globalizeProperties(properties, "Parent %3 of %2 %1 is not selected for export.", -root);
                } // else valid parent -- don't offset
            }
            exportTree->addEntity(entityDatum->getEntityItemID(), properties);
        }
    });
    if (success) {
        success = exportTree->writeToJSONFile(filename.toLocal8Bit().constData());

        // restore the main window's active state
        qApp->getWindow()->activateWindow();
    }
    return success;
}

bool EntityClipboard::exportEntities(const QString& filename, float x, float y, float z, float scale) {
    glm::vec3 center(x, y, z);
    glm::vec3 minCorner = center - vec3(scale);
    float cubeSize = scale * 2;
    AACube boundingCube(minCorner, cubeSize);
    QVector<QUuid> entities;
    auto entityTree = qApp->getEntities()->getTree();
    entityTree->withReadLock([&] {
        entityTree->evalEntitiesInCube(boundingCube, PickFilter(), entities);
    });
    return exportEntities(filename, entities, &center);
}

bool EntityClipboard::importEntities(const QString& urlOrFilename, const bool isObservable, const qint64 callerId) {
    bool success = false;
    _tree->withWriteLock([&] {
        _tree->eraseAllOctreeElements();

        // an import follows the world's rule: into a world that isn't local, an address naming a file on this
        // computer is emptied with a warning (it would show to no one else); a local world keeps it. So does a world
        // that is a file here, for a file from this computer: both are the visitor's own, as the world file's own
        // addresses are. Only the visitor imports: a world's scripts have no Clipboard (ScriptApiPolicy). Under the
        // strict network rule (DARKRIDE_SCRIPT_NETWORK_STRICT=1) every world counts as remote, as for the main tree
        bool refuses = qApp->getEntities()->getTree()->refusesContentFromThisComputer();
        const bool fromHere = ContentAddresses::isOnThisComputer(urlOrFilename);
        const bool worldHere = refuses && worldIsAFileHere();
        const bool strict = ScriptNetworkPolicy::isStrict();
        if (worldHere && fromHere && !strict) {
            refuses = false;
        }
        // the reason that still holds without the strict rule comes first: a file from a link
        _lastImportWhy = !worldHere ? LeftOutWhy::WorldElsewhere : !fromHere ? LeftOutWhy::FromLink : LeftOutWhy::Strict;
        _tree->setRefusesContentFromThisComputer(refuses);
        _tree->takeRefusedAddressesCount();   // counted for this import only

        // FIXME: readFromURL() can take over the main event loop which may cause problems, especially if downloading the JSON 
        // from the Web.
        success = _tree->readFromURL(urlOrFilename, isObservable, callerId, true);
        if (success) {
            _tree->reaverageOctreeElements();
        }
        _lastImportLeftOut = _tree->takeRefusedAddressesCount();
    });
    return success;
}

QString EntityClipboard::leftOutWords(const QString& name) const {
    const int count = _lastImportLeftOut;
    if (count <= 0) {
        return QString();
    }
    // what happened, why, what to do next (team/mary/brand/ui-language/ERROR-MESSAGES.md; mary's words, 11-17). The
    // count is of addresses, so the words say addresses: one model used twice counts twice
    const bool one = count == 1;
    const QString uses = one ? QString("uses 1 address that points to a file on this computer")
                             : QString("uses %1 addresses that point to files on this computer").arg(count);
    const QString those = one ? QString("that address") : QString("those addresses");
    const QString was = one ? QString("was") : QString("were");
    const QString theFiles = one ? QString("the file") : QString("the files");
    if (_lastImportWhy == LeftOutWhy::FromLink) {
        return QString("%1 came from a web address and %2. A file from a web address can't load files from this "
                       "computer, so %3 %4 left out. Save %1 on this computer and import it from there, or put %5 "
                       "online (in Assets, or at a web address) and use %3.")
            .arg(name, uses, those, was, theFiles);
    }
    if (_lastImportWhy == LeftOutWhy::Strict) {
        return QString("%1 %2. The strict network setting is on (DARKRIDE_SCRIPT_NETWORK_STRICT), so every world counts "
                       "as online and %3 %4 left out. Put %5 online (in Assets, or at a web address), or start Darkride "
                       "without that setting.")
            .arg(name, uses, those, was, theFiles);
    }
    return QString("%1 %2. A world that's online can only load files that are online too, so %3 %4 left out. Put %5 "
                   "online (in Assets, or at a web address) and use %3.")
        .arg(name, uses, those, was, theFiles);
}

QVector<EntityItemID> EntityClipboard::pasteEntities(const QString& entityHostType, float x, float y, float z) {
    return _tree->sendEntities(qApp->getEntityEditPacketSender(), qApp->getEntities()->getTree(), entityHostType, x, y, z);
}
