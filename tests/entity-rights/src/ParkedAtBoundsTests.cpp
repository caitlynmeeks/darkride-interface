//
//  ParkedAtBoundsTests.cpp
//  tests/entity-rights/src
//
//  An entity that left the world's bounds is parked just inside them by the entity server: put there, stopped, made
//  non-dynamic, given to no simulator (EntitySimulation::parkEntityAtBounds). A simulator that still holds its own
//  copy beyond the bounds keeps sending that place; the entity server drops such an update where it would only park
//  the entity again exactly where it stands, and counts it (EntityTree::updateEntity's server branch,
//  EntitySimulation::wouldOnlyParkAgain). These are the rows of that rule: what is dropped, what passes as ever, the
//  places that are no numbers, the places exactly at the bound, and the count's line. That rule is for a sender who
//  may change the entity. For a sender who may only move it, a parked entity keeps its place whenever the place given
//  is at or beyond the bounds, whatever the update says of its simulator and whatever else it carries; the entity is
//  sent to that sender as it is, at most once a second (EntitySimulation::isParkedAtBounds, parkedMoveNotTaken). The
//  rows of that rule read the entity after the tree's ticks and in the save. No network: the tree in server mode with
//  the entity server's simulation, the senders as Node objects.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ParkedAtBoundsTests.h"

#include <cmath>
#include <limits>

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

#include <AddressManager.h>
#include <EntityItemProperties.h>
#include <EntityTree.h>
#include <EntityTypes.h>
#include <Node.h>
#include <NodeList.h>
#include <NodePermissions.h>
#include <OctreeConstants.h>
#include <SharedUtil.h>
#include <SimpleEntitySimulation.h>
#include <SimulationFlags.h>

QTEST_GUILESS_MAIN(ParkedAtBoundsTests)

namespace {

const float BOUND = (float)HALF_TREE_SCALE;
const float FAR_BEYOND = 20000.0f;
const float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
const float WITHOUT_END = std::numeric_limits<float>::infinity();
const QString DROPPED_LINE = "updates that would only have parked an entity again at the world's bounds were dropped";
const QString NOT_TAKEN_LINE = "moves of a parked entity to the bounds were not taken";

bool finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

QStringList droppedLines;
QtMessageHandler handlerBefore = nullptr;

void keepDroppedLines(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (message.contains(DROPPED_LINE)) {
        droppedLines << message;
    }
    if (handlerBefore) {
        handlerBefore(type, context, message);
    }
}

SharedNodePointer makeNode(bool everyRight) {
    SharedNodePointer node(new Node(QUuid::createUuid(), NodeType::Agent, HifiSockAddr(), HifiSockAddr()));
    NodePermissions permissions;
    if (everyRight) {
        permissions.setAll(true);
    }
    permissions.set(NodePermissions::Permission::canConnectToDomain);
    node->setPermissions(permissions);
    return node;
}

// a world with one box parked where a fall through the floor leaves it: just inside the lower bound
struct World {
    EntityTreePointer tree;
    SimpleEntitySimulationPointer simulation { new SimpleEntitySimulation() };
    EntityItemID boxID { QUuid("{d0000000-0000-0000-0000-000000000001}") };
    SharedNodePointer simulator { makeNode(true) };    // a client that simulates and may change the world's entities
    SharedNodePointer guest { makeNode(false) };       // may only come in
    float limit { 0.0f };                               // how far from the centre the box is parked
    glm::vec3 parked;

    explicit World(bool dynamic = false, bool grabbable = false) {
        tree = EntityTreePointer(new EntityTree(true));
        tree->createRootElement();
        tree->setIsServer(true);
        // the simulation points back at its tree before the tree takes it
        simulation->setEntityTree(tree);
        tree->setSimulation(simulation);

        EntityItemProperties properties;
        properties.setType(EntityTypes::Box);
        properties.setName("box");
        properties.setPosition(glm::vec3(100.0f));
        properties.setDimensions(glm::vec3(0.5f));
        properties.setDynamic(dynamic);
        properties.getGrab().setGrabbable(grabbable);
        properties.setCreated(usecTimestampNow());
        tree->withWriteLock([&] { tree->addEntity(boxID, properties); });

        // the parked place, as the entity server works it out: inside the bound by the box's largest cube and a metre
        bool success = false;
        float cube = box()->getMaximumAACube(success).getScale();
        limit = BOUND - cube - 1.0f;
        parked = glm::vec3(100.0f, -limit, 100.0f);
        edit(parked);
    }

