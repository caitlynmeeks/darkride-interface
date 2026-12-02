//
//  EntityParentLoopTests.cpp
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "EntityParentLoopTests.h"

#include <atomic>
#include <cstdlib>
#include <functional>

#include <QtCore/QThread>

#include <AccountManager.h>
#include <AddressManager.h>
#include <AvatarParentLoop.h>
#include <DependencyManager.h>
#include <EntityEditPacketSender.h>
#include <EntityItem.h>
#include <EntityItemProperties.h>
#include <EntityScriptingInterface.h>
#include <EntitySizeCheck.h>
#include <EntityTree.h>
#include <NodeList.h>
#include <ScriptCaller.h>
#include <SharedUtil.h>
#include <SimulationFlags.h>
#include <SpatialParentFinder.h>
#include <SpatiallyNestable.h>

QTEST_GUILESS_MAIN(EntityParentLoopTests)

namespace {

const QUuid MY_SESSION("{a0000000-0000-0000-0000-00000000000a}");
const unsigned long LOOP_WAIT_MS = 10000;

EntityTree* standInTree = nullptr;
std::atomic<bool> finderKnowsMe { true };  // off only while a row builds a loop without any walk

// my avatar, as far as parents go: found by AVATAR_SELF_ID and by its session id, and in the same tree as the
// entities, as MyAvatar is (MyAvatar::getParentTree), so an entity it sits on counts it as a child
class MyAvatarStandIn : public SpatiallyNestable {
public:
    MyAvatarStandIn() : SpatiallyNestable(NestableType::Avatar, MY_SESSION) {}
    SpatialParentTree* getParentTree() const override { return standInTree; }
    bool isMyAvatar() const override { return true; }
};

std::shared_ptr<MyAvatarStandIn>& myAvatar() {
    static std::shared_ptr<MyAvatarStandIn> avatar = std::make_shared<MyAvatarStandIn>();
    return avatar;
}

// the app's parent finder (InterfaceParentFinder): the tree's entities, then my avatar
class TreeAndMyAvatarFinder : public SpatialParentFinder {
public:
    explicit TreeAndMyAvatarFinder(std::weak_ptr<EntityTree> tree) : _tree(tree) {}
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestableWeakPointer parent;
        if (parentID.isNull()) {
            success = true;
            return parent;
        }
        if (entityTree) {
            parent = entityTree->findByID(parentID);
        } else if (auto tree = _tree.lock()) {
            parent = tree->findEntityByEntityItemID(parentID);
        }
        if (parent.expired() && finderKnowsMe && (parentID == AVATAR_SELF_ID || parentID == MY_SESSION)) {
            parent = myAvatar();
        }
        success = !parent.expired();
        return parent;
    }

private:
    std::weak_ptr<EntityTree> _tree;
};

// local entities: this test's node has no rights to change the world's, and the parent setter and the loop breaker
// treat both the same. The world's own (DOMAIN) only where a world's script must reach them, put straight into the tree
EntityItemProperties box(const QString& name, const QUuid& parentID = QUuid(),
                         entity::HostType hostType = entity::HostType::LOCAL) {
    EntityItemProperties properties;
    properties.setType(EntityTypes::Box);
    properties.setEntityHostType(hostType);
    properties.setName(name);
    properties.setPosition(glm::vec3(0.0f));
    properties.setDimensions(glm::vec3(1.0f));
    if (!parentID.isNull()) {
        properties.setParentID(parentID);
    }
    return properties;
}

QUuid addToTree(const std::shared_ptr<EntityTree>& tree, const EntityItemProperties& properties) {
    EntityItemID id(QUuid::createUuid());
    EntityItemPointer entity;
    tree->withWriteLock([&] { entity = tree->addEntity(id, properties); });
    return entity ? QUuid(id) : QUuid();
}

EntityItemPointer find(const std::shared_ptr<EntityTree>& tree, const QUuid& id) {
    EntityItemPointer entity;
    tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(id); });
    return entity;
}

