//
//  LockedTrainTests.h
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <QtTest/QtTest>

// A lock stops edits by people and scripts; the world's own physics server still runs a locked train
// (EntityTree::updateEntity's lock rule, keepWhatServerRuns, ridesServerCar): what a locked Track, a locked car and
// a locked part of a car take from the physics server's node, that they take nothing else from it, and nothing at
// all from anyone else.
class LockedTrainTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void aLockedTrackTakesItsTrainsStateFromThePhysicsServer();
    void aLockedTrackTakesNothingElseFromThePhysicsServer();
    void aLockedTrackTakesNothingFromAnyoneElse();
    void anUnlockWithTrainStateIsOnlyTheUnlock();
    void aPhysicsServerWithoutTheLockRightIsRefused();
    void aLockedCarTakesItsMotionFromThePhysicsServer();
    void aLockedCarTakesNothingElseFromThePhysicsServer();
    void aLockedCarTakesNothingFromAnyoneElse();
    void aLockedVehicleTakesItsMotionFromThePhysicsServer();
    void aLockedEntityThatIsNoTrainIsRefusedWhole();
    void aLockedPartOfACarTakesItsQueryCube();
    void aLockedPartOfACarTakesNothingButItsQueryCube();
    void aLockedPartOfACarTakesNoCubeFromAnyoneElse();
    void aCubeThatDoesNotHoldThePartIsRefusedAndCounted();
    void aPartFollowsItsCarsNewPlace();
    void aChainWithoutACarIsRefused();
    void aChainWithAParentNotFoundIsRefused();
    void aChainThroughAnAvatarIsRefused();
    void aLoopOfParentsEndsTheWalk();
    void thirtyParentsPassAndOneMoreIsRefused();
    void theCarTestIsTheOneFunction();
    void anUnlockedTrainIsAsBefore();
    void aClientsTreeKeepsTheLockWhole();
    void refusalsAreCountedInALineAtMostOnceASecond();
};