    EntityItemPointer box() {
        EntityItemPointer entity;
        tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(boxID); });
        return entity;
    }

    // an ordinary edit of the box's place, by someone with every right: it names no simulator
    bool edit(const glm::vec3& position) {
        EntityItemProperties properties;
        properties.setPosition(position);
        properties.setLastEdited(usecTimestampNow() + 1);
        bool changed = false;
        tree->withWriteLock([&] { changed = tree->updateEntity(boxID, properties, simulator); });
        return changed;
    }

    // a simulator's update of the box, as the entity server gets it from `sender`: the place, and the sender as the
    // one who simulates
    bool simulate(const glm::vec3& position, const SharedNodePointer& sender) {
        EntityItemProperties properties;
        properties.setPosition(position);
        properties.setVelocity(glm::vec3(0.0f, -50.0f, 0.0f));
        properties.setSimulationOwner(sender->getUUID(), VOLUNTEER_SIMULATION_PRIORITY);
        properties.setLastEdited(usecTimestampNow() + 1);
        bool changed = false;
        tree->withWriteLock([&] { changed = tree->updateEntity(boxID, properties, sender); });
        return changed;
    }
    bool simulate(const glm::vec3& position) { return simulate(position, simulator); }

    quint64 dropped() const { return simulation->getRepeatParksDropped(); }

    // any update of the box, as the entity server gets it from `sender`
    bool send(EntityItemProperties properties, const SharedNodePointer& sender) {
        properties.setLastEdited(usecTimestampNow() + 1);
        bool changed = false;
        tree->withWriteLock([&] { changed = tree->updateEntity(boxID, properties, sender); });
        return changed;
    }
    quint64 notTaken() const { return simulation->getParkedMovesNotTaken(); }
    quint64 answered() const { return simulation->getParkedMovesAnswered(); }

    // the tree's ticks, as the entity server runs them
    void ticks(int count, int millisecondsEach = 20) {
        for (int i = 0; i < count; i++) {
            tree->preUpdate();
            tree->update();
            QTest::qWait(millisecondsEach);
        }
    }

    // the box's place in the save, as the entity server writes its file; no number where the save has none
    glm::vec3 savedPlace() {
        QJsonDocument document;
        tree->withReadLock([&] { tree->toJSONDocument(&document); });
        QJsonObject place = document.object().value("Entities").toArray().at(0).toObject().value("position").toObject();
        return glm::vec3((float)place.value("x").toDouble(std::nan("")), (float)place.value("y").toDouble(std::nan("")),
                         (float)place.value("z").toDouble(std::nan("")));
    }
    bool savedAt(const glm::vec3& place) {
        glm::vec3 saved = savedPlace();
        return finite(saved) && glm::distance(saved, place) < 0.01f;
    }

    // the box is as the parking left it
    bool untouched() {
        auto entity = box();
        return entity && entity->getWorldPosition() == parked && entity->getSimulatorID().isNull()
            && !entity->getDynamic() && !entity->hasLocalVelocity();
    }
};

}  // namespace

void ParkedAtBoundsTests::initTestCase() {
    // the count's line is written once a second instead of once a minute while the park's timing is asked for
    qputenv("TIVOLI_PARK_TIMING", "1");
    // the tree adds an entity only with a node list about (as the entity rights tests do)
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
}

void ParkedAtBoundsTests::aSimulatorsUpdateBeyondTheBoundsIsDropped() {
    World world;
    QVERIFY(world.untouched());
    QCOMPARE(world.dropped(), quint64(0));
    QVERIFY(!world.simulate(glm::vec3(100.0f, -FAR_BEYOND, 100.0f)));
    QCOMPARE(world.dropped(), quint64(1));
    QVERIFY(world.untouched());
}