// a new parent put straight into the tree under its write lock, as an edit from the entity server is applied; stamped
// now, since the tree takes only an edit newer than the entity's last one
bool setParentInTree(const std::shared_ptr<EntityTree>& tree, const QUuid& id, const QUuid& parentID) {
    EntityItemProperties properties;
    properties.setParentID(parentID);
    properties.setLastEdited(usecTimestampNow());
    bool updated = false;
    tree->withWriteLock([&] { updated = tree->updateEntity(id, properties); });
    return updated;
}

bool noBootstrapping(const std::shared_ptr<EntityTree>& tree, const QUuid& id) {
    auto entity = find(tree, id);
    return entity && (entity->getSpecialFlags() & Simulation::SPECIAL_FLAG_NO_BOOTSTRAPPING);
}

// an edit of the parent alone, as a script's Entities.editEntity(id, { parentID: ... })
EntityItemProperties parentOnly(const QUuid& parentID) {
    EntityItemProperties properties;
    properties.setParentID(parentID);
    return properties;
}

QUuid parentOf(const std::shared_ptr<EntityTree>& tree, const QUuid& id) {
    auto entity = find(tree, id);
    return entity ? entity->getParentID() : QUuid();
}

// `count` boxes, each the parent of the next: returns the last (the deepest)
QUuid chainOf(const std::shared_ptr<EntityTree>& tree, int count) {
    QUuid parent;
    for (int i = 0; i < count; ++i) {
        parent = addToTree(tree, box(QString("link %1").arg(i), parent));
    }
    return parent;
}

// the log's parent-loop refusal lines, counted
const char* const LOOP_LINE = "its parent would make a parenting loop";
std::atomic<int> loopLines { 0 };
QtMessageHandler previousHandler = nullptr;

void countLoopLines(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (message.contains(LOOP_LINE)) {
        ++loopLines;
    }
    if (previousHandler) {
        previousHandler(type, context, message);
    }
}

} // namespace

void EntityParentLoopTests::initTestCase() {
    DependencyManager::registerInheritance<LimitedNodeList, NodeList>();
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    _tree = std::make_shared<EntityTree>();
    _tree->createRootElement();
    _tree->setIsServerlessMode(true);  // a local file world: domain entities are added straight to the tree
    standInTree = _tree.get();
    DependencyManager::set<SpatialParentFinder, TreeAndMyAvatarFinder>(_tree);
    _entities = DependencyManager::set<EntityScriptingInterface>(false);
    _entities->setEntityTree(_tree);
    _packetSender = std::make_unique<EntityEditPacketSender>();
    _entities->setPacketSender(_packetSender.get());
    previousHandler = qInstallMessageHandler(countLoopLines);
}

void EntityParentLoopTests::init() {
    finderKnowsMe = true;
    myAvatar()->setParentID(QUuid());  // standing on nothing
}

void EntityParentLoopTests::cleanupTestCase() {
    qInstallMessageHandler(previousHandler);
}

namespace {

// runs `step` on a worker thread; one that hasn't returned within LOOP_WAIT_MS can't be stopped from outside, so the
// run ends here with exit code 3
void mustReturn(const char* row, const std::function<void()>& step) {
    std::unique_ptr<QThread> worker(QThread::create(step));
    worker->start();
    if (!worker->wait(LOOP_WAIT_MS)) {
        qCritical("%s: didn't return within 10 s", row);
        std::_Exit(3);
    }
}

}

void EntityParentLoopTests::eachDescendantIsFlaggedOnAnAvatarAndClearedOffIt() {
    // a head with two children and a grandchild, no loop: the walk that flags them when the head goes on my avatar
    // reaches exactly forEachDescendant's set, and the one that clears them when it comes off reaches it again
    const QUuid head = addToTree(_tree, box("head"));
    const QUuid first = addToTree(_tree, box("first", head));
    const QUuid second = addToTree(_tree, box("second", head));
    const QUuid grandchild = addToTree(_tree, box("grandchild", first));
    for (const QUuid& id : { first, second, grandchild }) {
        find(_tree, id)->getTransform();  // walked once, as every frame does: each parent counts its child
    }
    QSet<QUuid> descendants;
    find(_tree, head)->forEachDescendant([&](const SpatiallyNestablePointer& object) { descendants << object->getID(); });
    QCOMPARE(descendants, (QSet<QUuid> { first, second, grandchild }));

    QVERIFY(setParentInTree(_tree, head, AVATAR_SELF_ID));
    QCOMPARE(find(_tree, head)->getParentID(), AVATAR_SELF_ID);
    QVERIFY(noBootstrapping(_tree, head));
    for (const QUuid& id : descendants) {
        QVERIFY2(noBootstrapping(_tree, id), qPrintable(find(_tree, id)->getName()));
    }
    QVERIFY(setParentInTree(_tree, head, QUuid()));
    QVERIFY(find(_tree, head)->getParentID().isNull());
    QVERIFY(!noBootstrapping(_tree, head));
    for (const QUuid& id : descendants) {
        QVERIFY2(!noBootstrapping(_tree, id), qPrintable(find(_tree, id)->getName()));
    }
}

