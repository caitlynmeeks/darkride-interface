//
//  FiniteEditTests.cpp
//  tests/entity-rights/src
//
//  The entity server takes only finite numbers in an edit: an edit or an add holding a NaN or an infinity in any float
//  property (a single float, a vector, a rotation, a cube, a list of them, inside a property group or not) is refused
//  as it is read, from every sender, and counted; the reader goes on to the edit's end, so that edit alone is refused
//  and the next one in its packet is read. The one named exception: the particle effect's start and finish colour,
//  alpha, radius and spin, where NaN means "not set" (an infinity is still refused), so a pasted particle effect is
//  taken as before. The edits go in as a client's app sends them (encoded, then read by the entity server's own
//  reader); a finite value of each kind is read back as sent, so no row passes because the value never reached the
//  reader.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "FiniteEditTests.h"

#include <functional>
#include <limits>
#include <vector>

#include <AddressManager.h>
#include <EntityItemProperties.h>
#include <EntityItemPropertiesMacros.h>
#include <EntityTree.h>
#include <EntityTypes.h>
#include <Node.h>
#include <NodeList.h>
#include <NodePermissions.h>
#include <ReceivedMessage.h>
#include <SharedUtil.h>
#include <SimpleEntitySimulation.h>
#include <SpatialParentFinder.h>
#include <StreamUtils.h>
#include <udt/PacketHeaders.h>

QTEST_GUILESS_MAIN(FiniteEditTests)

namespace {

using Permission = NodePermissions::Permission;

class TreeParentFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestablePointer found = entityTree ? entityTree->findByID(parentID) : SpatiallyNestablePointer();
        success = found != nullptr;
        return found;
    }
};

SharedNodePointer makeNode(std::initializer_list<Permission> rights, bool all = false) {
    SharedNodePointer node(new Node(QUuid::createUuid(), NodeType::Agent, HifiSockAddr(), HifiSockAddr()));
    NodePermissions permissions;
    if (all) {
        permissions.setAll(true);
    }
    permissions.set(Permission::canConnectToDomain);
    for (auto right : rights) {
        permissions.set(right);
    }
    node->setPermissions(permissions);
    return node;
}

// a sender who may make temporary entities only (a permanent grabbable one it may only move), a builder, an editor
SharedNodePointer moveOnly() {
    return makeNode({ Permission::canRezTemporaryEntities, Permission::canRezTemporaryCertifiedEntities });
}
SharedNodePointer builder() {
    return makeNode({ Permission::canRezPermanentEntities, Permission::canRezTemporaryEntities });
}
SharedNodePointer editor() {
    return makeNode({}, true);
}

const float NOT_FINITE[] = { std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                             std::numeric_limits<float>::quiet_NaN() };
const char* NOT_FINITE_NAMES[] = { "+infinity", "-infinity", "NaN" };
const float FINITE = 0.25f;

template <typename T>
QString shown(const T& value) {
    QString text;
    {
        QDebug debug(&text);   // a named one: glm's printers (StreamUtils.h) take the stream by reference
        debug << value;
    }
    return text;
}

// one kind of float property: the entity type it belongs to, how a value goes in (every float of it the same), what
// it reads as, and whether it is finite; `nanOnly`: the property's setter keeps an infinity inside the world already
// (position: EntityItemProperties::setPosition), so only NaN reaches the reader
struct Kind {
    const char* name;
    EntityTypes::EntityType type;
    std::function<void(EntityItemProperties&, float)> set;
    std::function<QString(const EntityItemProperties&)> show;
    std::function<bool(const EntityItemProperties&)> finite;
    bool nanOnly { false };
};

glm::quat allOf(float v) { return glm::quat(v, v, v, v); }

