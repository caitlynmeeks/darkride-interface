//
//  WebPanelFailedStartTests.h
//  tests/web-panel-failed-start/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WebPanelFailedStartTests_h
#define hifi_WebPanelFailedStartTests_h

#include <QtCore/QObject>

class WebPanelFailedStartTests : public QObject {
    Q_OBJECT
private slots:
    void testNothingFailed();
    void testFailedAndMovedAsksNoBuild();
    void testNewSizeBuildsOnce();
    void testNewAddressBuildsOnce();
    void testSecondNewSizeWaits();
    void testBackToFailedSizeBuildsNothing();
    void testBackoffSteps();
    void testTimerArmedOnlyWhileWaiting();
    void testTwentyWaitingOneBuild();
    void testLateReports();
    void testLateSuccessAndAbandonedRetry();
    void testBuildNotStarted();
    void testForget();
    void testCardFit();
    void testRetryOverdue();
    void testTwentySucceeding();
    void testClockStandsStillOrGoesBack();
};

#endif // hifi_WebPanelFailedStartTests_h
