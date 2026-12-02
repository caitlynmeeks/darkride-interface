//
//  EntityParentLoopTests.h
//  tests/entity-rights/src
//
//  Parenting loops through this computer's own avatar, with real entities: a loop that reaches the tree is broken and
//  every walk ends, and the walks an entity's parent change makes visit each descendant once. And an entity may not be
//  given a parent that would make a parenting loop: Entities.addEntity and Entities.editEntity refuse the whole call
//  before anything is applied, through avatars too, and say so once per entity.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_EntityParentLoopTests_h
#define hifi_EntityParentLoopTests_h

#include <memory>

#include <QtCore/QSharedPointer>
#include <QtTest/QtTest>

#include <EntityEditPacketSender.h>

class EntityScriptingInterface;
class EntityTree;

class EntityParentLoopTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanupTestCase();

    // the walks a parent change makes on or off an avatar
    void eachDescendantIsFlaggedOnAnAvatarAndClearedOffIt();

    // the loop breaker, on a loop closed through my avatar
    void aLoopThroughMyAvatarIsBrokenAndEnds();

    // the parent setter's own walk, on a loop already listed both ways
    void theParentSetterEndsOnALoopAlreadyListed();

    // a parent that would make a loop, refused by addEntity and editEntity: nothing applied, the null id returned
    void anEntityToItselfIsRefused();
    void anEntityToItsChildIsRefused();
    void aChainTwoStepsBackIsRefused();
    void theBoxUnderMyAvatarToMyAvatarIsRefused();
    void aChainPastTheStepsIsRefused();

    // kept
    void theBoxToMyAvatarOffItIsKept();
    void aSeatOnAKartIsKept();
    void aParentNotFoundHereOrNoParentIsKept();
    void anAddOnMyAvatarIsKept();

    // how it's said
    void oneLinePerEntityAndANoticeEachTime();
    void aWorldsScriptWithoutReachGetsTheReachRefusalFirst();
    void aWorldsScriptsLoopIsNotedAsTheWorlds();
    // last: they fill the lines' set for the rest of the run
    void anIdNotHereIsNotWalkedOrLogged();
    void theLinesStopAtTheirCap();

private:
    std::unique_ptr<EntityEditPacketSender> _packetSender;  // made after the NodeList it needs
    std::shared_ptr<EntityTree> _tree;
    QSharedPointer<EntityScriptingInterface> _entities;
};

#endif  // hifi_EntityParentLoopTests_h
