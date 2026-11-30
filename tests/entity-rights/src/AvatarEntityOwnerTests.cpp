//
//  AvatarEntityOwnerTests.cpp
//  tests/entity-rights/src
//
//  What another avatar's data may remove from this computer's tree (EntityTree::deleteAvatarEntitiesOf, as the avatar
//  code calls it when an avatar drops an avatar entity and when it leaves): only the avatar entities that avatar wears,
//  with their local children as any delete takes them, on this computer only. The world's entities, this computer's
//  own entities and another avatar's stay, and nothing is sent to the entity server.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AvatarEntityOwnerTests.h"

#include <AccountManager.h>
#include <AddressManager.h>
#include <EntityItemProperties.h>
#include <EntitySimulation.h>
#include <EntityTree.h>
#include <EntityTypes.h>
#include <NodeList.h>
#include <SharedUtil.h>
#include <SpatialParentFinder.h>
#include <DepartedAvatarEntities.h>
#include <EntityTreeElement.h>

QTEST_GUILESS_MAIN(AvatarEntityOwnerTests)

namespace {

class TreeParentFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestablePointer found = entityTree ? entityTree->findByID(parentID) : SpatiallyNestablePointer();
        success = found != nullptr;
        return found;
    }
};

// counts the deletes a client tree would send to the entity server
class CountingSimulation : public EntitySimulation {
public:
    void queueEraseDomainEntity(const QUuid& id) const override { erased.push_back(id); }
    mutable std::vector<QUuid> erased;
};

const QUuid AVATAR_X("{b0000000-0000-0000-0000-00000000000a}");
const QUuid AVATAR_Y("{b0000000-0000-0000-0000-00000000000b}");

// a visitor's tree: the world's entities, this computer's own, and two other avatars' avatar entities
struct VisitorTree {
    EntityTreePointer tree;
    std::shared_ptr<CountingSimulation> simulation { std::make_shared<CountingSimulation>() };
    EntityItemID domainID { QUuid("{c0000000-0000-0000-0000-000000000001}") };
    EntityItemID localID { QUuid("{c0000000-0000-0000-0000-000000000002}") };
    EntityItemID mineID { QUuid("{c0000000-0000-0000-0000-000000000003}") };      // this computer's avatar's
    EntityItemID xWornID { QUuid("{c0000000-0000-0000-0000-000000000004}") };     // avatar X's
    EntityItemID yWornID { QUuid("{c0000000-0000-0000-0000-000000000005}") };     // avatar Y's
    EntityItemID xLocalChildID { QUuid("{c0000000-0000-0000-0000-000000000006}") };   // local, child of X's
    EntityItemID xDomainChildID { QUuid("{c0000000-0000-0000-0000-000000000007}") };  // the world's, child of X's

    VisitorTree() {
        tree = EntityTreePointer(new EntityTree());
        tree->createRootElement();
        // the simulation points back at its tree before the tree takes it (setSimulation asserts so in a debug build)
        simulation->setEntityTree(tree);
        tree->setSimulation(simulation);
        // a client tree takes a world's entity from addEntity only with rights to make one, or serverless; the world's
        // entities stand here for the ones the entity server sends
        tree->setIsServerlessMode(true);
        add(domainID, entity::HostType::DOMAIN);
        add(localID, entity::HostType::LOCAL);
        add(mineID, entity::HostType::AVATAR, AVATAR_SELF_ID);
        add(xWornID, entity::HostType::AVATAR, AVATAR_X);
        add(yWornID, entity::HostType::AVATAR, AVATAR_Y);
        add(xLocalChildID, entity::HostType::LOCAL, QUuid(), xWornID);
        add(xDomainChildID, entity::HostType::DOMAIN, QUuid(), xWornID);
    }