void EntityParentLoopTests::aLoopThroughMyAvatarIsBrokenAndEnds() {
    // my avatar sits on the box, then the box is given my avatar as its parent
    const QUuid boxID = addToTree(_tree, box("box"));
    myAvatar()->setParentID(boxID);
    myAvatar()->getTransform();  // walked, as every frame does: the box counts my avatar as its child
    QVERIFY(find(_tree, boxID)->getChildren().contains(myAvatar()));

    std::atomic<bool> taken { false };
    mustReturn("aLoopThroughMyAvatarIsBrokenAndEnds", [&] { taken = setParentInTree(_tree, boxID, AVATAR_SELF_ID); });
    QVERIFY(taken);  // the edit went in (and closed the loop) before the loop was broken
    // broken: the box's parent or mine was cleared (only the loop breaker clears one here)
    const bool boxCleared = find(_tree, boxID)->getParentID().isNull();
    const bool mineCleared = myAvatar()->getParentID().isNull();
    QVERIFY(boxCleared || mineCleared);
    QVERIFY(!(find(_tree, boxID)->getParentID() == AVATAR_SELF_ID && myAvatar()->getParentID() == boxID));
}

void EntityParentLoopTests::theParentSetterEndsOnALoopAlreadyListed() {
    // the setter's own walk, alone (no breaker, no cut): the box and my avatar each list the other as a child, as while
    // a loop lives, then the box is taken off my avatar (the no-bootstrapping flag flips). Built without any walk: the
    // finder doesn't know my avatar while the box is given it as its parent
    const QUuid boxID = addToTree(_tree, box("box"));
    const EntityItemPointer boxEntity = find(_tree, boxID);
    finderKnowsMe = false;
    QVERIFY(setParentInTree(_tree, boxID, AVATAR_SELF_ID));
    QCOMPARE(boxEntity->getParentID(), AVATAR_SELF_ID);
    myAvatar()->setParentID(boxID);
    bool found = false;
    QVERIFY(myAvatar()->getParentPointer(found) == boxEntity);  // the box lists me
    finderKnowsMe = true;
    QVERIFY(boxEntity->getParentPointer(found) == myAvatar());  // I list the box
    QVERIFY(found);
    QVERIFY(boxEntity->getChildren().contains(myAvatar()));
    QVERIFY(myAvatar()->getChildren().contains(boxEntity));
    QVERIFY(noBootstrapping(_tree, boxID));

    mustReturn("theParentSetterEndsOnALoopAlreadyListed", [&] {
        _tree->withWriteLock([&] { boxEntity->setParentID(QUuid()); });
    });
    QVERIFY(boxEntity->getParentID().isNull());
    QVERIFY(!noBootstrapping(_tree, boxID));
    QVERIFY(!myAvatar()->getChildren().contains(boxEntity));
}

void EntityParentLoopTests::anEntityToItselfIsRefused() {
    const QUuid a = addToTree(_tree, box("a"));
    QVERIFY(!a.isNull());
    QVERIFY(_entities->editEntity(a, parentOnly(a)).isNull());
    QVERIFY(parentOf(_tree, a).isNull());
}

void EntityParentLoopTests::anEntityToItsChildIsRefused() {
    const QUuid a = addToTree(_tree, box("a"));
    const QUuid child = addToTree(_tree, box("child", a));
    QCOMPARE(parentOf(_tree, child), a);
    QVERIFY(_entities->editEntity(a, parentOnly(child)).isNull());
    QVERIFY(parentOf(_tree, a).isNull());
    QCOMPARE(parentOf(_tree, child), a);
}

