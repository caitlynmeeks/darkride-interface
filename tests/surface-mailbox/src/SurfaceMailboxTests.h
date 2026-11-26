//
//  SurfaceMailboxTests.h
//  tests/surface-mailbox/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SurfaceMailboxTests_h
#define hifi_SurfaceMailboxTests_h

#include <QtCore/QObject>

class SurfaceMailboxTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void testBeforeTheFirstSurfaces();
    void testOneFrameRound();
    void testNewestPictureWins();
    void testOneFrameInFlight();
    void testBusyLockIsSkippedNotWaitedFor();
    void testNoPictureTakesNoLock();
    void testFreshHoldForEachPicture();
    void testGiveBackTwice();
    void testSizeChangeWithOneHeld();
    void testGiveBackReleasesNothing();
    void testQuitWithOneHeld();
    void testNeverGivenBack();
    void testTakeAfterCloseAnswersNothing();
    void testRemakeAfterClose();
    void testGiveBackBusyThenLate();
    void testReceiversNotEmpty();
    void testHoldLimit();
    void testDropUnfetched();
    void testRetireAllStopsDrawing();
    void testRemakeFloor();
    void testRemakeFloorEveryFrame();
    void testSizeAllowed();
};

#endif // hifi_SurfaceMailboxTests_h
