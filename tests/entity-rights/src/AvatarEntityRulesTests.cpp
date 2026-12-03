//
//  AvatarEntityRulesTests.cpp
//  tests/entity-rights/src
//
//  Which entities another person's avatar may wear (AvatarEntityRules), as the avatar mixer and the app both judge
//  them: only the types on the list, every other one refused, one added later included; and a Material only on its
//  wearer or on one of the wearer's accepted worn entities, judged again whenever its parent changes.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AvatarEntityRulesTests.h"

#include <QtCore/QHash>

#include <AvatarEntityRules.h>
#include <EntityItem.h>
#include <EntityItemProperties.h>
#include <EntityTypes.h>
#include <SharedUtil.h>

QTEST_GUILESS_MAIN(AvatarEntityRulesTests)

using namespace avatar_entity_rules;

Q_DECLARE_METATYPE(EntityTypes::EntityType)
Q_DECLARE_METATYPE(avatar_entity_rules::Refusal)

namespace {

const QUuid WEARER("{6a1c1f0e-2b4d-4f43-9a51-0c6f1d7e2a01}");
const QUuid VIEWER("{0d3b5c71-8e2a-4c19-b6f4-7a9e2d1c5b02}");
const QUuid ANOTHER_AVATAR("{9f2e4a6c-1b3d-4e58-a7c9-3d5f7b1e9c03}");
const QUuid WORLD_ENTITY("{2c4e6a8b-0d1f-4a3c-9e5b-7f1d3b5a7c04}");
const QUuid WORN_MODEL("{7b9d1f3a-5c7e-4b20-8d4f-6a8c0e2b4d05}");
const QUuid WORN_MATERIAL("{4e6a8c0d-2f4b-4d61-a3c5-9b1d3f5a7e06}");
const QUuid LISTED_NOT_ACCEPTED("{1a3c5e7b-9d0f-4e82-b4d6-8c0e2a4b6d07}");

// the wearer's accepted worn entities: a Model and a Material; anything else (listed only, or no worn entity) is Unknown
EntityTypes::EntityType acceptedWorn(const QUuid& id) {
    if (id == WORN_MODEL) {
        return EntityTypes::Model;
    }
    if (id == WORN_MATERIAL) {
        return EntityTypes::Material;
    }
    return EntityTypes::Unknown;
}

}

void AvatarEntityRulesTests::everyType_data() {
    QTest::addColumn<EntityTypes::EntityType>("type");
    QTest::addColumn<Refusal>("refusal");

    // worn by another: kept
    QTest::newRow("Box") << EntityTypes::Box << Refusal::None;
    QTest::newRow("Sphere") << EntityTypes::Sphere << Refusal::None;
    QTest::newRow("Shape") << EntityTypes::Shape << Refusal::None;
    QTest::newRow("Model") << EntityTypes::Model << Refusal::None;
    QTest::newRow("Text") << EntityTypes::Text << Refusal::None;
    QTest::newRow("Image") << EntityTypes::Image << Refusal::None;
    QTest::newRow("Web") << EntityTypes::Web << Refusal::None;
    QTest::newRow("ParticleEffect") << EntityTypes::ParticleEffect << Refusal::None;
    QTest::newRow("PolyLine") << EntityTypes::PolyLine << Refusal::None;
    QTest::newRow("Material on its wearer") << EntityTypes::Material << Refusal::None;

    // refused
    QTest::newRow("Unknown") << EntityTypes::Unknown << Refusal::Type;
    QTest::newRow("Line") << EntityTypes::Line << Refusal::Type;
    QTest::newRow("RemovedPolyVox") << EntityTypes::RemovedPolyVox << Refusal::Type;
    QTest::newRow("Grid") << EntityTypes::Grid << Refusal::Type;
    QTest::newRow("Gizmo") << EntityTypes::Gizmo << Refusal::Type;
    QTest::newRow("Light") << EntityTypes::Light << Refusal::Type;
    QTest::newRow("Zone") << EntityTypes::Zone << Refusal::Type;
    QTest::newRow("Terrain") << EntityTypes::Terrain << Refusal::Type;
    QTest::newRow("Track") << EntityTypes::Track << Refusal::Type;
}

void AvatarEntityRulesTests::everyType() {
    QFETCH(EntityTypes::EntityType, type);
    QFETCH(Refusal, refusal);
    QCOMPARE(refusalFor(type, WEARER, WEARER, acceptedWorn), refusal);
    QCOMPARE(typeMayBeWornByAnother(type), refusal == Refusal::None);
    QCOMPARE(mayBeWornByAnother(type, WEARER, WEARER, acceptedWorn), refusal == Refusal::None);
}