void EntityParentLoopTests::aChainTwoStepsBackIsRefused() {
    const QUuid a = addToTree(_tree, box("a"));
    const QUuid b = addToTree(_tree, box("b", a));
    const QUuid c = addToTree(_tree, box("c", b));
    QVERIFY(_entities->editEntity(a, parentOnly(c)).isNull());
    QVERIFY(parentOf(_tree, a).isNull());
}

void EntityParentLoopTests::theBoxUnderMyAvatarToMyAvatarIsRefused() {
    // W2's shape: my avatar sits on the box, then the box is given my avatar as its parent, by either id. Its positive
    // control is aLoopThroughMyAvatarIsBrokenAndEnds: the same edit put straight into the tree does close the loop
    const QUuid boxID = addToTree(_tree, box("box"));
    myAvatar()->setParentID(boxID);
    QVERIFY(_entities->editEntity(boxID, parentOnly(AVATAR_SELF_ID)).isNull());
    QVERIFY(_entities->editEntity(boxID, parentOnly(MY_SESSION)).isNull());
    QVERIFY(parentOf(_tree, boxID).isNull());
    QCOMPARE(myAvatar()->getParentID(), boxID);
    // and through a seat on the box
    const QUuid seat = addToTree(_tree, box("seat", boxID));
    myAvatar()->setParentID(seat);
    QVERIFY(_entities->editEntity(boxID, parentOnly(AVATAR_SELF_ID)).isNull());
    QVERIFY(parentOf(_tree, boxID).isNull());
    QCOMPARE(myAvatar()->getParentID(), seat);
}

void EntityParentLoopTests::aChainPastTheStepsIsRefused() {
    // the engine takes 30 parents above an entity and breaks a longer chain as a loop: the check draws the line there
    const int steps = avatar_parent_loop::MAX_PARENT_STEPS;
    const QUuid deepestOfThirty = chainOf(_tree, steps);
    const QUuid deepestOfMore = chainOf(_tree, steps + 1);
    QVERIFY(!deepestOfThirty.isNull() && !deepestOfMore.isNull());

    const QUuid edited = addToTree(_tree, box("edited"));
    QCOMPARE(_entities->editEntity(edited, parentOnly(deepestOfThirty)), edited);
    QCOMPARE(parentOf(_tree, edited), deepestOfThirty);
    QVERIFY(_entities->editEntity(edited, parentOnly(deepestOfMore)).isNull());
    QCOMPARE(parentOf(_tree, edited), deepestOfThirty);  // the whole edit refused: the old parent kept

    // an add: a new entity has no children, so only the steps can refuse it
    const QUuid added = _entities->addEntity(box("added", deepestOfThirty), QString("local"));
    QVERIFY(!added.isNull());
    QCOMPARE(parentOf(_tree, added), deepestOfThirty);
    QVERIFY(_entities->addEntity(box("refused", deepestOfMore), QString("local")).isNull());
}

void EntityParentLoopTests::theBoxToMyAvatarOffItIsKept() {
    // the positive control for theBoxUnderMyAvatarToMyAvatarIsRefused: the same edit with my avatar off the box goes
    // through, so that row's walk did find my avatar and its parent
    const QUuid boxID = addToTree(_tree, box("box"));
    QCOMPARE(_entities->editEntity(boxID, parentOnly(AVATAR_SELF_ID)), boxID);
    QCOMPARE(parentOf(_tree, boxID), AVATAR_SELF_ID);
    QCOMPARE(_entities->editEntity(boxID, parentOnly(QUuid())), boxID);
    QVERIFY(parentOf(_tree, boxID).isNull());
}

