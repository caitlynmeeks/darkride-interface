//
//  LockedTrainTests.cpp
//  tests/entity-rights/src
//
//  A builder locks a finished ride so nobody breaks it: the Track, the car, the car's walls, rails and seats. A lock
//  stops edits by people and scripts; the world's own physics server still runs the train. On the entity server, from
//  the physics server's node and from no one else, a locked Track takes its train's state, a locked car (on a track,
//  or a vehicle) takes its motion, simulator and query cube, and a locked entity that rides such a car takes its
//  query cube when the cube holds it (EntityTree::updateEntity's lock rule). These are the rows of that rule: what is
//  taken, that nothing else of the same update is, that the same update from anyone else changes nothing, where the
//  walk of a part's parents refuses, and the count's line. No network: the tree in server mode, the senders as Node
//  objects.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LockedTrainTests.h"

#include <AACube.h>
#include <AddressManager.h>
#include <EntityItemProperties.h>
#include <EntityTree.h>
#include <EntityTypes.h>
#include <Node.h>
#include <NodeList.h>
#include <NodePermissions.h>
#include <SharedUtil.h>
#include <SimulationFlags.h>
#include <SpatialParentFinder.h>
#include <SpatiallyNestable.h>
#include <TrackEntityItem.h>

QTEST_GUILESS_MAIN(LockedTrainTests)

namespace {

using Permission = NodePermissions::Permission;

const QString REFUSED_LINE = "of locked entities from the physics server refused so far";
const QUuid AVATAR_ID("{a0000000-0000-0000-0000-0000000000aa}");

// someone who is not an entity, to be a parent
class NotAnEntity : public SpatiallyNestable {
public:
    NotAnEntity() : SpatiallyNestable(NestableType::Avatar, AVATAR_ID) {}
};
SpatiallyNestablePointer theAvatar;

// an entity's parent, found in the tree the entity is in (as the entity server's own finder does), or the one avatar
class TreeParentFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestablePointer found;
        if (parentID == AVATAR_ID) {
            found = theAvatar;
        } else if (entityTree) {
            found = entityTree->findByID(parentID);
        }
        success = found != nullptr;
        return found;
    }
};

QStringList refusedLines;
QtMessageHandler handlerBefore = nullptr;

void keepRefusedLines(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (message.contains(REFUSED_LINE)) {
        refusedLines << message;
    }
    if (handlerBefore) {
        handlerBefore(type, context, message);
    }
}

SharedNodePointer makeNode(NodeType_t type, bool lockRight = true) {
    SharedNodePointer node(new Node(QUuid::createUuid(), type, HifiSockAddr(), HifiSockAddr()));
    NodePermissions permissions;
    permissions.setAll(true);
    if (!lockRight) {
        permissions.clear(Permission::canAdjustLocks);
    }
    node->setPermissions(permissions);
    return node;
}

QUuid id(int n) {
    return QUuid(QString("{c0000000-0000-0000-0000-%1}").arg(n, 12, 10, QChar('0')));
}

// a cube of 2 m around a place
AACube cubeAround(const glm::vec3& place) {
    return AACube(place - glm::vec3(1.0f), 2.0f);
}

// A locked ride: a Track, a car on it, a wall on the car, a seat on the wall; beside it a locked vehicle, a locked
// crate that is no train, and a locked shelf with a locked jar on it (a chain without a car).
struct World {
    EntityTreePointer tree;
    EntityItemID trackID { id(1) };
    EntityItemID carID { id(2) };
    EntityItemID wallID { id(3) };
    EntityItemID seatID { id(4) };
    EntityItemID kartID { id(5) };
    EntityItemID crateID { id(6) };
    EntityItemID shelfID { id(7) };
    EntityItemID jarID { id(8) };
    SharedNodePointer physicsServer { makeNode(NodeType::PhysicsServer) };
    SharedNodePointer editor { makeNode(NodeType::Agent) };                 // a visitor with every right
    SharedNodePointer scriptServer { makeNode(NodeType::EntityScriptServer) };
    SharedNodePointer physicsServerWithoutLocks { makeNode(NodeType::PhysicsServer, false) };
    quint64 stamp { 0 };   // the time stamp of the update sent last