    void add(const EntityItemID& id, entity::HostType hostType, const QUuid& owner = QUuid(), const QUuid& parent = QUuid()) {
        EntityItemProperties properties;
        properties.setType(EntityTypes::Box);
        properties.setPosition(glm::vec3(100.0f));
        properties.setDimensions(glm::vec3(0.5f));
        properties.setEntityHostType(hostType);
        if (!owner.isNull()) {
            properties.setOwningAvatarID(owner);
        }
        if (!parent.isNull()) {
            properties.setParentID(parent);
        }
        properties.setCreated(usecTimestampNow());
        tree->withWriteLock([&] { tree->addEntity(id, properties); });
    }

    bool has(const EntityItemID& id) {
        EntityItemPointer entity;
        tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(id); });
        return entity != nullptr;
    }

    EntityItemPointer find(const EntityItemID& id) {
        EntityItemPointer entity;
        tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(id); });
        return entity;
    }

    std::vector<EntityItemID> everyID() const {
        return { domainID, localID, mineID, xWornID, yWornID, xLocalChildID, xDomainChildID };
    }
};

} // namespace

void AvatarEntityOwnerTests::initTestCase() {
    // the node list reaches for the account manager (its signals at construction, its domain connect later)
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>();
}

void AvatarEntityOwnerTests::testAvatarEntityOf() {
    VisitorTree visitor;
    for (const auto& id : visitor.everyID()) {
        QVERIFY(visitor.has(id));
    }
    QVERIFY(visitor.find(visitor.xWornID)->isAvatarEntityOf(AVATAR_X));
    QVERIFY(!visitor.find(visitor.xWornID)->isAvatarEntityOf(AVATAR_Y));
    QVERIFY(!visitor.find(visitor.domainID)->isAvatarEntityOf(AVATAR_X));
    QVERIFY(!visitor.find(visitor.localID)->isAvatarEntityOf(AVATAR_X));
    QVERIFY(!visitor.find(visitor.mineID)->isAvatarEntityOf(AVATAR_X));
    QVERIFY(!visitor.find(visitor.mineID)->isAvatarEntityOf(AVATAR_SELF_ID));
    QVERIFY(!visitor.find(visitor.mineID)->isAvatarEntityOf(QUuid()));
}

void AvatarEntityOwnerTests::testDeleteOnlyThatAvatarsEntities() {
    VisitorTree visitor;
    // avatar X's data names every entity in the tree
    visitor.tree->deleteAvatarEntitiesOf(AVATAR_X, visitor.everyID());

    QVERIFY(!visitor.has(visitor.xWornID));
    QVERIFY(!visitor.has(visitor.xLocalChildID));  // a local child goes with its parent, as with any delete
    QVERIFY(visitor.has(visitor.domainID));
    QVERIFY(visitor.has(visitor.localID));
    QVERIFY(visitor.has(visitor.mineID));
    QVERIFY(visitor.has(visitor.yWornID));
    QVERIFY(visitor.has(visitor.xDomainChildID));
    QVERIFY(visitor.simulation->erased.empty());

    // the control: the general client delete sends a world entity's delete to the entity server
    visitor.tree->deleteEntitiesByID({ visitor.domainID }, true, true);
    QCOMPARE(visitor.simulation->erased.size(), (size_t)1);
}

void AvatarEntityOwnerTests::testNoAvatarRemovesNothing() {
    VisitorTree visitor;
    visitor.tree->deleteAvatarEntitiesOf(QUuid(), visitor.everyID());
    visitor.tree->deleteAvatarEntitiesOf(AVATAR_SELF_ID, visitor.everyID());
    for (const auto& id : visitor.everyID()) {
        QVERIFY(visitor.has(id));
    }
    QVERIFY(visitor.simulation->erased.empty());
}

// The id is written into saved avatar entities, so its value must never change; SharedUtil.h gives it as numbers.
void AvatarEntityOwnerTests::testSelfIdValue() {
    QCOMPARE(AVATAR_SELF_ID, QUuid("{00000000-0000-0000-0000-000000000001}"));
    QCOMPARE(AVATAR_SELF_ID.toString(), QString("{00000000-0000-0000-0000-000000000001}"));
}