std::vector<Kind> kinds() {
    using P = EntityItemProperties;
    return {
        { "vec3 (position)", EntityTypes::Box,
          [](P& p, float v) { p.setPosition(glm::vec3(v)); },
          [](const P& p) { return shown(p.getPosition()); },
          [](const P& p) { return isFiniteEditValue(p.getPosition()); }, true },
        { "float (friction)", EntityTypes::Box,
          [](P& p, float v) { p.setFriction(v); },
          [](const P& p) { return shown(p.getFriction()); },
          [](const P& p) { return isFiniteEditValue(p.getFriction()); } },
        { "vec3 (velocity)", EntityTypes::Box,
          [](P& p, float v) { p.setVelocity(glm::vec3(v)); },
          [](const P& p) { return shown(p.getVelocity()); },
          [](const P& p) { return isFiniteEditValue(p.getVelocity()); } },
        { "vec3 (angular velocity)", EntityTypes::Box,
          [](P& p, float v) { p.setAngularVelocity(glm::vec3(v)); },
          [](const P& p) { return shown(p.getAngularVelocity()); },
          [](const P& p) { return isFiniteEditValue(p.getAngularVelocity()); } },
        { "vec3 (acceleration)", EntityTypes::Box,
          [](P& p, float v) { p.setAcceleration(glm::vec3(v)); },
          [](const P& p) { return shown(p.getAcceleration()); },
          [](const P& p) { return isFiniteEditValue(p.getAcceleration()); } },
        { "vec3 (gravity)", EntityTypes::Box,
          [](P& p, float v) { p.setGravity(glm::vec3(v)); },
          [](const P& p) { return shown(p.getGravity()); },
          [](const P& p) { return isFiniteEditValue(p.getGravity()); } },
        { "vec3 (dimensions)", EntityTypes::Box,
          [](P& p, float v) { p.setDimensions(glm::vec3(v)); },
          [](const P& p) { return shown(p.getDimensions()); },
          [](const P& p) { return isFiniteEditValue(p.getDimensions()); } },
        { "quat (rotation)", EntityTypes::Box,
          [](P& p, float v) { p.setRotation(allOf(v)); },
          [](const P& p) { return shown(p.getRotation()); },
          [](const P& p) { return isFiniteEditValue(p.getRotation()); } },
        { "cube (query cube)", EntityTypes::Box,
          [](P& p, float v) { p.setQueryAACube(AACube(glm::vec3(v), v)); },
          [](const P& p) { return shown(p.getQueryAACube()); },
          [](const P& p) { return isFiniteEditValue(p.getQueryAACube()); } },
        { "group vec3 (grab offset)", EntityTypes::Box,
          [](P& p, float v) { p.getGrab().setEquippableLeftPosition(glm::vec3(v)); },
          [](const P& p) { return shown(p.getGrab().getEquippableLeftPosition()); },
          [](const P& p) { return isFiniteEditValue(p.getGrab().getEquippableLeftPosition()); } },
        { "group quat (grab rotation)", EntityTypes::Box,
          [](P& p, float v) { p.getGrab().setEquippableLeftRotation(allOf(v)); },
          [](const P& p) { return shown(p.getGrab().getEquippableLeftRotation()); },
          [](const P& p) { return isFiniteEditValue(p.getGrab().getEquippableLeftRotation()); } },
        { "group float (animation fps)", EntityTypes::Model,
          [](P& p, float v) { p.getAnimation().setFPS(v); },
          [](const P& p) { return shown(p.getAnimation().getFPS()); },
          [](const P& p) { return isFiniteEditValue(p.getAnimation().getFPS()); } },
        { "list of quat (joint rotations)", EntityTypes::Model,
          [](P& p, float v) { p.setJointRotations({ glm::quat(), allOf(v) }); },
          [](const P& p) { return shown(p.getJointRotations()); },
          [](const P& p) { return isFiniteEditValue(p.getJointRotations()); } },
        { "list of vec3 (joint translations)", EntityTypes::Model,
          [](P& p, float v) { p.setJointTranslations({ glm::vec3(0.0f), glm::vec3(v) }); },
          [](const P& p) { return shown(p.getJointTranslations()); },
          [](const P& p) { return isFiniteEditValue(p.getJointTranslations()); } },
        { "particle float off the unset list (particle radius)", EntityTypes::ParticleEffect,
          [](P& p, float v) { p.setParticleRadius(v); },
          [](const P& p) { return shown(p.getParticleRadius()); },
          [](const P& p) { return isFiniteEditValue(p.getParticleRadius()); } },
        { "list of float (stroke widths)", EntityTypes::PolyLine,
          [](P& p, float v) { p.setStrokeWidths({ 0.1f, v }); },
          [](const P& p) { return shown(p.getStrokeWidths()); },
          [](const P& p) { return isFiniteEditValue(p.getStrokeWidths()); } },
        { "list of vec3 (line points)", EntityTypes::PolyLine,
          [](P& p, float v) { p.setLinePoints({ glm::vec3(0.0f), glm::vec3(v) }); },
          [](const P& p) { return shown(p.getLinePoints()); },
          [](const P& p) { return isFiniteEditValue(p.getLinePoints()); } },
        { "vec2 (material mapping position)", EntityTypes::Material,
          [](P& p, float v) { p.setMaterialMappingPos(glm::vec2(v)); },
          [](const P& p) { return shown(p.getMaterialMappingPos()); },
          [](const P& p) { return isFiniteEditValue(p.getMaterialMappingPos()); } },
    };
}