void AvatarEntityRulesTests::aTypeAddedLaterIsRefused() {
    // every type in the enum has a row above; a number past them stands for one added later
    QCOMPARE(int(EntityTypes::NUM_TYPES), int(EntityTypes::Track) + 1);
    for (int type = EntityTypes::NUM_TYPES; type < EntityTypes::NUM_TYPES + 3; ++type) {
        QCOMPARE(refusalFor(EntityTypes::EntityType(type), WEARER, WEARER, acceptedWorn), Refusal::Type);
    }
    QCOMPARE(refusalFor(EntityTypes::EntityType(-1), WEARER, WEARER, acceptedWorn), Refusal::Type);
}

void AvatarEntityRulesTests::materialParent_data() {
    QTest::addColumn<QUuid>("parentID");
    QTest::addColumn<QUuid>("wearerID");
    QTest::addColumn<bool>("withAcceptedWorn");
    QTest::addColumn<Refusal>("refusal");       // for a Material
    QTest::addColumn<Refusal>("otherRefusal");  // for a Model on the same parent

    // kept for both
    QTest::newRow("the wearer's id") << WEARER << WEARER << true << Refusal::None << Refusal::None;
    QTest::newRow("AVATAR_SELF_ID, as sent") << AVATAR_SELF_ID << WEARER << true << Refusal::None << Refusal::None;
    QTest::newRow("one of the wearer's accepted worn models") << WORN_MODEL << WEARER << true << Refusal::None
                                                              << Refusal::None;
    QTest::newRow("the wearer's id, no worn list") << WEARER << WEARER << false << Refusal::None << Refusal::None;

    // kept for a Model only
    QTest::newRow("no parent") << QUuid() << WEARER << true << Refusal::MaterialParent << Refusal::None;
    QTest::newRow("another of the wearer's materials") << WORN_MATERIAL << WEARER << true << Refusal::MaterialParent
                                                       << Refusal::None;
    QTest::newRow("no parent, no wearer id") << QUuid() << QUuid() << true << Refusal::MaterialParent << Refusal::None;

    // refused for both
    QTest::newRow("another avatar") << ANOTHER_AVATAR << WEARER << true << Refusal::MaterialParent << Refusal::Parent;
    QTest::newRow("a world entity") << WORLD_ENTITY << WEARER << true << Refusal::MaterialParent << Refusal::Parent;
    QTest::newRow("the viewer's own avatar") << VIEWER << WEARER << true << Refusal::MaterialParent << Refusal::Parent;
    QTest::newRow("a worn entity listed, not accepted") << LISTED_NOT_ACCEPTED << WEARER << true
                                                        << Refusal::MaterialParent << Refusal::Parent;
    QTest::newRow("a worn model, no worn list") << WORN_MODEL << WEARER << false << Refusal::MaterialParent
                                                << Refusal::Parent;
}

void AvatarEntityRulesTests::materialParent() {
    QFETCH(QUuid, parentID);
    QFETCH(QUuid, wearerID);
    QFETCH(bool, withAcceptedWorn);
    QFETCH(Refusal, refusal);
    QFETCH(Refusal, otherRefusal);
    const AcceptedWornType accepted = withAcceptedWorn ? AcceptedWornType(acceptedWorn) : AcceptedWornType();
    QCOMPARE(refusalFor(EntityTypes::Material, parentID, wearerID, accepted), refusal);
    QCOMPARE(refusalFor(EntityTypes::Model, parentID, wearerID, accepted), otherRefusal);
}

void AvatarEntityRulesTests::aMaterialIsJudgedAgainWhenItsParentChanges() {
    // the same worn Material, as it arrives and after an update that moves it to a world entity, then back
    QCOMPARE(refusalFor(EntityTypes::Material, WEARER, WEARER, acceptedWorn), Refusal::None);
    QCOMPARE(refusalFor(EntityTypes::Material, WORLD_ENTITY, WEARER, acceptedWorn), Refusal::MaterialParent);
    QCOMPARE(refusalFor(EntityTypes::Material, ANOTHER_AVATAR, WEARER, acceptedWorn), Refusal::MaterialParent);
    QCOMPARE(refusalFor(EntityTypes::Material, WORN_MODEL, WEARER, acceptedWorn), Refusal::None);
}

