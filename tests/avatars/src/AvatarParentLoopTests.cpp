//
//  AvatarParentLoopTests.cpp
//  tests/avatars/src
//
//  My avatar may not be given a parent that makes a parenting loop (the walk made when the parent is set), and the loop
//  breaker clears an avatar with the base setters, not the avatar's own.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AvatarParentLoopTests.h"

#include <algorithm>
#include <memory>

#include <AvatarParentLoop.h>
#include <DependencyManager.h>
#include <SharedUtil.h>
#include <SpatialParentFinder.h>
#include <SpatiallyNestable.h>

QTEST_GUILESS_MAIN(AvatarParentLoopTests)

namespace {

const QUuid ME("{a0000000-0000-0000-0000-00000000000a}");

QUuid id(int n) {
    return QUuid(QString("{d0000000-0000-0000-0000-%1}").arg(n, 12, 10, QChar('0')));
}

// a parent table for the walk: each id's parent id; an id not in it isn't found here
avatar_parent_loop::ParentOf parentsIn(const QHash<QUuid, QUuid>& parents) {
    return [parents](const QUuid& id, bool& found) {
        found = parents.contains(id);
        return parents.value(id);
    };
}

// a chain of entities id(first) -> id(first + 1) -> ... -> id(first + count - 1) -> last
QHash<QUuid, QUuid> chain(int first, int count, const QUuid& last) {
    QHash<QUuid, QUuid> parents;
    for (int n = first; n < first + count; ++n) {
        parents[id(n)] = n + 1 < first + count ? id(n + 1) : last;
    }
    return parents;
}

// what the stand-ins' parent finder finds
QHash<QUuid, SpatiallyNestableWeakPointer>& standIns() {
    static QHash<QUuid, SpatiallyNestableWeakPointer> found;
    return found;
}

class StandInFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestablePointer found = standIns().value(parentID).lock();
        success = found != nullptr;
        return found;
    }
};

// A walk inside a stand-in's own setter deeper than this stops walking, so a breaker that calls that setter again and
// again gives a failed row and the run goes on (the positive control).
const int MAX_OWN_SETTER_DEPTH = 3;

// A nestable whose own setParentID counts its calls and, when it walks first, works out its place through the parent
// chain before it sets the parent. Its query cube is always up to date, so setting a parent doesn't walk: each row's own
// walk trips the loop.
class StandIn : public SpatiallyNestable {
public:
    StandIn(NestableType type, const QUuid& id, bool walksFirst) :
        SpatiallyNestable(type, id), _walksFirst(walksFirst) {}

    void setParentID(const QUuid& parentID) override {
        static thread_local int depth = 0;
        ++setParentIDCalls;
        ++depth;
        deepestSetter = std::max(deepestSetter, depth);
        if (_walksFirst && depth <= MAX_OWN_SETTER_DEPTH) {
            bool success;
            getTransform(success);
        }
        SpatiallyNestable::setParentID(parentID);
        --depth;
    }

    bool queryAACubeNeedsUpdate() const override { return false; }

    int setParentIDCalls { 0 };
    int deepestSetter { 0 };

private:
    const bool _walksFirst;
};

using StandInPointer = std::shared_ptr<StandIn>;

StandInPointer standIn(NestableType type, int n, bool walksFirst) {
    StandInPointer made = std::make_shared<StandIn>(type, id(n), walksFirst);
    standIns()[made->getID()] = made;
    return made;
}

// parents a stand-in without its own setter (one that walks first would walk the loop being made)
void setParentByBase(const StandInPointer& child, const StandInPointer& parent) {
    child->SpatiallyNestable::setParentID(parent->getID());
}

// a walk of the stand-in's place, as each frame's is
void walk(const StandInPointer& nestable) {
    bool success;
    nestable->getTransform(success);
}

}

void AvatarParentLoopTests::initTestCase() {
    DependencyManager::set<SpatialParentFinder, StandInFinder>();
}

void AvatarParentLoopTests::myAvatarItselfIsALoop() {
    QVERIFY(avatar_parent_loop::wouldLoop(AVATAR_SELF_ID, ME, parentsIn({})));
    QVERIFY(avatar_parent_loop::wouldLoop(ME, ME, parentsIn({})));
}

void AvatarParentLoopTests::anEntityOnMyAvatarIsALoop() {
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn({ { id(1), ME } })));
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn({ { id(1), AVATAR_SELF_ID } })));
}

void AvatarParentLoopTests::aChainBackToMyAvatarIsALoop() {
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn(chain(1, 2, ME))));
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn(chain(1, 2, AVATAR_SELF_ID))));
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn(chain(1, avatar_parent_loop::MAX_PARENT_STEPS - 1, ME))));
}