void ParkedAtBoundsTests::twentyUpdatesAreTwentyDropped() {
    World world;
    for (int i = 0; i < 20; i++) {
        QVERIFY(!world.simulate(glm::vec3(100.0f, -FAR_BEYOND - 10.0f * i, 100.0f)));
    }
    QCOMPARE(world.dropped(), quint64(20));
    QVERIFY(world.untouched());
}

void ParkedAtBoundsTests::aPlaceThatIsNotANumberIsDropped() {
    // no number on one axis, beyond the bounds on another: no place to move anything to
    World world;
    QVERIFY(!world.simulate(glm::vec3(NOT_A_NUMBER, -FAR_BEYOND, 100.0f)));
    QCOMPARE(world.dropped(), quint64(1));
    QVERIFY(!world.simulate(glm::vec3(100.0f, -FAR_BEYOND, NOT_A_NUMBER)));
    QCOMPARE(world.dropped(), quint64(2));
    QVERIFY(!world.simulate(glm::vec3(NOT_A_NUMBER, -WITHOUT_END, NOT_A_NUMBER)));
    QCOMPARE(world.dropped(), quint64(3));
    QVERIFY(world.untouched());
}

void ParkedAtBoundsTests::aPlaceWithoutEndOnTheSameSideIsDropped() {
    World world;
    QVERIFY(!world.simulate(glm::vec3(100.0f, -WITHOUT_END, 100.0f)));
    QCOMPARE(world.dropped(), quint64(1));
    QVERIFY(world.untouched());
}

void ParkedAtBoundsTests::exactlyAtTheBoundIsDroppedAndJustInsidePasses() {
    {
        // the lower bound itself
        World world;
        QVERIFY(!world.simulate(glm::vec3(100.0f, -BOUND, 100.0f)));
        QCOMPARE(world.dropped(), quint64(1));
        QVERIFY(world.untouched());
        // the nearest place inside it: an ordinary move, whoever makes it
        glm::vec3 justInside(100.0f, std::nextafter(-BOUND, 0.0f), 100.0f);
        world.simulate(justInside);
        QCOMPARE(world.dropped(), quint64(1));
        QCOMPARE(world.box()->getWorldPosition(), justInside);
    }
    {
        // the upper bound itself, for a box parked on that side
        World world;
        world.parked = glm::vec3(100.0f, world.limit, 100.0f);
        world.edit(world.parked);
        QVERIFY(world.untouched());
        QVERIFY(!world.simulate(glm::vec3(100.0f, BOUND, 100.0f)));
        QCOMPARE(world.dropped(), quint64(1));
        QVERIFY(world.untouched());
        glm::vec3 justInside(100.0f, std::nextafter(BOUND, 0.0f), 100.0f);
        world.simulate(justInside);
        QCOMPARE(world.dropped(), quint64(1));
        QCOMPARE(world.box()->getWorldPosition(), justInside);
    }
}

void ParkedAtBoundsTests::aPlaceThatParksElsewherePasses() {
    // beyond the bounds, but the entity server would park it at another place along them: a real move, taken as ever
    World world;
    world.simulate(glm::vec3(200.0f, -FAR_BEYOND, 100.0f));
    QCOMPARE(world.dropped(), quint64(0));
    QVERIFY(!world.untouched());
}

void ParkedAtBoundsTests::aMoveBackInsidePasses() {
    World world;
    glm::vec3 inside(100.0f, 5.0f, 100.0f);
    // by a simulator's update
    world.simulate(inside);
    QCOMPARE(world.dropped(), quint64(0));
    QCOMPARE(world.box()->getWorldPosition(), inside);
}