void AvatarEntityRulesTests::aParentAcceptedLaterLetsTheMaterialIn() {
    // a Material that arrives before its parent model is refused until the model is accepted, then kept
    QHash<QUuid, EntityTypes::EntityType> accepted;
    const AcceptedWornType acceptedSoFar = [&](const QUuid& id) {
        return accepted.value(id, EntityTypes::Unknown);
    };
    QCOMPARE(refusalFor(EntityTypes::Material, WORN_MODEL, WEARER, acceptedSoFar), Refusal::MaterialParent);
    accepted.insert(WORN_MODEL, EntityTypes::Model);
    QCOMPARE(refusalFor(EntityTypes::Material, WORN_MODEL, WEARER, acceptedSoFar), Refusal::None);
    accepted.remove(WORN_MODEL);
    QCOMPARE(refusalFor(EntityTypes::Material, WORN_MODEL, WEARER, acceptedSoFar), Refusal::MaterialParent);
}

void AvatarEntityRulesTests::physicsRole_data() {
    QTest::addColumn<EntityTypes::EntityType>("type");
    QTest::addColumn<QString>("vehicleType");
    QTest::addColumn<bool>("frame");
    QTest::addColumn<QString>("userData");
    QTest::addColumn<bool>("onTrack");
    QTest::addColumn<bool>("role");
    QTest::addColumn<bool>("mayHave");

    // plays a part physics runs on every computer: refused when another person wears it
    QTest::newRow("a car") << EntityTypes::Box << "wheeled" << false << "" << false << true << true;
    QTest::newRow("a car's wheel") << EntityTypes::Shape << "wheel" << false << "" << false << true << true;
    QTest::newRow("an airship") << EntityTypes::Model << "airship" << false << "" << false << true << true;
    QTest::newRow("an aircraft") << EntityTypes::Box << "aircraft" << false << "" << false << true << true;
    QTest::newRow("a vehicle kind added later") << EntityTypes::Box << "hovercraft" << false << "" << false << true
                                                << true;
    QTest::newRow("a frame") << EntityTypes::Box << "none" << true << "" << false << true << true;
    QTest::newRow("a frame by its userData marker") << EntityTypes::Model << "none" << false << "{\"frame\": true}"
                                                    << false << true << true;
    QTest::newRow("a car on a track") << EntityTypes::Model << "none" << false << "" << true << true << true;

    // plays none
    QTest::newRow("a hat") << EntityTypes::Model << "none" << false << "" << false << false << false;
    QTest::newRow("userData without the marker") << EntityTypes::Box << "none" << false << "{\"colour\": 1}" << false
                                                 << false << false;
    QTest::newRow("the marker off") << EntityTypes::Box << "none" << false << "{\"frame\": false}" << false << false
                                    << true;
    QTest::newRow("'frame' in another key") << EntityTypes::Image << "none" << false << "{\"picture\": \"frame.png\"}"
                                            << false << false << true;
}

void AvatarEntityRulesTests::physicsRole() {
    QFETCH(EntityTypes::EntityType, type);
    QFETCH(QString, vehicleType);
    QFETCH(bool, frame);
    QFETCH(QString, userData);
    QFETCH(bool, onTrack);
    QFETCH(bool, role);
    QFETCH(bool, mayHave);

    EntityItemProperties properties;
    properties.setType(type);
    properties.getVehicle().setType(vehicleType);
    properties.setFrame(frame);
    properties.setUserData(userData);
    if (onTrack) {
        properties.setTrackID(QUuid("{3d5f7b9a-1c3e-4a50-b7d9-2e4a6c8e0a08}"));
    }

    QCOMPARE(mayHavePhysicsRole(properties), mayHave);
    EntityItemPointer entity = EntityTypes::constructBaseEntityItem(type, EntityItemID(QUuid::createUuid()), properties);
    QVERIFY(entity);
    QCOMPARE(hasPhysicsRole(*entity), role);
    // whatever plays a part is caught by the read of its properties first
    QVERIFY(!role || mayHave);
}

// the same versions as an app asks of them: through a stand-in, built only when the version could play a part; a type
// no stand-in can be built of counts as playing one
void AvatarEntityRulesTests::versionRole_data() {
    physicsRole_data();
    QTest::newRow("a frame of a type added later")
        << EntityTypes::EntityType(EntityTypes::NUM_TYPES + 1) << "none" << true << "" << false << true << true;
}