void EntityParentLoopTests::aSeatOnAKartIsKept() {
    const QUuid kart = addToTree(_tree, box("kart"));
    const QUuid seat = addToTree(_tree, box("seat"));
    QCOMPARE(_entities->editEntity(seat, parentOnly(kart)), seat);
    QCOMPARE(parentOf(_tree, seat), kart);
    // riding: my avatar on the seat; a cup put on the seat, the seat given its kart again
    myAvatar()->setParentID(seat);
    const QUuid cup = addToTree(_tree, box("cup"));
    QCOMPARE(_entities->editEntity(cup, parentOnly(seat)), cup);
    QCOMPARE(parentOf(_tree, cup), seat);
    QCOMPARE(_entities->editEntity(seat, parentOnly(kart)), seat);
    QCOMPARE(parentOf(_tree, seat), kart);
    // something worn while riding: its parent is me, my chain goes on through the seat and the kart, no loop
    const QUuid hat = addToTree(_tree, box("hat"));
    QCOMPARE(_entities->editEntity(hat, parentOnly(AVATAR_SELF_ID)), hat);
    QCOMPARE(parentOf(_tree, hat), AVATAR_SELF_ID);
}

void EntityParentLoopTests::aParentNotFoundHereOrNoParentIsKept() {
    const QUuid a = addToTree(_tree, box("a"));
    const QUuid notHere = QUuid::createUuid();
    QCOMPARE(_entities->editEntity(a, parentOnly(notHere)), a);
    QCOMPARE(parentOf(_tree, a), notHere);
    QCOMPARE(_entities->editEntity(a, parentOnly(QUuid())), a);
    QVERIFY(parentOf(_tree, a).isNull());
}

void EntityParentLoopTests::anAddOnMyAvatarIsKept() {
    // a new entity has no children: on my avatar, on an entity, on nothing, it is made
    const QUuid onMe = _entities->addEntity(box("on me", AVATAR_SELF_ID), QString("local"));
    QVERIFY(!onMe.isNull());
    QCOMPARE(parentOf(_tree, onMe), AVATAR_SELF_ID);
    const QUuid onIt = _entities->addEntity(box("on it", onMe), QString("local"));
    QVERIFY(!onIt.isNull());
    QCOMPARE(parentOf(_tree, onIt), onMe);
    QVERIFY(!_entities->addEntity(box("alone"), QString("local")).isNull());
}

void EntityParentLoopTests::oneLinePerEntityAndANoticeEachTime() {
    // security's count (11-29 16:15): one log line per entity however often it is refused, a notice every time
    QSignalSpy notices(EntitySizeNotices::instance(), &EntitySizeNotices::refused);
    const QUuid first = addToTree(_tree, box("first"));
    const QUuid second = addToTree(_tree, box("second"));
    const int linesBefore = loopLines.load();

    myAvatar()->setParentID(first);
    QVERIFY(_entities->editEntity(first, parentOnly(AVATAR_SELF_ID)).isNull());
    QVERIFY(_entities->editEntity(first, parentOnly(AVATAR_SELF_ID)).isNull());
    QCOMPARE(loopLines.load() - linesBefore, 1);
    QCOMPARE(notices.count(), 2);
    myAvatar()->setParentID(second);
    QVERIFY(_entities->editEntity(second, parentOnly(AVATAR_SELF_ID)).isNull());
    QCOMPARE(loopLines.load() - linesBefore, 2);  // a new entity gets its own line
    QCOMPARE(notices.count(), 3);

    const QList<QVariant> notice = notices.first();
    QCOMPARE(notice.at(0).toUuid(), first);
    QCOMPARE(notice.at(1).toString(), QString("parentID"));
    QCOMPARE(notice.at(2).toInt(), 0);
    QCOMPARE(notice.at(3).toInt(), 0);
    QCOMPARE(notice.at(4).toString(), EntityScriptingInterface::parentingLoopSentence());
    QCOMPARE(notice.at(5).toBool(), false);  // the person's own script: Build mode's status line says it
}

void EntityParentLoopTests::aWorldsScriptWithoutReachGetsTheReachRefusalFirst() {
    // a world entity and the visitor's own local entity on it; the world's script would put the world entity on the
    // visitor's: it has no reach there, so the reach refusal comes first and this check says nothing
    const QUuid world = addToTree(_tree, box("world", QUuid(), entity::HostType::DOMAIN));
    const QUuid visitors = _entities->addEntity(box("visitor's", world), QString("local"));
    QVERIFY(!world.isNull() && !visitors.isNull());
    QCOMPARE(parentOf(_tree, visitors), world);
    QSignalSpy notices(EntitySizeNotices::instance(), &EntitySizeNotices::refused);
    const int linesBefore = loopLines.load();
    {
        ScriptCaller::WorldScope byWorld(true);
        QVERIFY(_entities->editEntity(world, parentOnly(visitors)).isNull());
    }
    QCOMPARE(notices.count(), 0);
    QCOMPARE(loopLines.load(), linesBefore);
    QVERIFY(parentOf(_tree, world).isNull());
    // the person's own script, which has the reach: this check refuses it
    QVERIFY(_entities->editEntity(world, parentOnly(visitors)).isNull());
    QCOMPARE(notices.count(), 1);
    QCOMPARE(loopLines.load() - linesBefore, 1);
    QVERIFY(parentOf(_tree, world).isNull());
}