void AvatarParentLoopTests::aChainPastTheCapIsALoop() {
    const int cap = avatar_parent_loop::MAX_PARENT_STEPS;
    QVERIFY(!avatar_parent_loop::wouldLoop(id(1), ME, parentsIn(chain(1, cap, QUuid()))));
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn(chain(1, cap + 1, QUuid()))));
}

void AvatarParentLoopTests::aLoopNotThroughMyAvatarIsALoop() {
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn({ { id(1), id(2) }, { id(2), id(1) } })));
    QVERIFY(avatar_parent_loop::wouldLoop(id(1), ME, parentsIn({ { id(1), id(1) } })));
}

void AvatarParentLoopTests::aWorldChainEndingInNoParentIsKept() {
    // a seat on a kart: the rider's parent as vehicles.js sets it
    QVERIFY(!avatar_parent_loop::wouldLoop(id(1), ME, parentsIn(chain(1, 2, QUuid()))));
    // another person's avatar on the way up is not this rule's business (the mixer and others' apps judge it)
    const QUuid anotherAvatar("{b0000000-0000-0000-0000-00000000000b}");
    QVERIFY(!avatar_parent_loop::wouldLoop(id(1), ME, parentsIn({ { id(1), anotherAvatar }, { anotherAvatar, QUuid() } })));
}

void AvatarParentLoopTests::aParentNotFoundHereIsKept() {
    QVERIFY(!avatar_parent_loop::wouldLoop(id(1), ME, parentsIn({})));
    QVERIFY(!avatar_parent_loop::wouldLoop(id(1), ME, parentsIn({ { id(1), id(2) } })));
    QVERIFY(!avatar_parent_loop::wouldLoop(id(1), ME, nullptr));
}

void AvatarParentLoopTests::noParentIsKept() {
    QVERIFY(!avatar_parent_loop::wouldLoop(QUuid(), ME, parentsIn({})));
    QVERIFY(!avatar_parent_loop::wouldLoop(QUuid(), QUuid(), parentsIn({})));
}

void AvatarParentLoopTests::anEntityToItselfReaches() {
    QVERIFY(avatar_parent_loop::reachesAny(id(1), { id(1) }, parentsIn({})));
}

void AvatarParentLoopTests::anEntityToItsChildOrAChainBackReaches() {
    // its child: the child's parent is the entity
    QVERIFY(avatar_parent_loop::reachesAny(id(2), { id(1) }, parentsIn({ { id(2), id(1) } })));
    // two steps back, and the longest chain back the cap allows
    QVERIFY(avatar_parent_loop::reachesAny(id(2), { id(1) }, parentsIn(chain(2, 2, id(1)))));
    QVERIFY(avatar_parent_loop::reachesAny(id(2), { id(1) },
                                           parentsIn(chain(2, avatar_parent_loop::MAX_PARENT_STEPS - 1, id(1)))));
}

void AvatarParentLoopTests::anEntityThroughMyAvatarBackToItReaches() {
    // the box under my avatar given my avatar as its parent, by either of my avatar's ids
    QVERIFY(avatar_parent_loop::reachesAny(AVATAR_SELF_ID, { id(1) }, parentsIn({ { AVATAR_SELF_ID, id(1) } })));
    QVERIFY(avatar_parent_loop::reachesAny(ME, { id(1) }, parentsIn({ { ME, id(1) } })));
    // my avatar on a seat whose parent is the box
    QVERIFY(avatar_parent_loop::reachesAny(ME, { id(1) }, parentsIn({ { ME, id(2) }, { id(2), id(1) } })));
}

void AvatarParentLoopTests::anEntityChainPastTheCapReaches() {
    const int cap = avatar_parent_loop::MAX_PARENT_STEPS;
    QVERIFY(!avatar_parent_loop::reachesAny(id(2), { id(1) }, parentsIn(chain(2, cap, QUuid()))));
    QVERIFY(avatar_parent_loop::reachesAny(id(2), { id(1) }, parentsIn(chain(2, cap + 1, QUuid()))));
    // a new entity (no ids of its own yet): only the cap refuses
    QVERIFY(!avatar_parent_loop::reachesAny(id(2), {}, parentsIn(chain(2, cap, QUuid()))));
    QVERIFY(avatar_parent_loop::reachesAny(id(2), {}, parentsIn(chain(2, cap + 1, QUuid()))));
    // a loop already there that doesn't hold the entity: the walk stops at the cap
    QVERIFY(avatar_parent_loop::reachesAny(id(2), { id(1) }, parentsIn({ { id(2), id(3) }, { id(3), id(2) } })));
}