void AvatarEntityRulesTests::versionRole() {
    QFETCH(EntityTypes::EntityType, type);
    QFETCH(QString, vehicleType);
    QFETCH(bool, frame);
    QFETCH(QString, userData);
    QFETCH(bool, onTrack);
    QFETCH(bool, role);
    QFETCH(bool, mayHave);

    EntityItemProperties properties;
    properties.setType(type);
    properties.setParentID(WORN_MODEL);  // the stand-in has no parent, whatever the version names
    properties.getVehicle().setType(vehicleType);
    properties.setFrame(frame);
    properties.setUserData(userData);
    if (onTrack) {
        properties.setTrackID(QUuid("{3d5f7b9a-1c3e-4a50-b7d9-2e4a6c8e0a08}"));
    }
    QCOMPARE(mayHavePhysicsRole(properties), mayHave);
    QCOMPARE(versionHasPhysicsRole(properties), role);
}

// a type change under an id: only within the shape types, whose type follows their shape (ShapeEntityItem::setShape)
void AvatarEntityRulesTests::typeChange_data() {
    QTest::addColumn<EntityTypes::EntityType>("built");
    QTest::addColumn<EntityTypes::EntityType>("version");
    QTest::addColumn<bool>("allowed");

    QTest::newRow("Model, the same") << EntityTypes::Model << EntityTypes::Model << true;
    QTest::newRow("Material, the same") << EntityTypes::Material << EntityTypes::Material << true;
    QTest::newRow("Box to Sphere") << EntityTypes::Box << EntityTypes::Sphere << true;
    QTest::newRow("Sphere to Shape") << EntityTypes::Sphere << EntityTypes::Shape << true;
    QTest::newRow("Shape to Box") << EntityTypes::Shape << EntityTypes::Box << true;
    QTest::newRow("Box to Model") << EntityTypes::Box << EntityTypes::Model << false;
    QTest::newRow("Model to Box") << EntityTypes::Model << EntityTypes::Box << false;
    QTest::newRow("Text to Web") << EntityTypes::Text << EntityTypes::Web << false;
    QTest::newRow("Material to Shape") << EntityTypes::Material << EntityTypes::Shape << false;
    QTest::newRow("Sphere to Material") << EntityTypes::Sphere << EntityTypes::Material << false;
    QTest::newRow("Image to Zone") << EntityTypes::Image << EntityTypes::Zone << false;
    QTest::newRow("Box to a type added later")
        << EntityTypes::Box << EntityTypes::EntityType(EntityTypes::NUM_TYPES + 1) << false;
}

void AvatarEntityRulesTests::typeChange() {
    QFETCH(EntityTypes::EntityType, built);
    QFETCH(EntityTypes::EntityType, version);
    QFETCH(bool, allowed);
    QCOMPARE(typeChangeAllowed(built, version), allowed);
    QCOMPARE(typeChangeAllowed(version, built), allowed);
}

// the entity itself: a shape whose shape changes takes the new shape's type, under the same id
void AvatarEntityRulesTests::aShapesTypeFollowsItsShape() {
    EntityItemProperties box;
    box.setType(EntityTypes::Box);
    EntityItemPointer entity =
        EntityTypes::constructBaseEntityItem(EntityTypes::Box, EntityItemID(QUuid::createUuid()), box);
    QVERIFY(entity);
    QVERIFY(entity->getType() == EntityTypes::Box);
    EntityItemProperties sphere;
    sphere.setShape("Sphere");
    entity->setProperties(sphere);
    QVERIFY(entity->getType() == EntityTypes::Sphere);
    EntityItemProperties cylinder;
    cylinder.setShape("Cylinder");
    entity->setProperties(cylinder);
    QVERIFY(entity->getType() == EntityTypes::Shape);
}

void AvatarEntityRulesTests::refusalTextNamesTheRuleOnly() {
    QCOMPARE(refusalText(Refusal::None, EntityTypes::Model), QString());
    QCOMPARE(refusalText(Refusal::Type, EntityTypes::Zone), QString("Zone"));
    QCOMPARE(refusalText(Refusal::Type, EntityTypes::Light), QString("Light"));
    QCOMPARE(refusalText(Refusal::Type, EntityTypes::EntityType(EntityTypes::NUM_TYPES + 1)), QString("Unknown"));
    QCOMPARE(refusalText(Refusal::Parent, EntityTypes::Model), QString("a worn entity whose parent isn't its wearer"));
    QCOMPARE(refusalText(Refusal::MaterialParent, EntityTypes::Material),
             QString("a material whose parent isn't its wearer"));
    QCOMPARE(refusalText(Refusal::PhysicsRole, EntityTypes::Box), QString("a vehicle, a moving platform or a track car"));
}
