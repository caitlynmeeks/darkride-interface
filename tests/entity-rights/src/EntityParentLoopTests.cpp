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
#include <DependencyManager.h>
#include <EntityEditPacketSender.h>
#include <EntityItem.h>
#include <EntityItemProperties.h>
#include <EntityScriptingInterface.h>
#include <EntityTree.h>
#include <NodeList.h>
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
// treat both the same
EntityItemProperties box(const QString& name, const QUuid& parentID = QUuid()) {
    EntityItemProperties properties;
    properties.setType(EntityTypes::Box);
    properties.setEntityHostType(entity::HostType::LOCAL);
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
}

void EntityParentLoopTests::init() {
    finderKnowsMe = true;
    myAvatar()->setParentID(QUuid());  // standing on nothing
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