    explicit World(bool locked = true, bool server = true) {
        tree = EntityTreePointer(new EntityTree(true));
        tree->createRootElement();
        // the world is made on a server's tree (a client's tree adds nothing of its own without a server's word);
        // a row about a client's tree gets it as a client's from the last line on
        tree->setIsServer(true);
        add(trackID, EntityTypes::Track, "track", glm::vec3(0.0f), QUuid(), locked);
        add(carID, EntityTypes::Box, "car", glm::vec3(10.0f, 0.0f, 0.0f), QUuid(), locked, trackID);
        add(wallID, EntityTypes::Box, "wall", glm::vec3(1.0f, 0.0f, 0.0f), carID, locked);
        add(seatID, EntityTypes::Box, "seat", glm::vec3(0.0f, 1.0f, 0.0f), wallID, locked);
        add(kartID, EntityTypes::Box, "kart", glm::vec3(50.0f, 0.0f, 0.0f), QUuid(), locked, QUuid(), true);
        add(crateID, EntityTypes::Box, "crate", glm::vec3(80.0f, 0.0f, 0.0f), QUuid(), locked);
        add(shelfID, EntityTypes::Box, "shelf", glm::vec3(90.0f, 0.0f, 0.0f), QUuid(), locked);
        add(jarID, EntityTypes::Box, "jar", glm::vec3(0.0f, 1.0f, 0.0f), shelfID, locked);
        tree->setIsServer(server);
    }

    // `place` is in the parent's frame when a parent is named
    void add(const EntityItemID& entityID, EntityTypes::EntityType type, const QString& name, const glm::vec3& place,
             const QUuid& parentID, bool locked, const QUuid& onTrack = QUuid(), bool vehicle = false) {
        EntityItemProperties properties;
        properties.setType(type);
        properties.setName(name);
        properties.setPosition(place);
        properties.setDimensions(glm::vec3(0.5f));
        properties.setUserData("as made");
        if (!parentID.isNull()) {
            properties.setParentID(parentID);
        }
        if (!onTrack.isNull()) {
            properties.setTrackID(onTrack);
        }
        if (vehicle) {
            properties.getVehicle().setType("wheeled");
        }
        properties.setLocked(locked);
        properties.setCreated(usecTimestampNow());
        tree->withWriteLock([&] { tree->addEntity(entityID, properties); });
        // its parent is known to it from here on, as on a running entity server
        auto entity = find(entityID);
        if (entity) {
            entity->isParentIDValid();
        }
    }

    EntityItemPointer find(const EntityItemID& entityID) {
        EntityItemPointer entity;
        tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(entityID); });
        return entity;
    }

    // an update of `entityID`, as the entity server gets it from `sender`; a simulator's update when `isPhysics`
    bool send(const EntityItemID& entityID, EntityItemProperties properties, const SharedNodePointer& sender,
              bool isPhysics = false) {
        stamp = qMax<quint64>(usecTimestampNow() + 1, stamp + 1);
        properties.setLastEdited(stamp);
        bool taken = false;
        tree->withWriteLock([&] { taken = tree->updateEntity(entityID, properties, sender, isPhysics); });
        return taken;
    }

    // Whether `entityID` took something of the update sent last: an entity keeps the time stamp of the last update
    // it took anything from (EntityItem::setProperties), and an update that is refused leaves the stamp as it was.
    bool tookTheLast(const EntityItemID& entityID) {
        auto entity = find(entityID);
        return entity && entity->getLastEdited() == stamp;
    }

    // The cube the entity has holds the entity. The engine keeps a cube it takes only while that cube holds the
    // entity's largest box and its children's cubes, and makes its own otherwise, right after taking it
    // (SpatiallyNestable::updateQueryAACube); so a row about a taken cube asks that the update was taken and that
    // the cube the entity has holds it, not that the cube is the one sent.
    bool cubeHolds(const EntityItemID& entityID) {
        auto entity = find(entityID);
        bool success = false;
        return entity && entity->getQueryAACube(success).contains(entity->getWorldPosition()) && success;
    }

    // the train's state, as the physics server publishes it: an ordinary edit of the Track
    static EntityItemProperties trainState(float distance) {
        EntityItemProperties properties;
        properties.setType(EntityTypes::Track);
        properties.setTrainDistance(distance);
        properties.setTrainSpeed(6.0f);
        properties.setTrainReversed(true);
        properties.setTrainDwell(2.5f);
        properties.setTrainStation(3);
        properties.setTrainTime(123456789);
        return properties;
    }

    // a car's update, as its simulator sends it
    static EntityItemProperties motion(const glm::vec3& place, const SharedNodePointer& sender) {
        EntityItemProperties properties;
        properties.setPosition(place);
        properties.setRotation(glm::angleAxis(1.0f, glm::vec3(0.0f, 1.0f, 0.0f)));
        properties.setVelocity(glm::vec3(6.0f, 0.0f, 0.0f));
        properties.setAngularVelocity(glm::vec3(0.0f, 0.5f, 0.0f));
        properties.setAcceleration(glm::vec3(0.0f, -1.0f, 0.0f));
        properties.setSimulationOwner(sender->getUUID(), SERVER_SIMULATION_PRIORITY);
        properties.setQueryAACube(cubeAround(place));
        return properties;
    }

    // a part's query cube alone, as the car's simulator sends it after the car's own update
    static EntityItemProperties cube(const AACube& queryCube) {
        EntityItemProperties properties;
        properties.setQueryAACube(queryCube);
        return properties;
    }

    std::shared_ptr<TrackEntityItem> track() { return std::dynamic_pointer_cast<TrackEntityItem>(find(trackID)); }

    // an entity is as it was made, but for what the rows change on purpose
    bool asMade(const EntityItemID& entityID, const QString& name, const QUuid& parentID = QUuid(), bool locked = true) {
        auto entity = find(entityID);
        return entity && entity->getName() == name && entity->getUserData() == "as made"
            && entity->getScript().isEmpty() && entity->getParentID() == parentID && entity->getLocked() == locked
            && glm::distance(entity->getUnscaledDimensions(), glm::vec3(0.5f)) < 0.001f;
    }

    AACube queryCube(const EntityItemID& entityID) {
        bool success = false;
        return find(entityID)->getQueryAACube(success);
    }
};