void ParkedAtBoundsTests::anOrdinaryEditPasses() {
    // an edit that names no simulator is nobody's repeat: inside the bounds or beyond them, it is taken as ever
    World world;
    glm::vec3 inside(100.0f, 5.0f, 100.0f);
    QVERIFY(world.edit(inside));
    QCOMPARE(world.dropped(), quint64(0));
    QCOMPARE(world.box()->getWorldPosition(), inside);

    World another;
    another.edit(glm::vec3(100.0f, -FAR_BEYOND, 100.0f));
    QCOMPARE(another.dropped(), quint64(0));
}

void ParkedAtBoundsTests::anEntityThatIsNotParkedPasses() {
    // dynamic at the same place: it is somebody's to simulate, so the update is taken as ever
    World world(true);
    world.simulate(glm::vec3(100.0f, -FAR_BEYOND, 100.0f));
    QCOMPARE(world.dropped(), quint64(0));
    QCOMPARE(world.box()->getSimulatorID(), world.simulator->getUUID());
}

void ParkedAtBoundsTests::aSenderWithoutTheRightIsNotCounted() {
    // someone who may not change the box's simulation at all: the rule leaves the update to the rights' own refusal
    World world;
    world.simulate(glm::vec3(100.0f, -FAR_BEYOND, 100.0f), world.guest);
    QCOMPARE(world.dropped(), quint64(0));
    QCOMPARE(world.box()->getWorldPosition(), world.parked);

    // the same sender at a box that anyone may grab: the box keeps its place by the rule for a sender who may only
    // move it (the rows below), and this rule's count stays as it is
    World grabbable(false, true);
    QVERIFY(!grabbable.simulate(glm::vec3(100.0f, -FAR_BEYOND, 100.0f), grabbable.guest));
    QCOMPARE(grabbable.dropped(), quint64(0));
    QCOMPARE(grabbable.notTaken(), quint64(1));
    QVERIFY(grabbable.untouched());
}

void ParkedAtBoundsTests::everyDroppedUpdateIsInALine() {
    World world;
    droppedLines.clear();
    handlerBefore = qInstallMessageHandler(keepDroppedLines);

    // the first drop is in a line at the next tick
    world.simulate(glm::vec3(100.0f, -FAR_BEYOND, 100.0f));
    world.tree->update();
    int linesAfterFirst = droppedLines.size();
    QString firstLine = droppedLines.value(0);

    // a burst with nothing after it: held for the period, then written by a tick, with no further drop needed
    for (int i = 0; i < 20; i++) {
        world.simulate(glm::vec3(100.0f, -FAR_BEYOND, 100.0f));
    }
    world.tree->update();
    int linesInsideThePeriod = droppedLines.size();
    QTest::qWait(1100);
    world.tree->update();
    int linesAfterThePeriod = droppedLines.size();
    QString secondLine = droppedLines.value(1);
    // nothing dropped since: no further line
    QTest::qWait(1100);
    world.tree->update();
    int linesAtTheEnd = droppedLines.size();

    qInstallMessageHandler(handlerBefore);
    handlerBefore = nullptr;

    QCOMPARE(linesAfterFirst, 1);
    QVERIFY2(firstLine.startsWith("1 "), qPrintable(firstLine));
    QCOMPARE(linesInsideThePeriod, 1);
    QCOMPARE(linesAfterThePeriod, 2);
    QVERIFY2(secondLine.startsWith("20 "), qPrintable(secondLine));
    QCOMPARE(linesAtTheEnd, 2);
    QCOMPARE(world.dropped(), quint64(21));
}

// ---- a sender who may only move the box: it may come in and nothing more, and the box is one anyone may grab

void ParkedAtBoundsTests::aMoversPlaceAtTheBoundsIsNotTaken_data() {
    QTest::addColumn<int>("kind");
    QTest::newRow("a simulator's update naming the sender") << 0;
    QTest::newRow("the simulator cleared, at rest") << 1;
    QTest::newRow("no simulator named, at rest") << 2;
    QTest::newRow("with other properties and the same parent") << 3;
    QTest::newRow("a place without end") << 4;
    QTest::newRow("another bound than the one it is parked at") << 5;
}