// An avatar's worn item of a root and three children goes whole when the avatar's ids go to the delete: made either way
// round, under either of two sets of ids, its root on the wearer or on nothing, with or without the tree's pre-update
// between; the local child of one of its parts goes too, the world's entity and another avatar's on its root stay,
// nothing goes to the entity server, the avatar's own come back, and no entity of the avatar's is left in the tree.
void AvatarEntityOwnerTests::testDeleteTakesEveryPart() {
    const EntityItemID kids[3] = { QUuid("{d0000000-0000-4000-8000-000000000011}"),
                                   QUuid("{d0000000-0000-4000-8000-000000000012}"),
                                   QUuid("{d0000000-0000-4000-8000-000000000013}") };
    const EntityItemID rootIds[2] = { QUuid("{d0000000-0000-4000-8000-000000000001}"),
                                      QUuid("{d0000000-0000-4000-8000-0000000000f0}") };
    const EntityItemID localOnKid(QUuid("{d0000000-0000-4000-8000-000000000021}"));
    const EntityItemID worldOnRoot(QUuid("{d0000000-0000-4000-8000-000000000022}"));
    const EntityItemID yOnRoot(QUuid("{d0000000-0000-4000-8000-000000000023}"));
    for (int idSet = 0; idSet < 2; ++idSet) {
        for (int kidsMadeFirst = 0; kidsMadeFirst < 2; ++kidsMadeFirst) {
            for (int rootOnWearer = 0; rootOnWearer < 2; ++rootOnWearer) {
                for (int preUpdate = 0; preUpdate < 2; ++preUpdate) {
                    const QString which = QString("idSet %1 kidsMadeFirst %2 rootOnWearer %3 preUpdate %4")
                        .arg(idSet).arg(kidsMadeFirst).arg(rootOnWearer).arg(preUpdate);
                    VisitorTree visitor;
                    const EntityItemID root = rootIds[idSet];
                    auto makeRoot = [&] {
                        visitor.add(root, entity::HostType::AVATAR, AVATAR_X, rootOnWearer ? AVATAR_X : QUuid());
                    };
                    auto makeKids = [&] {
                        for (const auto& kid : kids) {
                            visitor.add(kid, entity::HostType::AVATAR, AVATAR_X, root);
                        }
                    };
                    if (kidsMadeFirst) {
                        makeKids();
                        makeRoot();
                    } else {
                        makeRoot();
                        makeKids();
                    }
                    visitor.add(localOnKid, entity::HostType::LOCAL, QUuid(), kids[0]);
                    visitor.add(worldOnRoot, entity::HostType::DOMAIN, QUuid(), root);
                    visitor.add(yOnRoot, entity::HostType::AVATAR, AVATAR_Y, root);
                    if (preUpdate) {
                        visitor.tree->preUpdate();
                    }
                    for (const auto& id : { root, kids[0], kids[1], kids[2], localOnKid, worldOnRoot, yOnRoot }) {
                        QVERIFY2(visitor.has(id), qPrintable(which));
                    }

                    // the avatar's ids as its data holds them (a map, in id order)
                    std::vector<EntityItemID> ids { root, kids[0], kids[1], kids[2], visitor.xWornID };
                    std::sort(ids.begin(), ids.end(), [](const EntityItemID& a, const EntityItemID& b) {
                        return (QUuid)a < (QUuid)b;
                    });
                    const std::vector<EntityItemPointer> theirs = visitor.tree->deleteAvatarEntitiesOf(AVATAR_X, ids);

                    QVERIFY2(theirs.size() == 5, qPrintable(which));
                    for (const auto& id : { root, kids[0], kids[1], kids[2], visitor.xWornID, localOnKid }) {
                        QVERIFY2(!visitor.has(id), qPrintable(which));
                    }
                    // what a walk of the tree by owner would find: nothing of the avatar's
                    int stillTheirs = 0;
                    std::vector<EntityItemID> everyMade = visitor.everyID();
                    everyMade.insert(everyMade.end(), { root, kids[0], kids[1], kids[2], localOnKid, worldOnRoot, yOnRoot });
                    for (const auto& id : everyMade) {
                        EntityItemPointer entity = visitor.find(id);
                        stillTheirs += entity && entity->isAvatarEntityOf(AVATAR_X) ? 1 : 0;
                    }
                    QVERIFY2(stillTheirs == 0, qPrintable(which));
                    for (const auto& entity : theirs) {
                        QVERIFY2(!entity->getElement(), qPrintable(which));
                    }
                    for (const auto& id : { worldOnRoot, yOnRoot, visitor.yWornID, visitor.domainID, visitor.localID,
                                            visitor.mineID, visitor.xDomainChildID }) {
                        QVERIFY2(visitor.has(id), qPrintable(which));
                    }
                    QVERIFY2(visitor.simulation->erased.empty(), qPrintable(which));
                }
            }
        }
    }
}