// everything an update shouldn't carry, added to one that may pass
EntityItemProperties withTheRest(EntityItemProperties properties) {
    properties.setName("renamed");
    properties.setUserData("changed");
    properties.setScript("https://example.com/script.js");
    properties.setDimensions(glm::vec3(3.0f));
    properties.setParentID(id(6));
    properties.setParentJointIndex(2);
    properties.setVisible(false);
    properties.setLastEditedBy(QUuid::createUuid());
    return properties;
}

bool near(const glm::vec3& a, const glm::vec3& b) { return glm::distance(a, b) < 0.001f; }

}  // namespace

void LockedTrainTests::initTestCase() {
    // the tree adds an entity only with a node list about (as the entity rights tests do)
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>();
    theAvatar = SpatiallyNestablePointer(new NotAnEntity());
}

void LockedTrainTests::aLockedTrackTakesItsTrainsStateFromThePhysicsServer() {
    World world;
    QVERIFY(world.track());
    QVERIFY(world.track()->getLocked());
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(world.send(world.trackID, World::trainState(42.0f), world.physicsServer));
    QCOMPARE(world.track()->getTrainDistance(), 42.0f);
    QCOMPARE(world.track()->getTrainSpeed(), 6.0f);
    QCOMPARE(world.track()->getTrainReversed(), true);
    QCOMPARE(world.track()->getTrainDwell(), 2.5f);
    QCOMPARE(world.track()->getTrainStation(), quint16(3));
    QCOMPARE(world.track()->getTrainTime(), quint64(123456789));
    QVERIFY(world.asMade(world.trackID, "track"));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore);
}

void LockedTrainTests::aLockedTrackTakesNothingElseFromThePhysicsServer() {
    World world;
    // the train's state is taken, the rest of the same update is not
    EntityItemProperties update = withTheRest(World::trainState(42.0f));
    update.setPosition(glm::vec3(5.0f));
    QVERIFY(world.send(world.trackID, update, world.physicsServer));
    QCOMPARE(world.track()->getTrainDistance(), 42.0f);
    QVERIFY(world.asMade(world.trackID, "track"));
    QVERIFY(near(world.track()->getWorldPosition(), glm::vec3(0.0f)));
    QVERIFY(world.track()->getVisible());
    // a car's motion is not a Track's to take: refused whole, and counted
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(!world.send(world.trackID, World::motion(glm::vec3(5.0f), world.physicsServer), world.physicsServer, true));
    QVERIFY(near(world.track()->getWorldPosition(), glm::vec3(0.0f)));
    QVERIFY(world.track()->getSimulatorID().isNull());
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
}

void LockedTrainTests::aLockedTrackTakesNothingFromAnyoneElse() {
    World world;
    // a visitor with every right, the lock right among them, and the world's own script server
    world.send(world.trackID, World::trainState(42.0f), world.editor);
    QCOMPARE(world.track()->getTrainDistance(), 0.0f);
    world.send(world.trackID, World::trainState(42.0f), world.scriptServer);
    QCOMPARE(world.track()->getTrainDistance(), 0.0f);
    QCOMPARE(world.track()->getTrainTime(), quint64(0));
    QVERIFY(world.asMade(world.trackID, "track"));
}

void LockedTrainTests::anUnlockWithTrainStateIsOnlyTheUnlock() {
    World world;
    EntityItemProperties update = World::trainState(42.0f);
    update.setLocked(false);
    world.send(world.trackID, update, world.physicsServer);
    QVERIFY(!world.track()->getLocked());
    QCOMPARE(world.track()->getTrainDistance(), 0.0f);
    QVERIFY(world.asMade(world.trackID, "track", QUuid(), false));
}