void EntityParentLoopTests::aWorldsScriptsLoopIsNotedAsTheWorlds() {
    // between the world's own entities: refused, and the notice says a world's script made it (no status line)
    const QUuid a = addToTree(_tree, box("a", QUuid(), entity::HostType::DOMAIN));
    const QUuid b = addToTree(_tree, box("b", a, entity::HostType::DOMAIN));
    QSignalSpy notices(EntitySizeNotices::instance(), &EntitySizeNotices::refused);
    {
        ScriptCaller::WorldScope byWorld(true);
        QVERIFY(_entities->editEntity(a, parentOnly(b)).isNull());
    }
    QVERIFY(parentOf(_tree, a).isNull());
    QCOMPARE(notices.count(), 1);
    QCOMPARE(notices.first().at(5).toBool(), true);
    // the control: the world's script may give its own entity a parent of its own that makes no loop. Both checks let
    // it through (the id comes back, nothing said); this node has no rights to change the world's entities, so the
    // edit isn't applied to its own tree and only the call is read here
    const QUuid c = addToTree(_tree, box("c", QUuid(), entity::HostType::DOMAIN));
    const int linesBefore = loopLines.load();
    {
        ScriptCaller::WorldScope byWorld(true);
        QCOMPARE(_entities->editEntity(a, parentOnly(c)), a);
    }
    QCOMPARE(notices.count(), 1);
    QCOMPARE(loopLines.load(), linesBefore);
}

void EntityParentLoopTests::anIdNotHereIsNotWalkedOrLogged() {
    // ids this app doesn't have, given a parent past the steps: not walked, so nothing said, as before the check (the
    // app's own interface then refuses an edit of an entity it doesn't know; this test's sends it on)
    const QUuid deepestOfMore = chainOf(_tree, avatar_parent_loop::MAX_PARENT_STEPS + 1);
    QSignalSpy notices(EntitySizeNotices::instance(), &EntitySizeNotices::refused);
    const int linesBefore = loopLines.load();
    for (int i = 0; i < 2000; ++i) {
        _entities->editEntity(QUuid::createUuid(), parentOnly(deepestOfMore));
    }
    QCOMPARE(notices.count(), 0);
    QCOMPARE(loopLines.load(), linesBefore);
}

void EntityParentLoopTests::theLinesStopAtTheirCap() {
    // security's count (11-29 22:0x): 2,000 entities refused one after another give at most the cap's lines (1,000,
    // MAX_PARENT_LOOP_REPORTED), and once it is reached no more, while the notice still goes every time
    const int CAP = 1000;
    const QUuid deepestOfMore = chainOf(_tree, avatar_parent_loop::MAX_PARENT_STEPS + 1);
    QSignalSpy notices(EntitySizeNotices::instance(), &EntitySizeNotices::refused);
    const int linesBefore = loopLines.load();
    int linesAfterTheFirstThousand = 0;
    for (int i = 0; i < 2 * CAP; ++i) {
        const QUuid refused = addToTree(_tree, box(QString("refused %1").arg(i)));
        QVERIFY(_entities->editEntity(refused, parentOnly(deepestOfMore)).isNull());
        if (i == CAP - 1) {
            linesAfterTheFirstThousand = loopLines.load();
        }
    }
    QVERIFY(loopLines.load() - linesBefore > 0);
    QVERIFY(loopLines.load() - linesBefore <= CAP);
    QCOMPARE(loopLines.load(), linesAfterTheFirstThousand);  // the set was full by then: the second thousand said nothing
    QCOMPARE(notices.count(), 2 * CAP);
}