// the particle effect's eight fields where NaN means "not set": an infinity refused, NaN taken and kept
struct UnsetKind {
    const char* name;
    std::function<void(EntityItemProperties&, float)> set;
    std::function<bool(const EntityItemProperties&)> isUnset;   // every float of it NaN
};

std::vector<UnsetKind> unsetKinds() {
    using P = EntityItemProperties;
    auto nan3 = [](const glm::vec3& v) { return std::isnan(v.x) && std::isnan(v.y) && std::isnan(v.z); };
    return {
        { "start colour", [](P& p, float v) { p.setColorStart(glm::vec3(v)); },
          [nan3](const P& p) { return nan3(p.getColorStart()); } },
        { "finish colour", [](P& p, float v) { p.setColorFinish(glm::vec3(v)); },
          [nan3](const P& p) { return nan3(p.getColorFinish()); } },
        { "start alpha", [](P& p, float v) { p.setAlphaStart(v); }, [](const P& p) { return std::isnan(p.getAlphaStart()); } },
        { "finish alpha", [](P& p, float v) { p.setAlphaFinish(v); }, [](const P& p) { return std::isnan(p.getAlphaFinish()); } },
        { "start radius", [](P& p, float v) { p.setRadiusStart(v); }, [](const P& p) { return std::isnan(p.getRadiusStart()); } },
        { "finish radius", [](P& p, float v) { p.setRadiusFinish(v); }, [](const P& p) { return std::isnan(p.getRadiusFinish()); } },
        { "start spin", [](P& p, float v) { p.setSpinStart(v); }, [](const P& p) { return std::isnan(p.getSpinStart()); } },
        { "finish spin", [](P& p, float v) { p.setSpinFinish(v); }, [](const P& p) { return std::isnan(p.getSpinFinish()); } },
    };
}

// an edit as a client's app encodes it; empty if it didn't encode in one go
QByteArray encoded(PacketType type, const EntityItemID& id, const EntityItemProperties& properties) {
    QByteArray buffer(NLPacket::maxPayloadSize(type) * 10, 0);
    EntityPropertyFlags didntFit;
    auto result = EntityItemProperties::encodeEntityEditPacket(type, id, properties, buffer,
                                                               properties.getChangedProperties(), didntFit);
    return result == OctreeElement::COMPLETED ? buffer : QByteArray();
}

struct ServerWorld {
    EntityTreePointer tree;
    SimpleEntitySimulationPointer simulation;