void LockedTrainTests::aPhysicsServerWithoutTheLockRightIsRefused() {
    World world;
    QVERIFY(!world.send(world.trackID, World::trainState(42.0f), world.physicsServerWithoutLocks));
    QCOMPARE(world.track()->getTrainDistance(), 0.0f);
    QVERIFY(!world.send(world.carID, World::motion(glm::vec3(20.0f, 0.0f, 0.0f), world.physicsServerWithoutLocks),
                        world.physicsServerWithoutLocks, true));
    QVERIFY(near(world.find(world.carID)->getWorldPosition(), glm::vec3(10.0f, 0.0f, 0.0f)));
}

void LockedTrainTests::aLockedCarTakesItsMotionFromThePhysicsServer() {
    World world;
    auto car = world.find(world.carID);
    QVERIFY(car && car->getLocked());
    const glm::vec3 place(20.0f, 0.0f, 0.0f);
    QVERIFY(world.send(world.carID, World::motion(place, world.physicsServer), world.physicsServer, true));
    QVERIFY(near(car->getWorldPosition(), place));
    QVERIFY(near(car->getWorldVelocity(), glm::vec3(6.0f, 0.0f, 0.0f)));
    QVERIFY(near(car->getWorldAngularVelocity(), glm::vec3(0.0f, 0.5f, 0.0f)));
    QVERIFY(near(car->getAcceleration(), glm::vec3(0.0f, -1.0f, 0.0f)));
    QVERIFY(glm::abs(glm::angle(car->getWorldOrientation()) - 1.0f) < 0.001f);
    QCOMPARE(car->getSimulatorID(), world.physicsServer->getUUID());
    QCOMPARE(car->getSimulationPriority(), SERVER_SIMULATION_PRIORITY);
    QVERIFY(world.queryCube(world.carID).contains(place));
    QVERIFY(world.asMade(world.carID, "car"));
}

void LockedTrainTests::aLockedCarTakesNothingElseFromThePhysicsServer() {
    World world;
    auto car = world.find(world.carID);
    const glm::vec3 place(20.0f, 0.0f, 0.0f);
    QVERIFY(world.send(world.carID, withTheRest(World::motion(place, world.physicsServer)), world.physicsServer, true));
    QVERIFY(near(car->getWorldPosition(), place));
    QVERIFY(world.asMade(world.carID, "car"));
    QVERIFY(car->getVisible());
    QCOMPARE(car->getParentJointIndex(), quint16(INVALID_JOINT_INDEX));
    // an update with none of a car's own: refused whole, and counted
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(!world.send(world.carID, withTheRest(EntityItemProperties()), world.physicsServer));
    QVERIFY(world.asMade(world.carID, "car"));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
    // a train's state is not a car's to take
    QVERIFY(!world.send(world.carID, World::trainState(42.0f), world.physicsServer));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 2);
}

void LockedTrainTests::aLockedCarTakesNothingFromAnyoneElse() {
    World world;
    auto car = world.find(world.carID);
    const glm::vec3 made(10.0f, 0.0f, 0.0f);
    world.send(world.carID, World::motion(glm::vec3(20.0f, 0.0f, 0.0f), world.editor), world.editor, true);
    QVERIFY(near(car->getWorldPosition(), made));
    QVERIFY(car->getSimulatorID().isNull());
    world.send(world.carID, World::motion(glm::vec3(20.0f, 0.0f, 0.0f), world.scriptServer), world.scriptServer, true);
    QVERIFY(near(car->getWorldPosition(), made));
    QVERIFY(car->getSimulatorID().isNull());
    // an ordinary edit of its place, by the same two
    EntityItemProperties move;
    move.setPosition(glm::vec3(20.0f, 0.0f, 0.0f));
    world.send(world.carID, move, world.editor);
    world.send(world.carID, move, world.scriptServer);
    QVERIFY(near(car->getWorldPosition(), made));
    QVERIFY(world.asMade(world.carID, "car"));
}