void AvatarParentLoopTests::anEntityChainEndingInNoParentOrNotFoundIsKept() {
    // a worn item on my avatar, my avatar on nothing; a seat on a kart; no parent; a parent not found here
    QVERIFY(!avatar_parent_loop::reachesAny(AVATAR_SELF_ID, { id(1) }, parentsIn({ { AVATAR_SELF_ID, QUuid() } })));
    QVERIFY(!avatar_parent_loop::reachesAny(id(2), { id(1) }, parentsIn(chain(2, 2, QUuid()))));
    QVERIFY(!avatar_parent_loop::reachesAny(QUuid(), { id(1) }, parentsIn({})));
    QVERIFY(!avatar_parent_loop::reachesAny(id(2), { id(1) }, parentsIn({})));
    QVERIFY(!avatar_parent_loop::reachesAny(id(2), { id(1) }, nullptr));
}

void AvatarParentLoopTests::myAvatarIsNoStopForAnEntity() {
    // where wouldLoop stops at my avatar, the entity's walk goes on through my avatar's own parent, and keeps it when
    // that chain ends in no parent
    QVERIFY(avatar_parent_loop::wouldLoop(AVATAR_SELF_ID, ME, parentsIn({})));
    QVERIFY(!avatar_parent_loop::reachesAny(AVATAR_SELF_ID, { id(1) }, parentsIn({ { AVATAR_SELF_ID, id(2) } })));
}

void AvatarParentLoopTests::aLoopedAvatarIsClearedWithoutItsOwnSetter() {
    StandInPointer avatar = standIn(NestableType::Avatar, 101, true);
    setParentByBase(avatar, avatar);
    QCOMPARE(avatar->getParentID(), avatar->getID());
    walk(avatar);
    QVERIFY(avatar->getParentID().isNull());
    QCOMPARE(avatar->getParentJointIndex(), INVALID_JOINT_INDEX);
    QCOMPARE(avatar->setParentIDCalls, 0);
    walk(avatar);  // no loop left to trip
    QCOMPARE(avatar->setParentIDCalls, 0);
}

void AvatarParentLoopTests::aLoopedEntityIsClearedThroughItsOwnSetter() {
    StandInPointer entity = standIn(NestableType::Entity, 201, false);
    setParentByBase(entity, entity);
    walk(entity);
    QVERIFY(entity->getParentID().isNull());
    QCOMPARE(entity->setParentIDCalls, 1);  // an entity's own setter does its bookkeeping and doesn't walk
}

void AvatarParentLoopTests::aBreakReachedAgainReturnsAtOnce() {
    // an entity whose own setter walks first: the breaker calls it, it walks the loop still in place and trips the
    // breaker again, which returns at once instead of calling it again
    StandInPointer entity = standIn(NestableType::Entity, 301, true);
    setParentByBase(entity, entity);
    walk(entity);
    QVERIFY(entity->getParentID().isNull());
    QCOMPARE(entity->setParentIDCalls, 1);
    QCOMPARE(entity->deepestSetter, 1);
}

void AvatarParentLoopTests::aSecondLoopIsStillBroken() {
    StandInPointer first = standIn(NestableType::Entity, 401, true);
    setParentByBase(first, first);
    walk(first);
    QVERIFY(first->getParentID().isNull());

    // a later, separate loop: the first break's way out cleared its flag
    StandInPointer avatar = standIn(NestableType::Avatar, 402, true);
    setParentByBase(avatar, avatar);
    walk(avatar);
    QVERIFY(avatar->getParentID().isNull());
    QCOMPARE(avatar->setParentIDCalls, 0);

    // and the first one again
    setParentByBase(first, first);
    walk(first);
    QVERIFY(first->getParentID().isNull());
    QCOMPARE(first->setParentIDCalls, 2);
}

void AvatarParentLoopTests::anAvatarLoopedThroughAnEntityIsClearedByItsBasePath() {
    // avatar -> entity -> avatar. A walk from the entity meets the avatar at every odd depth, so the depth counter trips
    // on the avatar (depth 31): its base path clears it, and the entity is left as it was. "Parenting loop detected" is
    // printed (checked in the run's output: the line is limited, so a later row's trip may only count).
    StandInPointer avatar = standIn(NestableType::Avatar, 501, true);
    StandInPointer entity = standIn(NestableType::Entity, 502, false);
    setParentByBase(avatar, entity);
    setParentByBase(entity, avatar);
    walk(entity);
    QVERIFY(avatar->getParentID().isNull());
    QCOMPARE(avatar->setParentIDCalls, 0);
    QCOMPARE(entity->getParentID(), avatar->getID());
    QCOMPARE(entity->setParentIDCalls, 0);
}