    ServerWorld() {
        tree = EntityTreePointer(new EntityTree(true));
        tree->createRootElement();
        tree->setIsServer(true);
        simulation = SimpleEntitySimulationPointer(new SimpleEntitySimulation());
        simulation->setEntityTree(tree);
        tree->setSimulation(simulation);
    }

    // a permanent, unlocked, grabbable box at rest
    void addBox(const EntityItemID& id, const glm::vec3& position = glm::vec3(100.0f)) {
        EntityItemProperties properties;
        properties.setType(EntityTypes::Box);
        properties.setPosition(position);
        properties.setDimensions(glm::vec3(0.5f));
        properties.getGrab().setGrabbable(true);
        tree->withWriteLock([&] { tree->addEntity(id, properties); });
    }

    EntityItemPointer find(const EntityItemID& id) {
        EntityItemPointer entity;
        tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(id); });
        return entity;
    }

    // an add or an edit as the entity server gets it from a client; the bytes the server took of it
    int sendFrom(const SharedNodePointer& sender, PacketType type, const EntityItemID& id,
                 const EntityItemProperties& properties) {
        QByteArray buffer = encoded(type, id, properties);
        if (buffer.isEmpty()) {
            qWarning() << "the edit didn't encode in one go";
            return -1;
        }
        ReceivedMessage message(buffer, type, versionForPacketType(type), HifiSockAddr());
        int taken = 0;
        tree->withWriteLock([&] {
            taken = tree->processEditPacketData(message, reinterpret_cast<const unsigned char*>(buffer.constData()),
                                                buffer.size(), sender);
        });
        return taken;
    }

    // one edit read from `at` in a packet of `type`: the bytes the server took
    int readOne(const SharedNodePointer& sender, PacketType type, const QByteArray& packet, int at) {
        ReceivedMessage message(packet, type, versionForPacketType(type), HifiSockAddr());
        int taken = 0;
        tree->withWriteLock([&] {
            taken = tree->processEditPacketData(message, reinterpret_cast<const unsigned char*>(packet.constData()) + at,
                                                packet.size() - at, sender);
        });
        return taken;
    }

    // the packet read edit after edit, as OctreeInboundPacketProcessor::processPacket reads it, at most `maxRounds`
    // rounds (a reading that wouldn't move on fails the row instead of holding it); the rounds it took, or -1
    int readPacket(const SharedNodePointer& sender, PacketType type, const QByteArray& packet, int maxRounds) {
        int at = 0;
        int rounds = 0;
        while (at < packet.size()) {
            if (++rounds > maxRounds) {
                return -1;
            }
            int taken = readOne(sender, type, packet, at);
            if (taken <= 0) {
                break;
            }
            at += taken;
        }
        return rounds;
    }
};

// an edit of a box's speed
QByteArray speedEdit(const EntityItemID& id, const glm::vec3& speed) {
    EntityItemProperties edit;
    edit.setType(EntityTypes::Box);
    edit.setVelocity(speed);
    edit.setLastEdited(usecTimestampNow());
    return encoded(PacketType::EntityEdit, id, edit);
}

const EntityItemID BOX(QUuid("{f1000000-0000-0000-0000-000000000001}"));

// what the box holds that an edit below could change, as one text
QString boxState(ServerWorld& world) {
    auto box = world.find(BOX);
    return box ? shown(box->getWorldPosition()) + shown(box->getLocalVelocity()) + shown(box->getLocalAngularVelocity())
                     + shown(box->getAcceleration()) + shown(box->getGravity()) + shown(box->getUnscaledDimensions())
                     + shown(box->getWorldOrientation())
               : QString("gone");
}