void LockedTrainTests::aLockedVehicleTakesItsMotionFromThePhysicsServer() {
    World world;
    auto kart = world.find(world.kartID);
    QVERIFY(kart && kart->getLocked() && kart->isVehicle());
    const glm::vec3 place(55.0f, 0.0f, 0.0f);
    QVERIFY(world.send(world.kartID, withTheRest(World::motion(place, world.physicsServer)), world.physicsServer, true));
    QVERIFY(near(kart->getWorldPosition(), place));
    QCOMPARE(kart->getSimulatorID(), world.physicsServer->getUUID());
    QVERIFY(world.asMade(world.kartID, "kart"));
    // and from a visitor with every right: nothing
    world.send(world.kartID, World::motion(glm::vec3(60.0f, 0.0f, 0.0f), world.editor), world.editor, true);
    QVERIFY(near(kart->getWorldPosition(), place));
    QCOMPARE(kart->getSimulatorID(), world.physicsServer->getUUID());
}

void LockedTrainTests::aLockedEntityThatIsNoTrainIsRefusedWhole() {
    World world;
    auto crate = world.find(world.crateID);
    const glm::vec3 made(80.0f, 0.0f, 0.0f);
    const AACube cubeBefore = world.queryCube(world.crateID);
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(!world.send(world.crateID, World::motion(glm::vec3(85.0f, 0.0f, 0.0f), world.physicsServer),
                        world.physicsServer, true));
    QVERIFY(!world.send(world.crateID, World::trainState(42.0f), world.physicsServer));
    QVERIFY(!world.send(world.crateID, World::cube(cubeAround(made)), world.physicsServer, true));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 3);
    QVERIFY(near(crate->getWorldPosition(), made));
    QVERIFY(crate->getSimulatorID().isNull());
    QVERIFY(world.queryCube(world.crateID) == cubeBefore);
    QVERIFY(world.asMade(world.crateID, "crate"));
}

void LockedTrainTests::aLockedPartOfACarTakesItsQueryCube() {
    World world;
    auto wall = world.find(world.wallID);
    auto seat = world.find(world.seatID);
    QVERIFY(wall && wall->getLocked() && seat && seat->getLocked());
    // the wall is on the car, the seat on the wall: both ride the car
    const AACube wallCube(wall->getWorldPosition() - glm::vec3(2.0f), 4.0f);
    const AACube seatCube(seat->getWorldPosition() - glm::vec3(3.0f), 6.0f);
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(world.send(world.wallID, World::cube(wallCube), world.physicsServer, true));
    QVERIFY(world.tookTheLast(world.wallID));
    QVERIFY(world.send(world.seatID, World::cube(seatCube), world.physicsServer, true));
    QVERIFY(world.tookTheLast(world.seatID));
    QVERIFY(world.cubeHolds(world.wallID));
    QVERIFY(world.cubeHolds(world.seatID));
    qInfo() << "the wall's cube is the one sent:" << (world.queryCube(world.wallID) == wallCube)
            << "the seat's:" << (world.queryCube(world.seatID) == seatCube);
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore);
    QVERIFY(world.asMade(world.wallID, "wall", world.carID));
    QVERIFY(world.asMade(world.seatID, "seat", world.wallID));
}

void LockedTrainTests::aLockedPartOfACarTakesNothingButItsQueryCube() {
    World world;
    auto wall = world.find(world.wallID);
    const glm::vec3 made = wall->getWorldPosition();
    const AACube wallCube(made - glm::vec3(2.0f), 4.0f);
    // the cube is taken, the rest of the same update is not: its place and its simulator among the rest
    EntityItemProperties update = withTheRest(World::motion(made + glm::vec3(0.5f, 0.0f, 0.0f), world.physicsServer));
    update.setQueryAACube(wallCube);
    QVERIFY(world.send(world.wallID, update, world.physicsServer, true));
    QVERIFY(world.tookTheLast(world.wallID));
    QVERIFY(world.cubeHolds(world.wallID));
    QVERIFY(near(wall->getWorldPosition(), made));
    QVERIFY(wall->getSimulatorID().isNull());
    QVERIFY(wall->getVisible());
    QVERIFY(world.asMade(world.wallID, "wall", world.carID));
    // an update without a cube: refused whole, and counted
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    EntityItemProperties move;
    move.setPosition(glm::vec3(2.0f, 0.0f, 0.0f));
    QVERIFY(!world.send(world.wallID, move, world.physicsServer, true));
    QVERIFY(!world.tookTheLast(world.wallID));
    QVERIFY(near(wall->getWorldPosition(), made));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
}

void LockedTrainTests::aLockedPartOfACarTakesNoCubeFromAnyoneElse() {
    World world;
    auto wall = world.find(world.wallID);
    const AACube cubeBefore = world.queryCube(world.wallID);
    const AACube wallCube(wall->getWorldPosition() - glm::vec3(2.0f), 4.0f);
    QVERIFY(!(wallCube == cubeBefore));
    world.send(world.wallID, World::cube(wallCube), world.editor, true);
    QVERIFY(world.queryCube(world.wallID) == cubeBefore);
    QVERIFY(!world.tookTheLast(world.wallID));
    world.send(world.wallID, World::cube(wallCube), world.scriptServer, true);
    QVERIFY(world.queryCube(world.wallID) == cubeBefore);
    QVERIFY(!world.tookTheLast(world.wallID));
    world.send(world.wallID, World::cube(wallCube), world.editor);
    QVERIFY(world.queryCube(world.wallID) == cubeBefore);
    QVERIFY(!world.tookTheLast(world.wallID));
}

