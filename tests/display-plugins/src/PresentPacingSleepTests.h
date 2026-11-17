//
//  PresentPacingSleepTests.h
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PresentPacingSleepTests_h
#define hifi_PresentPacingSleepTests_h

#include <QtTest/QtTest>

// The present pacer (RefreshRateController::sleepThreadIfNeeded) sleeps to a slot it computes from the display's
// refresh signal (DisplayLink). These tests feed the signal by hand, with no display, window or graphics device, and
// check that one call never sleeps longer than a few periods, and that a healthy sleep is not cut short.
class PresentPacingSleepTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    // a healthy sleep keeps its length: the free schedule at 30 Hz, and a present every second refresh of 144 Hz
    void healthyFreeScheduleSleepIsNotCut();
    void healthyInPhaseSpacingIsKept();
    // the values a start-up or a missing display hands out: no period, no display rate, the unset target
    void unsetValuesDoNotSleep();
    // the pacer carried from one thread to another across a change of the display's rate, and across a quiet signal
    void carriedStateAcrossRateChange();
    // one refresh callback with an output time far ahead (a display switching its mode): the sleep stays bounded
    // and the presents are back at one a refresh once good callbacks return
    void farOutputTimeDoesNotSleepForever();
    // one callback with an output time far in the past: the reader does not walk from it to now
    void farPastOutputTimeIsNotWalked();
    // a callback whose period is nonsense
    void badPeriodDoesNotSleepForever();
    // a signal that sends only bad callbacks reads quiet: the presents go on at the target rate
    void onlyBadCallbacksReadAsQuietSignal();
    // the pacer's own bound, with far values written into the link round its callback's check: the call returns,
    // counts as one slot for the paced clock, and the next presents are at one a refresh
    void farSlotPastTheLinkCheckIsBounded();
    // far values that stay in force across many presents: every present declines its slot, and they stay paced at
    // the target rate (never flat out)
    void farValuesInForceStayPaced();
};

#endif // hifi_PresentPacingSleepTests_h