// the box kinds of the reader's table, each refused from `sender`: nothing of the box changes, each is counted
void checkBoxEditsRefused(const SharedNodePointer& sender) {
    ServerWorld world;
    world.addBox(BOX);
    const QString before = boxState(world);
    uint64_t counted = world.tree->notFiniteEditsCount();
    QCOMPARE(world.tree->refusedEditsCount(), counted);
    for (const auto& kind : kinds()) {
        if (kind.type != EntityTypes::Box) {
            continue;
        }
        for (int n = kind.nanOnly ? 2 : 0; n < 3; n++) {
            EntityItemProperties edit;
            edit.setType(EntityTypes::Box);
            kind.set(edit, NOT_FINITE[n]);
            edit.setLastEdited(usecTimestampNow());
            const QString row = QString("%1 %2").arg(kind.name).arg(NOT_FINITE_NAMES[n]);
            QVERIFY2(world.sendFrom(sender, PacketType::EntityEdit, BOX, edit) > 0, qPrintable(row));
            QVERIFY2(boxState(world) == before, qPrintable(row + ": the box changed: " + boxState(world)));
            QVERIFY2(world.tree->notFiniteEditsCount() == ++counted, qPrintable(row + ": not counted"));
            QVERIFY2(world.tree->refusedEditsCount() == counted, qPrintable(row + ": counted as running past its end"));
        }
    }
}

} // namespace

void FiniteEditTests::initTestCase() {
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>();
}

void FiniteEditTests::testReaderRefusesEachKind() {
    const EntityItemID id(QUuid::createUuid());
    for (const auto& kind : kinds()) {
        // the control: a finite value of this kind is read back as sent
        EntityItemProperties sent;
        sent.setType(kind.type);
        kind.set(sent, FINITE);
        QByteArray buffer = encoded(PacketType::EntityEdit, id, sent);
        QVERIFY2(!buffer.isEmpty(), kind.name);
        EntityItemProperties read;
        EntityItemID readID;
        int processed = 0;
        QVERIFY2(EntityItemProperties::decodeEntityEditPacket(reinterpret_cast<const unsigned char*>(buffer.constData()),
                                                              buffer.size(), processed, readID, read),
                 kind.name);
        QVERIFY2(kind.show(read) == kind.show(sent), qPrintable(QString("%1: read %2, sent %3").arg(kind.name)
                                                                    .arg(kind.show(read)).arg(kind.show(sent))));

        for (int n = kind.nanOnly ? 2 : 0; n < 3; n++) {
            const QString row = QString("%1 %2").arg(kind.name).arg(NOT_FINITE_NAMES[n]);
            EntityItemProperties bad;
            bad.setType(kind.type);
            kind.set(bad, NOT_FINITE[n]);
            // the value reaches the encoder as given (no setter on the sender's side made it finite)
            QVERIFY2(!kind.finite(bad), qPrintable(row + ": made finite before it was sent"));
            buffer = encoded(PacketType::EntityEdit, id, bad);
            QVERIFY2(!buffer.isEmpty(), qPrintable(row));
            EntityItemProperties readBad;
            QVERIFY2(!EntityItemProperties::decodeEntityEditPacket(
                         reinterpret_cast<const unsigned char*>(buffer.constData()), buffer.size(), processed, readID,
                         readBad),
                     qPrintable(row + ": read"));
        }
    }
}

void FiniteEditTests::testMoveOnlySenderChangesNothing() {
    checkBoxEditsRefused(moveOnly());

    // the control: a finite speed from the same sender is taken
    ServerWorld world;
    world.addBox(BOX);
    EntityItemProperties edit;
    edit.setType(EntityTypes::Box);
    edit.setVelocity(glm::vec3(FINITE));
    edit.setLastEdited(usecTimestampNow());
    world.sendFrom(moveOnly(), PacketType::EntityEdit, BOX, edit);
    QCOMPARE(world.find(BOX)->getLocalVelocity(), glm::vec3(FINITE));
    QCOMPARE(world.tree->refusedEditsCount(), (uint64_t)0);
}