void LockedTrainTests::aCubeThatDoesNotHoldThePartIsRefusedAndCounted() {
    World world;
    auto wall = world.find(world.wallID);
    const AACube cubeBefore = world.queryCube(world.wallID);
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    const uint64_t notHoldingBefore = EntityTree::lockedCubesNotHolding();
    // a cube 400 m from the wall
    QVERIFY(!world.send(world.wallID, World::cube(cubeAround(wall->getWorldPosition() + glm::vec3(400.0f, 0.0f, 0.0f))),
                        world.physicsServer, true));
    QVERIFY(world.queryCube(world.wallID) == cubeBefore);
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
    QCOMPARE(EntityTree::lockedCubesNotHolding(), notHoldingBefore + 1);
    // a cube whose face is 1 cm short of the wall
    const glm::vec3 place = wall->getWorldPosition();
    QVERIFY(!world.send(world.wallID, World::cube(AACube(place + glm::vec3(0.01f, -1.0f, -1.0f), 2.0f)),
                        world.physicsServer, true));
    QCOMPARE(EntityTree::lockedCubesNotHolding(), notHoldingBefore + 2);
    // and one that just holds it
    QVERIFY(world.send(world.wallID, World::cube(AACube(place + glm::vec3(-0.01f, -1.0f, -1.0f), 2.0f)),
                       world.physicsServer, true));
    QCOMPARE(EntityTree::lockedCubesNotHolding(), notHoldingBefore + 2);
}

void LockedTrainTests::aPartFollowsItsCarsNewPlace() {
    World world;
    auto wall = world.find(world.wallID);
    auto seat = world.find(world.seatID);
    const glm::vec3 wallBefore = wall->getWorldPosition();
    // the physics server moves the car 300 m and turns it; the parts' places are worked out from the car's new one
    const glm::vec3 place(310.0f, 0.0f, 0.0f);
    QVERIFY(world.send(world.carID, World::motion(place, world.physicsServer), world.physicsServer, true));
    QVERIFY(glm::distance(wall->getWorldPosition(), wallBefore) > 290.0f);
    glm::vec3 walked;
    QVERIFY(EntityTree::ridesServerCar(wall, walked));
    QVERIFY(near(walked, wall->getWorldPosition()));
    QVERIFY(EntityTree::ridesServerCar(seat, walked));
    QVERIFY(near(walked, seat->getWorldPosition()));
    // a cube around where the wall was no longer holds it; one around where it is does
    QVERIFY(!world.send(world.wallID, World::cube(cubeAround(wallBefore)), world.physicsServer, true));
    QVERIFY(world.send(world.wallID, World::cube(cubeAround(wall->getWorldPosition())), world.physicsServer, true));
    QVERIFY(world.send(world.seatID, World::cube(cubeAround(seat->getWorldPosition())), world.physicsServer, true));
    QVERIFY(world.queryCube(world.seatID).contains(seat->getWorldPosition()));
}

void LockedTrainTests::aChainWithoutACarIsRefused() {
    World world;
    auto jar = world.find(world.jarID);
    const AACube cubeBefore = world.queryCube(world.jarID);
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    const uint64_t notHoldingBefore = EntityTree::lockedCubesNotHolding();
    glm::vec3 walked;
    QVERIFY(!EntityTree::ridesServerCar(jar, walked));
    QVERIFY(!world.send(world.jarID, World::cube(AACube(jar->getWorldPosition() - glm::vec3(2.0f), 4.0f)),
                        world.physicsServer, true));
    QVERIFY(world.queryCube(world.jarID) == cubeBefore);
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
    QCOMPARE(EntityTree::lockedCubesNotHolding(), notHoldingBefore);
    // the car itself rides no car
    QVERIFY(!EntityTree::ridesServerCar(world.find(world.carID), walked));
}