// A delete removes every entity it was given: the row first checks where this one is filed, then that the delete leaves
// nothing of it.
void AvatarEntityOwnerTests::testDeleteRemovesEveryEntityGiven() {
    VisitorTree visitor;
    const EntityItemID given(QUuid("{d0000000-0000-4000-8000-000000000041}"));
    visitor.add(given, entity::HostType::LOCAL, QUuid(), QUuid("{d0000000-0000-4000-8000-0000000000aa}"));
    EntityItemPointer entity = visitor.find(given);
    QVERIFY(entity && entity->getElement());
    QVERIFY(entity->getElement()->getAACube().getScale() < 0.01f);

    visitor.tree->deleteEntitiesByID({ given }, true, true);
    QVERIFY(!visitor.has(given));
    QVERIFY(!entity->getElement());
    for (const auto& id : visitor.everyID()) {
        QVERIFY(visitor.has(id));
    }
}

// The same on a server's tree: a world entity's delete leaves nothing of it (not in an element, so not in a save, and
// not in the id map), and its id is in the recently-deleted list once, for the clients.
void AvatarEntityOwnerTests::testServerDeleteRemovesEveryEntityGiven() {
    EntityTreePointer tree(new EntityTree());
    tree->createRootElement();
    tree->setIsServer(true);
    auto simulation = std::make_shared<CountingSimulation>();
    simulation->setEntityTree(tree);
    tree->setSimulation(simulation);
    const EntityItemID given(QUuid("{d0000000-0000-4000-8000-000000000051}"));
    EntityItemProperties properties;
    properties.setType(EntityTypes::Box);
    properties.setPosition(glm::vec3(100.0f));
    properties.setDimensions(glm::vec3(0.5f));
    properties.setEntityHostType(entity::HostType::DOMAIN);
    properties.setParentID(QUuid("{d0000000-0000-4000-8000-0000000000bb}"));
    properties.setCreated(usecTimestampNow());
    tree->withWriteLock([&] { tree->addEntity(given, properties); });
    EntityItemPointer entity;
    tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(given); });
    QVERIFY(entity && entity->getElement());
    QVERIFY(entity->getElement()->getAACube().getScale() < 0.01f);

    tree->deleteEntitiesByID({ given }, true, true);
    EntityItemPointer after;
    tree->withReadLock([&] { after = tree->findEntityByEntityItemID(given); });
    QVERIFY(!after);
    QVERIFY(!entity->getElement());
    QCOMPARE(tree->getRecentlyDeletedEntityIDs().values().count(given), 1);
}