void FiniteEditTests::testEditorChangesNothing() {
    checkBoxEditsRefused(editor());

    // the control: finite dimensions and gravity from an editor are taken
    ServerWorld world;
    world.addBox(BOX);
    EntityItemProperties edit;
    edit.setType(EntityTypes::Box);
    edit.setDimensions(glm::vec3(2.0f));
    edit.setGravity(glm::vec3(0.0f, -1.0f, 0.0f));
    edit.setLastEdited(usecTimestampNow());
    world.sendFrom(editor(), PacketType::EntityEdit, BOX, edit);
    QCOMPARE(world.find(BOX)->getUnscaledDimensions(), glm::vec3(2.0f));
    QCOMPARE(world.find(BOX)->getGravity(), glm::vec3(0.0f, -1.0f, 0.0f));
    QCOMPARE(world.tree->refusedEditsCount(), (uint64_t)0);
}

void FiniteEditTests::testAddNotMade() {
    ServerWorld world;
    for (int n = 0; n < 3; n++) {
        EntityItemProperties add;
        add.setType(EntityTypes::Box);
        add.setPosition(glm::vec3(100.0f));
        add.setDimensions(glm::vec3(0.5f));
        add.setVelocity(glm::vec3(NOT_FINITE[n], 0.0f, 0.0f));
        add.setLastEdited(usecTimestampNow());
        EntityItemID added(QUuid::createUuid());
        world.sendFrom(builder(), PacketType::EntityAdd, added, add);
        QVERIFY2(!world.find(added), NOT_FINITE_NAMES[n]);
    }
    QCOMPARE(world.tree->notFiniteEditsCount(), (uint64_t)3);

    // the control: the same add with a finite speed is made
    EntityItemProperties add;
    add.setType(EntityTypes::Box);
    add.setPosition(glm::vec3(100.0f));
    add.setDimensions(glm::vec3(0.5f));
    add.setVelocity(glm::vec3(FINITE, 0.0f, 0.0f));
    add.setLastEdited(usecTimestampNow());
    EntityItemID added(QUuid::createUuid());
    world.sendFrom(builder(), PacketType::EntityAdd, added, add);
    QVERIFY(world.find(added));
}

void FiniteEditTests::testUnsetParticleValuesTaken() {
    const EntityItemID id(QUuid::createUuid());
    for (const auto& kind : unsetKinds()) {
        // NaN ("not set") is read, and stays NaN
        EntityItemProperties sent;
        sent.setType(EntityTypes::ParticleEffect);
        kind.set(sent, std::numeric_limits<float>::quiet_NaN());
        QByteArray buffer = encoded(PacketType::EntityEdit, id, sent);
        QVERIFY2(!buffer.isEmpty(), kind.name);
        EntityItemProperties read;
        EntityItemID readID;
        int processed = 0;
        QVERIFY2(EntityItemProperties::decodeEntityEditPacket(reinterpret_cast<const unsigned char*>(buffer.constData()),
                                                              buffer.size(), processed, readID, read),
                 qPrintable(QString("%1 NaN: refused").arg(kind.name)));
        QVERIFY2(kind.isUnset(read), qPrintable(QString("%1 NaN: not kept unset").arg(kind.name)));
        // an infinity is refused
        for (int n = 0; n < 2; n++) {
            EntityItemProperties bad;
            bad.setType(EntityTypes::ParticleEffect);
            kind.set(bad, NOT_FINITE[n]);
            buffer = encoded(PacketType::EntityEdit, id, bad);
            QVERIFY2(!buffer.isEmpty(), kind.name);
            EntityItemProperties readBad;
            QVERIFY2(!EntityItemProperties::decodeEntityEditPacket(
                         reinterpret_cast<const unsigned char*>(buffer.constData()), buffer.size(), processed, readID,
                         readBad),
                     qPrintable(QString("%1 %2: read").arg(kind.name).arg(NOT_FINITE_NAMES[n])));
        }
    }
}