void LockedTrainTests::aChainWithAParentNotFoundIsRefused() {
    World world;
    // a locked part whose parent is not in the world
    world.add(id(20), EntityTypes::Box, "orphan", glm::vec3(1.0f, 0.0f, 0.0f), id(999), true);
    auto orphan = world.find(id(20));
    QVERIFY(orphan);
    glm::vec3 walked;
    QVERIFY(!EntityTree::ridesServerCar(orphan, walked));
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(!world.send(id(20), World::cube(AACube(glm::vec3(-500.0f), 1000.0f)), world.physicsServer, true));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
    // a part of the car whose own parent pointer was never looked up: nothing is looked up for it here
    {
        EntityItemProperties properties;
        properties.setType(EntityTypes::Box);
        properties.setName("unresolved");
        properties.setPosition(glm::vec3(1.0f, 0.0f, 0.0f));
        properties.setDimensions(glm::vec3(0.5f));
        properties.setParentID(world.carID);
        properties.setLocked(true);
        properties.setCreated(usecTimestampNow());
        world.tree->withWriteLock([&] { world.tree->addEntity(id(21), properties); });
    }
    auto unresolved = world.find(id(21));
    QVERIFY(unresolved);
    if (!unresolved->getImmediateParent()) {
        QVERIFY(!EntityTree::ridesServerCar(unresolved, walked));
    }
    // once it is known, the part rides
    QVERIFY(unresolved->isParentIDValid());
    QVERIFY(EntityTree::ridesServerCar(unresolved, walked));
}

void LockedTrainTests::aChainThroughAnAvatarIsRefused() {
    World world;
    // a locked part held by an avatar
    world.add(id(22), EntityTypes::Box, "held", glm::vec3(0.0f, 1.0f, 0.0f), AVATAR_ID, true);
    auto held = world.find(id(22));
    QVERIFY(held);
    QVERIFY(held->getImmediateParent() == theAvatar);
    glm::vec3 walked;
    QVERIFY(!EntityTree::ridesServerCar(held, walked));
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(!world.send(id(22), World::cube(AACube(glm::vec3(-500.0f), 1000.0f)), world.physicsServer, true));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
}

void LockedTrainTests::aLoopOfParentsEndsTheWalk() {
    World world;
    // two boxes, each the other's parent, and a locked part on one of them; one of the two is a car on the track
    world.add(id(30), EntityTypes::Box, "first", glm::vec3(1.0f, 0.0f, 0.0f), QUuid(), false, world.trackID);
    world.add(id(31), EntityTypes::Box, "second", glm::vec3(1.0f, 0.0f, 0.0f), id(30), false);
    world.add(id(32), EntityTypes::Box, "part", glm::vec3(1.0f, 0.0f, 0.0f), id(31), true);
    auto first = world.find(id(30));
    QVERIFY(first);
    world.tree->withWriteLock([&] { first->setParentID(id(31)); });
    first->isParentIDValid();
    auto second = world.find(id(31));
    auto part = world.find(id(32));
    QVERIFY(second && part && part->getImmediateParent());
    // The engine ends a loop of parents itself where it meets one, by taking one of the loop's boxes off its parent
    // (SpatiallyNestable::breakParentingLoop), so what stands here is what the engine left. The walk ends either
    // way, and its answer is the answer of the chain as it stands: with the first box on top the part rides it (a
    // car on the track); with the loop still whole, or the second box on top, it rides no car.
    const bool firstOnTop = first->getParentID().isNull();
    qInfo() << "the first box is on top:" << firstOnTop << "the second:" << second->getParentID().isNull();
    glm::vec3 walked;
    const bool rides = EntityTree::ridesServerCar(part, walked);
    QCOMPARE(rides, firstOnTop);
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    const bool taken = world.send(id(32), World::cube(AACube(glm::vec3(-500.0f), 1000.0f)), world.physicsServer, true);
    QCOMPARE(taken, firstOnTop);
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + (firstOnTop ? 0 : 1));
}

void LockedTrainTests::thirtyParentsPassAndOneMoreIsRefused() {
    World world;
    // boxes one on the other on the car: box n has n parents above it, the car the topmost
    QUuid parent = world.carID;
    for (int n = 1; n <= 30; n++) {
        world.add(id(100 + n), EntityTypes::Box, QString("link %1").arg(n), glm::vec3(0.0f, 0.1f, 0.0f), parent, true);
        parent = id(100 + n);
    }
    // thirty parents: the part rides, and the walk puts it where it is
    glm::vec3 walked;
    auto car = world.find(world.carID);
    auto thirty = world.find(id(130));
    QVERIFY(car && thirty);
    QVERIFY(EntityTree::ridesServerCar(thirty, walked));
    QVERIFY(near(walked, glm::vec3(10.0f, 3.0f, 0.0f)));
    QVERIFY(near(walked, thirty->getWorldPosition()));
    QVERIFY(world.send(id(130), World::cube(AACube(glm::vec3(-500.0f), 1000.0f)), world.physicsServer, true));
    QVERIFY(world.tookTheLast(id(130)));
    // one parent more: the walk refuses the thirty-first
    world.add(id(131), EntityTypes::Box, QString("link 31"), glm::vec3(0.0f, 0.1f, 0.0f), parent, true);
    auto thirtyOne = world.find(id(131));
    QVERIFY(thirtyOne);
    QVERIFY(!EntityTree::ridesServerCar(thirtyOne, walked));
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    QVERIFY(!world.send(id(131), World::cube(AACube(glm::vec3(-500.0f), 1000.0f)), world.physicsServer, true));
    QVERIFY(!world.tookTheLast(id(131)));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 1);
}

