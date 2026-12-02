//
//  AvatarParentLoopTests.h
//  tests/avatars/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_AvatarParentLoopTests_h
#define hifi_AvatarParentLoopTests_h

#include <QtTest/QtTest>

class AvatarParentLoopTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();

    // the walk made when my avatar's parent is set
    void myAvatarItselfIsALoop();
    void anEntityOnMyAvatarIsALoop();
    void aChainBackToMyAvatarIsALoop();
    void aChainPastTheCapIsALoop();
    void aLoopNotThroughMyAvatarIsALoop();
    void aWorldChainEndingInNoParentIsKept();
    void aParentNotFoundHereIsKept();
    void noParentIsKept();

    // the walk made when an entity's parent is set (reachesAny)
    void anEntityToItselfReaches();
    void anEntityToItsChildOrAChainBackReaches();
    void anEntityThroughMyAvatarBackToItReaches();
    void anEntityChainPastTheCapReaches();
    void anEntityChainEndingInNoParentOrNotFoundIsKept();
    void myAvatarIsNoStopForAnEntity();

    // the loop breaker
    void aLoopedAvatarIsClearedWithoutItsOwnSetter();
    void aLoopedEntityIsClearedThroughItsOwnSetter();
    void aBreakReachedAgainReturnsAtOnce();
    void aSecondLoopIsStillBroken();
    void anAvatarLoopedThroughAnEntityIsClearedByItsBasePath();
};

#endif  // hifi_AvatarParentLoopTests_h
