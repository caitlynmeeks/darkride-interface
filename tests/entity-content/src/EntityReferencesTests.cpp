//
//  EntityReferencesTests.cpp
//  tests/entity-content/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Entity references (EntityReferences): the table, the remap a copy uses, and a paste through the clipboard's path
//  (EntityTree::sendEntities): a car copied with its Track rides the copy, one copied alone keeps the original.
//

#include "EntityReferencesTests.h"

#include <QtCore/QJsonDocument>

#include <AddressManager.h>
#include <DependencyManager.h>
#include <EntityItemProperties.h>
#include <EntityReferences.h>
#include <EntityTree.h>
#include <NodeList.h>
#include <SpatialParentFinder.h>

QTEST_GUILESS_MAIN(EntityReferencesTests)

namespace {

const QUuid TRACK("{7a1c0000-0000-4000-8000-000000000001}");
const QUuid CAR("{7a1c0000-0000-4000-8000-000000000002}");
const QUuid OTHER_CAR("{7a1c0000-0000-4000-8000-000000000003}");
const QUuid SEAT("{7a1c0000-0000-4000-8000-000000000004}");
const QUuid OUTSIDE_TRACK("{7a1c0000-0000-4000-8000-0000000000ff}");

// a tree finds parents through the app's finder; the test gives it one that looks in the tree
class TreeParentFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestablePointer found = entityTree ? entityTree->findByID(parentID) : SpatiallyNestablePointer();
        success = found != nullptr;
        return found;
    }
};

QString entityJson(const QUuid& id, const QString& type, const QString& name, const QString& more = QString()) {
    return QString("{\"id\":\"%1\",\"type\":\"%2\",\"name\":\"%3\"%4}")
        .arg(id.toString(), type, name, more.isEmpty() ? QString() : "," + more);
}

}  // namespace

void EntityReferencesTests::initTestCase() {
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>();
}

void EntityReferencesTests::testTable() {
    const EntityReference* parent = EntityReferences::find("parentID");
    const EntityReference* track = EntityReferences::find("trackID");
    QVERIFY(parent && track);
    QVERIFY(!EntityReferences::find("lastEditedBy"));      // an avatar's ID, not a reference a builder sets
    // a parent may be any entity, or an avatar; it keeps its own copy rules
    QVERIFY(EntityReferences::accepts(*parent, EntityTypes::Box));
    QVERIFY(EntityReferences::accepts(*parent, EntityTypes::Zone));
    QVERIFY(parent->avatarAllowed && parent->ownCopyRules);
    QVERIFY(EntityReferences::targetTypeNames(*parent).isEmpty());
    // a car's Track is a Track
    QVERIFY(EntityReferences::accepts(*track, EntityTypes::Track));
    QVERIFY(!EntityReferences::accepts(*track, EntityTypes::Box));
    QVERIFY(!EntityReferences::accepts(*track, EntityTypes::Unknown));
    QVERIFY(!track->avatarAllowed && !track->ownCopyRules);
    QCOMPARE(EntityReferences::targetTypeNames(*track), QStringList { "Track" });
    // the getter and setter are the property's
    EntityItemProperties properties;
    track->set(properties, TRACK);
    QCOMPARE(properties.getTrackID(), TRACK);
    QCOMPARE(track->get(properties), TRACK);
}

void EntityReferencesTests::testRemapCopied() {
    const QUuid trackCopy = QUuid::createUuid();
    const QUuid carCopy = QUuid::createUuid();
    const QHash<QUuid, QUuid> copies { { TRACK, trackCopy }, { CAR, carCopy } };

    // the target copied too: the copy's
    EntityItemProperties onCopied;
    onCopied.setTrackID(TRACK);
    onCopied.setParentID(CAR);
    EntityReferences::remapCopied(onCopied, copies);
    QCOMPARE(onCopied.getTrackID(), trackCopy);
    QCOMPARE(onCopied.getParentID(), CAR);           // parentID: the caller's own rules

    // a target outside the copy is kept; an empty reference stays empty (nothing asked)
    EntityItemProperties onOutside;
    onOutside.setTrackID(OUTSIDE_TRACK);
    EntityReferences::remapCopied(onOutside, copies);
    QCOMPARE(onOutside.getTrackID(), OUTSIDE_TRACK);
    EntityItemProperties empty;
    int asked = 0;
    EntityReferences::remapCopied(empty, [&asked](const QUuid&) { ++asked; return QUuid::createUuid(); });
    QCOMPARE(asked, 0);
    QVERIFY(empty.getTrackID().isNull());
    QVERIFY(!empty.trackIDChanged());
}

void EntityReferencesTests::testPasteKeepsACarOnItsCopiedTrack() {
    // the clipboard: a Track, a car on it with a seat, and a car on a Track that isn't copied
    const QString json = "{\"Version\":142,\"Entities\":[" +
        entityJson(CAR, "Box", "car", "\"trackID\":\"" + TRACK.toString() + "\"") + "," +
        entityJson(TRACK, "Track", "track") + "," +
        entityJson(OTHER_CAR, "Box", "other car", "\"trackID\":\"" + OUTSIDE_TRACK.toString() + "\"") + "," +
        entityJson(SEAT, "Box", "seat", "\"parentID\":\"" + CAR.toString() + "\"") + "]}";
    EntityTreePointer clipboard(new EntityTree());
    clipboard->createRootElement();
    clipboard->setIsServerlessMode(true);    // a paste adds to the other tree only: no packets
    QVariantMap clipboardMap = QJsonDocument::fromJson(json.toUtf8()).toVariant().toMap();
    QVERIFY(clipboard->readFromMap(clipboardMap));
    EntityTreePointer world(new EntityTree());
    world->createRootElement();

    // twice, as a second paste of the same clipboard makes new copies again
    for (int paste = 0; paste < 2; ++paste) {
        const QVector<EntityItemID> made = clipboard->sendEntities(nullptr, world, "local", 0.0f, 0.0f, 0.0f);
        QCOMPARE(made.size(), 4);
        QHash<QString, EntityItemPointer> copy;
        for (const EntityItemID& id : made) {
            EntityItemPointer entity = world->findEntityByEntityItemID(id);
            if (entity) {
                copy[entity->getName()] = entity;
            }
        }
        QCOMPARE(copy.size(), 4);
        const QUuid track = copy["track"]->getID();
        const QUuid car = copy["car"]->getID();
        QVERIFY(track != TRACK && car != CAR);
        QCOMPARE(copy["car"]->getTrackID(), track);                     // rides the copied Track
        QCOMPARE(copy["other car"]->getTrackID(), OUTSIDE_TRACK);       // keeps the Track it wasn't copied with
        QCOMPARE(QUuid(copy["seat"]->getParentID()), car);              // parentID as before
    }
    clipboard->eraseAllOctreeElements(false);
    world->eraseAllOctreeElements(false);
}