void ParkedAtBoundsTests::aMoversPlaceAtTheBoundsIsNotTaken() {
    QFETCH(int, kind);
    World world(false, true);
    EntityItemProperties update;
    update.setPosition(glm::vec3(100.0f, -BOUND, 100.0f));
    switch (kind) {
        case 0:
            update.setPosition(glm::vec3(100.0f, -FAR_BEYOND, 100.0f));
            update.setVelocity(glm::vec3(0.0f, -50.0f, 0.0f));
            update.setSimulationOwner(world.guest->getUUID(), VOLUNTEER_SIMULATION_PRIORITY);
            break;
        case 1:
            update.setVelocity(glm::vec3(0.0f));
            update.clearSimulationOwner();
            break;
        case 2:
            update.setVelocity(glm::vec3(0.0f));
            break;
        case 3:
            update.setVelocity(glm::vec3(0.0f));
            update.setAngularVelocity(glm::vec3(0.0f, 1.0f, 0.0f));
            update.setRotation(glm::quat(glm::vec3(0.0f, 1.0f, 0.0f)));
            update.setParentID(QUuid());
            update.setName("another name");
            update.setQueryAACube(AACube(glm::vec3(99.0f, -BOUND, 99.0f), 2.0f));
            break;
        case 4:
            update.setPosition(glm::vec3(100.0f, -WITHOUT_END, 100.0f));
            break;
        case 5:
            update.setPosition(glm::vec3(BOUND, -world.limit, 100.0f));
            break;
    }
    glm::quat rotationBefore = world.box()->getWorldOrientation();

    QVERIFY(!world.send(update, world.guest));
    QCOMPARE(world.notTaken(), quint64(1));
    QCOMPARE(world.answered(), quint64(1));
    QCOMPARE(world.dropped(), quint64(0));
    world.ticks(10);

    glm::vec3 place = world.box()->getWorldPosition();
    qInfo().noquote() << "MOVER |" << QTest::currentDataTag() << "| at the end:" << place.x << place.y << place.z
        << "| in the save:" << world.savedPlace().y << "| not taken" << world.notTaken() << "answered" << world.answered();
    QVERIFY(world.untouched());
    QVERIFY(!world.box()->hasLocalAngularVelocity());
    QVERIFY(world.box()->getWorldOrientation() == rotationBefore);
    QCOMPARE(world.box()->getName(), QString("box"));
    QVERIFY(world.savedAt(world.parked));
}

void ParkedAtBoundsTests::aMoverPutsTheParkedEntityBackInside() {
    World world(false, true);
    glm::vec3 inside(100.0f, -BOUND + 44.0f, 100.0f);
    EntityItemProperties update;
    update.setPosition(inside);
    update.setVelocity(glm::vec3(0.0f));
    world.send(update, world.guest);
    QCOMPARE(world.notTaken(), quint64(0));
    QCOMPARE(world.box()->getWorldPosition(), inside);
    world.ticks(10);
    QCOMPARE(world.box()->getWorldPosition(), inside);
    QVERIFY(world.savedAt(inside));
}

void ParkedAtBoundsTests::anEditorsMoveToTheBoundLandsAtTheBound() {
    // someone who may change the box puts it at the bound, at rest: it is taken, and it is left there
    World world(false, true);
    glm::vec3 atTheBound(100.0f, -BOUND, 100.0f);
    world.edit(atTheBound);
    QCOMPARE(world.notTaken(), quint64(0));
    QCOMPARE(world.dropped(), quint64(0));
    QCOMPARE(world.box()->getWorldPosition(), atTheBound);
    world.ticks(10);
    QCOMPARE(world.box()->getWorldPosition(), atTheBound);
    QVERIFY(world.savedAt(atTheBound));
}

void ParkedAtBoundsTests::anEditorsEditWithOtherPropertiesPasses() {
    // the same sender's edit of the place and of something else, naming no simulator: taken whole
    World world(false, true);
    glm::vec3 atTheBound(100.0f, -BOUND, 100.0f);
    EntityItemProperties update;
    update.setPosition(atTheBound);
    update.setVelocity(glm::vec3(0.0f));
    update.setName("another name");
    QVERIFY(world.send(update, world.simulator));
    QCOMPARE(world.notTaken(), quint64(0));
    QCOMPARE(world.dropped(), quint64(0));
    QCOMPARE(world.box()->getWorldPosition(), atTheBound);
    QCOMPARE(world.box()->getName(), QString("another name"));
}