void LockedTrainTests::theCarTestIsTheOneFunction() {
    World world;
    // EntityTree::serverRunsCar is what the car's own rule and the walk of a part's parents both ask
    QVERIFY(EntityTree::serverRunsCar(world.find(world.carID)));
    QVERIFY(EntityTree::serverRunsCar(world.find(world.kartID)));
    QVERIFY(!EntityTree::serverRunsCar(world.find(world.trackID)));
    QVERIFY(!EntityTree::serverRunsCar(world.find(world.wallID)));
    QVERIFY(!EntityTree::serverRunsCar(world.find(world.crateID)));
    QVERIFY(!EntityTree::serverRunsCar(world.find(world.shelfID)));
    // the wall rides because its parent passes that test; the jar's parent does not
    glm::vec3 walked;
    QVERIFY(EntityTree::ridesServerCar(world.find(world.wallID), walked));
    QVERIFY(!EntityTree::ridesServerCar(world.find(world.jarID), walked));
    // a part on a vehicle rides too
    world.add(id(40), EntityTypes::Box, "bumper", glm::vec3(1.0f, 0.0f, 0.0f), world.kartID, true);
    QVERIFY(EntityTree::ridesServerCar(world.find(id(40)), walked));
    QVERIFY(near(walked, glm::vec3(51.0f, 0.0f, 0.0f)));
}

void LockedTrainTests::anUnlockedTrainIsAsBefore() {
    World world(false);
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    // unlocked, the physics server's update is taken whole, as ever
    EntityItemProperties update = World::trainState(42.0f);
    update.setName("renamed");
    QVERIFY(world.send(world.trackID, update, world.physicsServer));
    QCOMPARE(world.track()->getTrainDistance(), 42.0f);
    QCOMPARE(world.track()->getName(), QString("renamed"));
    // and an unlocked part takes any cube from its car's simulator, as ever (a cube that does not hold it is
    // replaced by the engine's own right after, as ever too)
    const AACube far = cubeAround(glm::vec3(400.0f, 0.0f, 0.0f));
    QVERIFY(world.send(world.wallID, World::cube(far), world.physicsServer, true));
    QVERIFY(world.tookTheLast(world.wallID));
    QVERIFY(world.cubeHolds(world.wallID));
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore);
}

void LockedTrainTests::aClientsTreeKeepsTheLockWhole() {
    // not the entity server's tree: the rule is the entity server's alone
    World world(true, false);
    QVERIFY(world.track() && world.find(world.carID));
    QVERIFY(!world.tree->getIsServer());
    world.send(world.trackID, World::trainState(42.0f), world.physicsServer);
    QCOMPARE(world.track()->getTrainDistance(), 0.0f);
    world.send(world.carID, World::motion(glm::vec3(20.0f, 0.0f, 0.0f), world.physicsServer), world.physicsServer, true);
    QVERIFY(near(world.find(world.carID)->getWorldPosition(), glm::vec3(10.0f, 0.0f, 0.0f)));
}

void LockedTrainTests::refusalsAreCountedInALineAtMostOnceASecond() {
    World world;
    // past the second of any line a row above wrote
    QTest::qWait(1100);
    refusedLines.clear();
    handlerBefore = qInstallMessageHandler(keepRefusedLines);
    const uint64_t refusedBefore = EntityTree::lockedUpdatesRefused();
    for (int i = 0; i < 50; i++) {
        QVERIFY(!world.send(world.crateID, World::trainState(42.0f), world.physicsServer));
    }
    qInstallMessageHandler(handlerBefore);
    QCOMPARE(EntityTree::lockedUpdatesRefused(), refusedBefore + 50);
    // fifty refusals, written within one second: one line, or two if a second turned over between them
    QVERIFY(refusedLines.size() >= 1);
    QVERIFY(refusedLines.size() <= 2);
    // the line holds counts, and no entity's id or name
    QVERIFY(!refusedLines.first().contains("crate"));
    QVERIFY(!refusedLines.first().contains(world.crateID.toString()));
}