void FiniteEditTests::testPastedEntitiesTaken() {
    // a paste, import or duplicate sends every property marked changed (EntityTree's paste: markAllChanged, then an
    // add): an entity of each type with its default values is made, a particle effect's unset values kept unset
    const EntityTypes::EntityType TYPES[] = { EntityTypes::Box, EntityTypes::Sphere, EntityTypes::Shape,
        EntityTypes::Model, EntityTypes::Text, EntityTypes::Image, EntityTypes::Web, EntityTypes::ParticleEffect,
        EntityTypes::Line, EntityTypes::PolyLine, EntityTypes::Grid, EntityTypes::Gizmo, EntityTypes::Light,
        EntityTypes::Zone, EntityTypes::Material, EntityTypes::Terrain, EntityTypes::Track };
    ServerWorld world;
    for (auto type : TYPES) {
        EntityItemProperties paste;
        paste.setType(type);
        paste.setPosition(glm::vec3(100.0f));
        paste.markAllChanged();
        paste.setLastEdited(usecTimestampNow());
        EntityItemID added(QUuid::createUuid());
        world.sendFrom(editor(), PacketType::EntityAdd, added, paste);
        QVERIFY2(world.find(added), qPrintable(EntityTypes::getEntityTypeName(type) + ": not made"));
        if (type == EntityTypes::ParticleEffect) {
            EntityItemProperties made = world.find(added)->getProperties();
            for (const auto& kind : unsetKinds()) {
                QVERIFY2(kind.isUnset(made), qPrintable(QString("pasted particle effect's %1: not unset").arg(kind.name)));
            }
        }
    }
    QCOMPARE(world.tree->refusedEditsCount(), (uint64_t)0);
}

void FiniteEditTests::testNotFiniteEditRefusedAlone() {
    const EntityItemID FIRST(QUuid("{f1000000-0000-0000-0000-0000000000a1}"));
    const EntityItemID SECOND(QUuid("{f1000000-0000-0000-0000-0000000000a2}"));
    const EntityItemID THIRD(QUuid("{f1000000-0000-0000-0000-0000000000a3}"));
    ServerWorld world;
    world.addBox(FIRST, glm::vec3(100.0f));
    world.addBox(SECOND, glm::vec3(110.0f));
    world.addBox(THIRD, glm::vec3(120.0f));
    const float NAN_SPEED = std::numeric_limits<float>::quiet_NaN();

    // one refused for a number that isn't finite takes its own bytes only, not the rest of the packet
    QByteArray bad = speedEdit(SECOND, glm::vec3(NAN_SPEED));
    QVERIFY(!bad.isEmpty());
    const int own = bad.size();
    bad.append(QByteArray(40, '\0'));
    QCOMPARE(world.readOne(moveOnly(), PacketType::EntityEdit, bad, 0), own);
    QCOMPARE(world.tree->notFiniteEditsCount(), (uint64_t)1);

    // three edits in one packet (as the physics server packs many bodies' updates), the middle one not finite: the
    // first and third are taken, the middle changes nothing, counted once
    QByteArray packet = speedEdit(FIRST, glm::vec3(1.0f)) + speedEdit(SECOND, glm::vec3(NAN_SPEED))
                        + speedEdit(THIRD, glm::vec3(3.0f));
    QCOMPARE(world.readPacket(moveOnly(), PacketType::EntityEdit, packet, 10), 3);
    QCOMPARE(world.find(FIRST)->getLocalVelocity(), glm::vec3(1.0f));
    QCOMPARE(world.find(SECOND)->getLocalVelocity(), glm::vec3(0.0f));
    QCOMPARE(world.find(THIRD)->getLocalVelocity(), glm::vec3(3.0f));
    QCOMPARE(world.tree->notFiniteEditsCount(), (uint64_t)2);
    QCOMPARE(world.tree->refusedEditsCount(), (uint64_t)2);
}