void ParkedAtBoundsTests::aMoversUpdateNamingAParentPassesWhole() {
    // the parent rules decide an update that names another parent: this rule lets it by, even with a place at the bound
    World world(false, true);
    QUuid parent("{d0000000-0000-0000-0000-0000000000aa}");
    EntityItemProperties update;
    update.setPosition(glm::vec3(100.0f, -BOUND, 100.0f));
    update.setVelocity(glm::vec3(0.0f));
    update.setParentID(parent);
    world.send(update, world.guest);
    QCOMPARE(world.notTaken(), quint64(0));
    QCOMPARE(world.answered(), quint64(0));
    QCOMPARE(world.box()->getParentID(), parent);
}

void ParkedAtBoundsTests::aMoversSpeedWithoutAPlaceEndsParked() {
    // an update with a speed and no place is taken as ever: if the box then leaves the bounds it is parked again
    World world(false, true);
    for (int i = 0; i < 3; i++) {
        EntityItemProperties update;
        update.setVelocity(glm::vec3(0.0f, -50.0f, 0.0f));
        bool taken = world.send(update, world.guest);
        bool moved = false;
        float lowest = world.box()->getWorldPosition().y;
        int ticksToRest = 0;
        for (; ticksToRest < 150; ticksToRest++) {
            world.ticks(1);
            auto box = world.box();
            lowest = glm::min(lowest, box->getWorldPosition().y);
            moved = moved || box->getWorldPosition() != world.parked;
            if (ticksToRest >= 5 && !box->hasLocalVelocity() && box->getWorldPosition() == world.parked) {
                break;
            }
        }
        glm::vec3 place = world.box()->getWorldPosition();
        qInfo().noquote() << "SPEED ONLY | update" << (i + 1) << "| taken" << taken << "| moved away" << moved
            << "| lowest y" << lowest << "| at rest after" << ticksToRest << "ticks | at the end:" << place.x << place.y << place.z
            << "| speed" << glm::length(world.box()->getWorldVelocity()) << "| dynamic" << world.box()->getDynamic()
            << "| parks for this update:" << (moved ? 1 : 0);
    }
    QCOMPARE(world.notTaken(), quint64(0));
    glm::vec3 place = world.box()->getWorldPosition();
    QVERIFY2(finite(place), "the place is no number");
    QVERIFY2(world.untouched(), qPrintable(QString("at the end: %1 %2 %3").arg(place.x).arg(place.y).arg(place.z)));
    QVERIFY(world.savedAt(world.parked));
}

void ParkedAtBoundsTests::aMoverIsAnsweredAtMostOnceASecond() {
    World world(false, true);
    droppedLines.clear();
    handlerBefore = qInstallMessageHandler(keepDroppedLines);

    EntityItemProperties update;
    update.setPosition(glm::vec3(100.0f, -BOUND, 100.0f));
    update.setVelocity(glm::vec3(0.0f));
    for (int i = 0; i < 20; i++) {
        world.send(update, world.guest);
    }
    quint64 notTakenAfterTheBurst = world.notTaken(), answeredAfterTheBurst = world.answered();
    world.tree->update();
    QString line = droppedLines.value(0);
    QTest::qWait(1100);
    world.send(update, world.guest);
    quint64 answeredASecondLater = world.answered();

    qInstallMessageHandler(handlerBefore);
    handlerBefore = nullptr;

    QCOMPARE(notTakenAfterTheBurst, quint64(20));
    QCOMPARE(answeredAfterTheBurst, quint64(1));
    QCOMPARE(answeredASecondLater, quint64(2));
    QVERIFY2(line.contains("20 " + NOT_TAKEN_LINE) && line.contains("1 of them answered"), qPrintable(line));
    QVERIFY(world.untouched());
}