// The delete's walk itself, as deleteEntitiesByPointer runs it: on an ordinary delete of 1,000 entities spread over a
// 500 m cube it reaches every one, so none is left for the step after it; the row's three others are the ones the step
// after it takes. Prints the two counts.
void AvatarEntityOwnerTests::testDeleteWalkLeavesNoneOnOrdinaryDeletes() {
    VisitorTree visitor;
    std::vector<EntityItemPointer> ordinary;
    for (int i = 0; i < 1000; ++i) {
        EntityItemID id(QUuid::createUuid());
        EntityItemProperties properties;
        properties.setType(EntityTypes::Box);
        properties.setPosition(glm::vec3((float)(i % 10) * 50.0f, (float)((i / 10) % 10) * 50.0f,
                                         (float)(i / 100) * 50.0f) - glm::vec3(250.0f));
        properties.setDimensions(glm::vec3(1.0f));
        properties.setEntityHostType(entity::HostType::LOCAL);
        properties.setCreated(usecTimestampNow());
        visitor.tree->withWriteLock([&] { visitor.tree->addEntity(id, properties); });
        ordinary.push_back(visitor.find(id));
        QVERIFY(ordinary.back() && ordinary.back()->getElement());
    }
    std::vector<EntityItemPointer> given;
    for (int i = 0; i < 3; ++i) {
        EntityItemID id(QUuid::createUuid());
        visitor.add(id, entity::HostType::LOCAL, QUuid(), QUuid("{d0000000-0000-4000-8000-0000000000aa}"));
        given.push_back(visitor.find(id));
        QVERIFY(given.back() && given.back()->getElement());
    }

    auto leftAfterWalk = [&](const std::vector<EntityItemPointer>& entities) {
        DeleteEntityOperator theOperator(visitor.tree);
        for (const auto& entity : entities) {
            theOperator.addEntityToDeleteList(entity);
        }
        int left = 0;
        visitor.tree->withWriteLock([&] {
            visitor.tree->recurseTreeWithOperator(&theOperator);
            for (const auto& details : theOperator.getEntities()) {
                left += details.entity->getElement() == details.containingElement ? 1 : 0;
            }
        });
        return left;
    };
    const int ordinaryLeft = leftAfterWalk(ordinary);
    const int otherLeft = leftAfterWalk(given);
    qInfo().noquote() << QString("DELETEWALK ordinary 1000 left after the walk %1; the other 3 left after the walk %2")
        .arg(ordinaryLeft).arg(otherLeft);
    QCOMPARE(ordinaryLeft, 0);
    QCOMPARE(otherLeft, 3);
}

// The entities removed with an avatar that left are known by the very entity, not by its id: a report of one of them
// is taken once; another entity made later under the same id is not one of them; one nothing else holds is forgotten.
void AvatarEntityOwnerTests::testDepartedAvatarEntities() {
    VisitorTree visitor;
    EntityItemPointer worn = visitor.find(visitor.xWornID);
    EntityItemPointer other = visitor.find(visitor.yWornID);
    QVERIFY(worn && other);

    DepartedAvatarEntities departed;
    departed.add(visitor.tree->deleteAvatarEntitiesOf(AVATAR_X, { visitor.xWornID }));
    QCOMPARE(departed.size(), (size_t)1);
    QVERIFY(!departed.take(other));
    QVERIFY(departed.take(worn));
    QVERIFY(!departed.take(worn));
    QCOMPARE(departed.size(), (size_t)0);

    // the same id made again (the wearer back): a new entity, not one of the departed
    departed.add({ worn });
    visitor.add(visitor.xWornID, entity::HostType::AVATAR, AVATAR_X);
    EntityItemPointer again = visitor.find(visitor.xWornID);
    QVERIFY(again && again != worn);
    QVERIFY(!departed.take(again));

    // held elsewhere, it is kept; once only the set holds it, it is forgotten
    departed.forgetUnheld();
    QCOMPARE(departed.size(), (size_t)1);
    worn.reset();
    departed.forgetUnheld();
    QCOMPARE(departed.size(), (size_t)0);
}
