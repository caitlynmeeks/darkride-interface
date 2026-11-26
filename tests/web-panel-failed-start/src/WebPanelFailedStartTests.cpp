//
//  WebPanelFailedStartTests.cpp
//  tests/web-panel-failed-start/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WebPanelFailedStartTests.h"

#include <memory>
#include <vector>

#include <QtTest/QtTest>

#include "WebPanelFailedStart.h"

QTEST_MAIN(WebPanelFailedStartTests)

using webpanel::FailedStart;
using webpanel::RetryBackoff;
using Ask = webpanel::FailedStart::Ask;

static const QString A { "https://example.com/a" };
static const QString B { "https://example.com/b" };

// a panel that never failed: today's answers, the back-off untouched
void WebPanelFailedStartTests::testNothingFailed() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    QVERIFY(!panel.failed());
    QVERIFY(!panel.showsCard());
    QVERIFY(!panel.silences(640, 480, A));
    QCOMPARE(panel.retryAsk(640, 480, A, 0), Ask::Today);
    QCOMPARE(panel.retryAsk(800, 600, B, 5), Ask::Today);
    QCOMPARE(backoff.waiting(), 0);
    QCOMPARE(backoff.waitMs(), RetryBackoff::FIRST_WAIT_MS);
    QVERIFY(backoff.allows(0));
    QCOMPARE(backoff.timerDelayMs(0), RetryBackoff::NOT_ARMED);
    // today's askers, with a state that has not failed in front of them
    QVERIFY(webpanel::webSpecificUpdateAsked(&panel, 640, 480, A, false, false, false));   // no surface yet
    QVERIFY(webpanel::webSpecificUpdateAsked(&panel, 640, 480, A, true, true, false));     // the size differs
    QVERIFY(webpanel::webSpecificUpdateAsked(&panel, 640, 480, A, true, false, true));     // it moved
    QVERIFY(!webpanel::webSpecificUpdateAsked(&panel, 640, 480, A, true, false, false));
}

// failed + moved + the same size and address: the two Web-specific askers are silent and no build is asked.
// THE CONTROL: the same question without the state's test in front (nullptr) answers "yes", today's answer; so this
// row is red if the state's test is left out or comes after the askers.
void WebPanelFailedStartTests::testFailedAndMovedAsksNoBuild() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    panel.startFailed(640, 480, A);
    QVERIFY(panel.failed());
    QVERIFY(panel.showsCard());

    const bool hasSurface = false;   // a failed panel's surface was let go
    const bool moved = true;
    QVERIFY(!webpanel::webSpecificUpdateAsked(&panel, 640, 480, A, hasSurface, false, moved));
    QVERIFY(webpanel::webSpecificUpdateAsked(nullptr, 640, 480, A, hasSurface, false, moved));    // the control
    QVERIFY(webpanel::webSpecificUpdateAsked(nullptr, 640, 480, A, hasSurface, false, false));    // the control, still

    // the update the base check asked for (the move): the property copy, then this; many times, never a build
    for (uint64_t now = 0; now < 100000; now += 7) {
        QCOMPARE(panel.retryAsk(640, 480, A, now), Ask::Nothing);
    }
    QVERIFY(panel.failed());
    QCOMPARE(backoff.waiting(), 0);
    QCOMPARE(backoff.timerDelayMs(100000), RetryBackoff::NOT_ARMED);
    QCOMPARE(backoff.waitMs(), RetryBackoff::FIRST_WAIT_MS);   // the back-off was never touched

    // another size or another address is not silenced
    QVERIFY(webpanel::webSpecificUpdateAsked(&panel, 641, 480, A, hasSurface, false, false));
    QVERIFY(webpanel::webSpecificUpdateAsked(&panel, 640, 481, A, hasSurface, false, false));
    QVERIFY(webpanel::webSpecificUpdateAsked(&panel, 640, 480, B, hasSurface, false, false));
}

// a new size: one build, then today's lines while the retry is under way (the card stays up)
void WebPanelFailedStartTests::testNewSizeBuildsOnce() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    panel.startFailed(640, 480, A);
    QCOMPARE(panel.retryAsk(800, 600, A, 10), Ask::Build);
    QVERIFY(panel.retrying());
    QVERIFY(panel.showsCard());
    QVERIFY(!panel.silences(640, 480, A));
    QCOMPARE(panel.retryAsk(800, 600, A, 11), Ask::Today);
    QCOMPARE(panel.retryAsk(900, 700, A, 5000), Ask::Today);   // a surface exists: a resize, not a build
    QCOMPARE(backoff.waiting(), 0);

    panel.started();
    QVERIFY(!panel.showsCard());
    QCOMPARE(panel.retryAsk(640, 480, A, 6000), Ask::Today);
}

// a new address at the failed size is a retry too
void WebPanelFailedStartTests::testNewAddressBuildsOnce() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    panel.startFailed(640, 480, A);
    QCOMPARE(panel.retryAsk(640, 480, B, 0), Ask::Build);
    QCOMPARE(panel.retryAsk(640, 480, B, 1), Ask::Today);
}

// a second new size inside the back-off's wait: wanted and waiting, no second build; one build for the newest size
// when the wait is over, never one per step of a drag
void WebPanelFailedStartTests::testSecondNewSizeWaits() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    panel.startFailed(640, 480, A);
    QCOMPARE(panel.retryAsk(800, 600, A, 0), Ask::Build);
    panel.startFailed(800, 600, A);                       // the retry failed too
    QCOMPARE(panel.retryAsk(800, 600, A, 50), Ask::Nothing);

    int builds = 0;
    for (int step = 1; step <= 9; step++) {               // a drag, ten sizes a second
        const Ask ask = panel.retryAsk(800 + step, 600, A, 50 + step * 100);
        QCOMPARE(ask, Ask::Wait);
        builds += (ask == Ask::Build) ? 1 : 0;
    }
    QCOMPARE(builds, 0);
    QVERIFY(panel.waiting());
    QCOMPARE(backoff.waiting(), 1);
    QCOMPARE(backoff.timerDelayMs(950), (int64_t)50);

    QCOMPARE(panel.retryAsk(809, 600, A, 1000), Ask::Build);   // the newest size, once
    QVERIFY(!panel.waiting());
    QCOMPARE(backoff.waiting(), 0);
    QCOMPARE(backoff.timerDelayMs(1000), RetryBackoff::NOT_ARMED);
}

// back to the failed size before the wait is over: nothing is built and nothing waits
void WebPanelFailedStartTests::testBackToFailedSizeBuildsNothing() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    panel.startFailed(640, 480, A);
    QCOMPARE(panel.retryAsk(800, 600, A, 0), Ask::Build);
    panel.startFailed(800, 600, A);
    QCOMPARE(panel.retryAsk(900, 600, A, 300), Ask::Wait);
    QCOMPARE(backoff.waiting(), 1);
    QCOMPARE(panel.retryAsk(800, 600, A, 600), Ask::Nothing);
    QVERIFY(!panel.waiting());
    QCOMPARE(backoff.waiting(), 0);
    QCOMPARE(backoff.timerDelayMs(600), RetryBackoff::NOT_ARMED);
    QCOMPARE(panel.retryAsk(800, 600, A, 5000), Ask::Nothing);   // the wait is over: still nothing at the failed size
    QVERIFY(panel.failed());
}

// the waits after retries that fail: 1, 2, 4, 8, 16, 32, 32 s (builds at 0, 1, 3, 7, 15, 31, 63, 95 s); a retry that
// works puts the wait back to 1 s
void WebPanelFailedStartTests::testBackoffSteps() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    panel.startFailed(100, 100, A);                       // the first show: not a retry, the back-off is not touched
    QCOMPARE(backoff.waitMs(), (uint64_t)1000);

    const std::vector<uint64_t> waits { 1000, 2000, 4000, 8000, 16000, 32000, 32000 };
    uint64_t now = 0;
    int size = 101;
    for (uint64_t wait : waits) {
        QCOMPARE(panel.retryAsk(size, 100, A, now), Ask::Build);
        panel.startFailed(size, 100, A);
        size++;
        QCOMPARE(panel.retryAsk(size, 100, A, now + wait - 1), Ask::Wait);   // one millisecond early
        QCOMPARE(backoff.timerDelayMs(now + wait - 1), (int64_t)1);
        now += wait;
        QVERIFY(backoff.allows(now));
    }
    QCOMPARE(now, (uint64_t)95000);
    QCOMPARE(backoff.waitMs(), (uint64_t)32000);

    // a retry that works
    QCOMPARE(panel.retryAsk(size, 100, A, now), Ask::Build);
    panel.started();
    QCOMPARE(backoff.waitMs(), (uint64_t)1000);
    QCOMPARE(backoff.waiting(), 0);

    // and the wait running now is 1 s too, for the other panels still failed
    FailedStart other(backoff);
    other.startFailed(100, 100, B);
    QCOMPARE(other.retryAsk(200, 100, B, now + 999), Ask::Wait);
    QCOMPARE(other.retryAsk(200, 100, B, now + 1000), Ask::Build);
    other.startFailed(200, 100, B);
    QCOMPARE(backoff.waitMs(), (uint64_t)2000);
}

// the single-shot timer is armed only while some panel waits with a retry wanted
void WebPanelFailedStartTests::testTimerArmedOnlyWhileWaiting() {
    RetryBackoff backoff;
    QCOMPARE(backoff.timerDelayMs(0), RetryBackoff::NOT_ARMED);
    {
        FailedStart first(backoff);
        FailedStart second(backoff);
        first.startFailed(640, 480, A);
        second.startFailed(640, 480, B);
        QCOMPARE(backoff.timerDelayMs(0), RetryBackoff::NOT_ARMED);          // failed, nothing wanted
        QCOMPARE(first.retryAsk(800, 600, A, 0), Ask::Build);
        QCOMPARE(backoff.timerDelayMs(1), RetryBackoff::NOT_ARMED);          // a retry under way, nothing waits
        first.startFailed(800, 600, A);
        QCOMPARE(second.retryAsk(800, 600, B, 100), Ask::Wait);
        QCOMPARE(backoff.timerDelayMs(100), (int64_t)900);
        QCOMPARE(second.retryAsk(801, 600, B, 200), Ask::Wait);              // counted once, not once a step
        QCOMPARE(backoff.waiting(), 1);
        QCOMPARE(backoff.timerDelayMs(2000), (int64_t)0);                    // overdue: fire at once
    }
    // a waiting panel that goes away (its entity deleted) leaves no timer behind
    QCOMPARE(backoff.waiting(), 0);
    QCOMPARE(backoff.timerDelayMs(2000), RetryBackoff::NOT_ARMED);
}

// performance's bound: twenty waiting panels asked at one timer fire = one build let through
void WebPanelFailedStartTests::testTwentyWaitingOneBuild() {
    RetryBackoff backoff;
    FailedStart opener(backoff);
    opener.startFailed(10, 10, A);
    QCOMPARE(opener.retryAsk(11, 10, A, 0), Ask::Build);
    opener.startFailed(11, 10, A);                                           // the wait is 1 s, the next 2 s

    std::vector<std::unique_ptr<FailedStart>> panels;
    for (int i = 0; i < 20; i++) {
        panels.push_back(std::make_unique<FailedStart>(backoff));
        panels.back()->startFailed(640, 480, B);
        QCOMPARE(panels.back()->retryAsk(800, 600, B, 100), Ask::Wait);
    }
    QCOMPARE(backoff.waiting(), 20);
    QCOMPARE(backoff.timerDelayMs(100), (int64_t)900);

    int builds = 0;
    for (auto& panel : panels) {                                             // the timer fires at 1 s
        builds += (panel->retryAsk(800, 600, B, 1000) == Ask::Build) ? 1 : 0;
    }
    QCOMPARE(builds, 1);
    QCOMPARE(backoff.waiting(), 19);
    QCOMPARE(backoff.timerDelayMs(1000), (int64_t)10000);                    // armed to the unresolved retry's limit
    panels[0]->startFailed(800, 600, B);                                     // its report: read the delay again
    QCOMPARE(backoff.timerDelayMs(1000), (int64_t)2000);                     // armed again (the 2 s wait): some still wait

    // one minute of fires with every retry failing: 7 builds or fewer from 0 to 60 s (0, 1, 3, 7, 15, 31)
    int total = 2;                                                           // the opener's at 0, the one at 1 s
    for (uint64_t now = 1001; now <= 60000; now++) {
        for (auto& panel : panels) {
            if (panel->retryAsk(801, 600, B, now) == Ask::Build) {
                total++;
                panel->startFailed(801, 600, B);
                break;
            }
        }
    }
    QCOMPARE(total, 6);
    QVERIFY(total <= 7);
}

// Twenty panels that always want a retry, every retry failing, the failure reported `lagMs` after its build
// (NEVER = no report at all): the times of the retry builds in the first 60 s.
static const uint64_t NEVER = UINT64_MAX;
static std::vector<uint64_t> buildsInAMinute(uint64_t lagMs) {
    RetryBackoff backoff;
    std::vector<std::unique_ptr<FailedStart>> panels;
    std::vector<int> failedWidth(20, 640);
    for (int i = 0; i < 20; i++) {
        panels.push_back(std::make_unique<FailedStart>(backoff));
        panels.back()->startFailed(640, 480, A);
    }
    std::vector<uint64_t> builds;
    int reporting = -1;
    uint64_t reportAt = 0;
    for (uint64_t now = 0; now < 60000; now++) {
        if (reporting >= 0 && lagMs != NEVER && now >= reportAt) {
            failedWidth[reporting]++;
            panels[reporting]->startFailed(failedWidth[reporting], 480, A);
            reporting = -1;
        }
        for (int i = 0; i < 20; i++) {
            if (panels[i]->retryAsk(failedWidth[i] + 1, 480, A, now) == Ask::Build) {
                builds.push_back(now);
                reporting = i;
                reportAt = now + lagMs;
            }
        }
    }
    return builds;
}

// One retry at a time: while a retry has no report no other panel builds, so a late report cannot let the next
// build in before the wait has doubled. performance's bound holds at any lag: 7 builds or fewer in 60 s.
void WebPanelFailedStartTests::testLateReports() {
    using Times = std::vector<uint64_t>;
    QCOMPARE(buildsInAMinute(0), (Times { 0, 1000, 3000, 7000, 15000, 31000 }));
    QCOMPARE(buildsInAMinute(500), (Times { 0, 1000, 3000, 7000, 15000, 31000 }));
    QCOMPARE(buildsInAMinute(1500), (Times { 0, 1500, 3500, 7500, 15500, 31500 }));
    QCOMPARE(buildsInAMinute(5000), (Times { 0, 5000, 10000, 15000, 23000, 39000 }));
    // never a report: each retry is taken as failed 10 s after its start
    QCOMPARE(buildsInAMinute(NEVER), (Times { 0, 10000, 20000, 30000, 40000, 56000 }));
    for (uint64_t lag : { (uint64_t)0, (uint64_t)500, (uint64_t)1500, (uint64_t)5000, (uint64_t)9999, (uint64_t)10000,
                          (uint64_t)20000, NEVER }) {
        QVERIFY(buildsInAMinute(lag).size() <= 7);
    }

    // while one retry is unresolved a second panel waits, even after the wait is over
    RetryBackoff backoff;
    FailedStart first(backoff);
    FailedStart second(backoff);
    first.startFailed(640, 480, A);
    second.startFailed(640, 480, B);
    QCOMPARE(first.retryAsk(800, 600, A, 0), Ask::Build);
    QVERIFY(backoff.unresolved());
    QCOMPARE(second.retryAsk(800, 600, B, 5000), Ask::Wait);
    QCOMPARE(backoff.timerDelayMs(5000), (int64_t)5000);                     // to the limit
    QCOMPARE(second.retryAsk(800, 600, B, 9999), Ask::Wait);
    QCOMPARE(second.retryAsk(800, 600, B, 10000), Ask::Build);              // the limit: taken as failed, the wait 2 s
    QCOMPARE(backoff.waitMs(), (uint64_t)2000);
    // the first one's own report, late: nothing doubles again
    first.startFailed(800, 600, A);
    QCOMPARE(backoff.waitMs(), (uint64_t)2000);
    QVERIFY(backoff.unresolved());                                           // the second one's still is
    second.startFailed(800, 600, B);
    QCOMPARE(backoff.waitMs(), (uint64_t)4000);
    QVERIFY(!backoff.unresolved());
}

// a first picture that comes after its retry was taken as failed still puts the wait back to 1 s; and a retrying
// panel that goes away holds nobody
void WebPanelFailedStartTests::testLateSuccessAndAbandonedRetry() {
    RetryBackoff backoff;
    FailedStart slow(backoff);
    FailedStart other(backoff);
    slow.startFailed(640, 480, A);
    other.startFailed(640, 480, B);
    QCOMPARE(slow.retryAsk(800, 600, A, 0), Ask::Build);
    QCOMPARE(other.retryAsk(800, 600, B, 10000), Ask::Build);               // slow's retry taken as failed at its limit
    QCOMPARE(backoff.waitMs(), (uint64_t)2000);
    slow.started();                                                          // 11 s late, but it works
    QVERIFY(!slow.showsCard());
    QCOMPARE(backoff.waitMs(), (uint64_t)1000);
    QVERIFY(backoff.unresolved());                                           // other's retry is still out
    other.started();
    QVERIFY(!backoff.unresolved());

    RetryBackoff second;
    FailedStart stays(second);
    stays.startFailed(640, 480, B);
    {
        FailedStart leaves(second);
        leaves.startFailed(640, 480, A);
        QCOMPARE(leaves.retryAsk(800, 600, A, 0), Ask::Build);
        QCOMPARE(stays.retryAsk(800, 600, B, 500), Ask::Wait);
    }
    QVERIFY(!second.unresolved());
    QCOMPARE(second.waitMs(), (uint64_t)1000);                               // nothing doubled
    QCOMPARE(stays.retryAsk(800, 600, B, 999), Ask::Wait);                   // the wait itself still stands
    QCOMPARE(stays.retryAsk(800, 600, B, 1000), Ask::Build);
}

// Build answered, no surface made (Web entities off, or too many web views): failed as before, nothing doubled, and
// asked again only after the wait that began with the ask
void WebPanelFailedStartTests::testBuildNotStarted() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    panel.buildNotStarted();                                                 // nothing failed: nothing happens
    QVERIFY(!panel.showsCard());
    panel.startFailed(640, 480, A);
    QCOMPARE(panel.retryAsk(800, 600, A, 0), Ask::Build);
    panel.buildNotStarted();
    QVERIFY(panel.failed());
    QVERIFY(panel.showsCard());
    QVERIFY(!backoff.unresolved());
    QCOMPARE(backoff.waitMs(), (uint64_t)1000);
    QVERIFY(panel.silences(640, 480, A));                                    // still failed at the size it failed at
    QCOMPARE(panel.retryAsk(800, 600, A, 999), Ask::Wait);
    QCOMPARE(panel.retryAsk(800, 600, A, 1000), Ask::Build);
    panel.buildNotStarted();
    QCOMPARE(backoff.waitMs(), (uint64_t)1000);                              // a hundred refusals double nothing
}

// the entity stops showing a web page: no card, no retry, no timer; a retry under way holds nobody
void WebPanelFailedStartTests::testForget() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    FailedStart other(backoff);
    panel.startFailed(640, 480, A);
    other.startFailed(640, 480, B);
    QCOMPARE(panel.retryAsk(800, 600, A, 0), Ask::Build);
    QCOMPARE(other.retryAsk(800, 600, B, 100), Ask::Wait);
    panel.forget();
    QVERIFY(!panel.showsCard());
    QVERIFY(!panel.failed());
    QVERIFY(!backoff.unresolved());
    QCOMPARE(panel.retryAsk(800, 600, A, 200), Ask::Today);
    QCOMPARE(backoff.waiting(), 1);                                          // other still waits
    other.forget();
    QCOMPARE(backoff.waiting(), 0);
    QCOMPARE(backoff.timerDelayMs(300), RetryBackoff::NOT_ARMED);
    QCOMPARE(backoff.waitMs(), (uint64_t)1000);
}

// which picture, where the quad is and what it samples (mary's rules, 11-24)
void WebPanelFailedStartTests::testCardFit() {
    using webpanel::CardFit;
    using webpanel::fitCard;
    using Picture = webpanel::CardFit::Picture;

    // the picture's own shape: the quad covers the panel and samples the whole picture
    CardFit fit = fitCard(1024, 512, false);
    QCOMPARE(fit.picture, Picture::Full);
    QCOMPARE(fit.quadHalfWidth, 0.5f);
    QCOMPARE(fit.quadHalfHeight, 0.5f);
    QCOMPARE(fit.texMinU, 0.0f);
    QCOMPARE(fit.texMaxU, 1.0f);
    QCOMPARE(fit.texMinV, 0.0f);
    QCOMPARE(fit.texMaxV, 1.0f);

    // a tall panel: the picture as wide as the panel, fill above and below (v runs past 0..1 by the same amount)
    fit = fitCard(320, 480, false);
    QCOMPARE(fit.picture, Picture::Full);
    QCOMPARE(fit.texMinU, 0.0f);
    QCOMPARE(fit.texMaxU, 1.0f);
    QCOMPARE(fit.texMinV, -1.0f);                                            // 480 / 160 = 3 picture heights
    QCOMPARE(fit.texMaxV, 2.0f);

    // a wide panel: the picture as tall as the panel, fill left and right
    fit = fitCard(1920, 480, false);
    QCOMPARE(fit.texMinV, 0.0f);
    QCOMPARE(fit.texMaxV, 1.0f);
    QCOMPARE(fit.texMinU, -0.5f);                                            // 1920 / 960 = 2 picture widths
    QCOMPARE(fit.texMaxU, 1.5f);

    // the limits: 320 x 150 for the line, 160 x 80 for the title, fill under that
    QCOMPARE(fitCard(320, 150, false).picture, Picture::Full);
    QCOMPARE(fitCard(319, 150, false).picture, Picture::Title);
    QCOMPARE(fitCard(320, 149, false).picture, Picture::Title);
    QCOMPARE(fitCard(160, 80, false).picture, Picture::Title);
    QCOMPARE(fitCard(159, 80, false).picture, Picture::Fill);
    QCOMPARE(fitCard(160, 79, false).picture, Picture::Fill);
    fit = fitCard(100, 60, false);
    QCOMPARE(fit.quadHalfWidth, 0.5f);                                       // the fill covers the panel
    QCOMPARE(fit.texMaxU, fit.texMinU);                                      // one texel: the fill colour
    QCOMPARE(fit.texMaxV, fit.texMinV);

    // a see-through page: the picture alone, at most 512 x 256 of the panel's pixels, never stretched
    fit = fitCard(1920, 1080, true);
    QCOMPARE(fit.picture, Picture::Full);
    QCOMPARE(fit.quadHalfWidth, 0.5f * 512.0f / 1920.0f);
    QCOMPARE(fit.quadHalfHeight, 0.5f * 256.0f / 1080.0f);
    QCOMPARE(fit.texMinU, 0.0f);
    QCOMPARE(fit.texMaxU, 1.0f);
    QCOMPARE(fit.texMinV, 0.0f);
    QCOMPARE(fit.texMaxV, 1.0f);
    fit = fitCard(400, 150, true);                                           // smaller than the limit: fitted to the panel
    QCOMPARE(fit.quadHalfWidth, 0.5f * 300.0f / 400.0f);
    QCOMPARE(fit.quadHalfHeight, 0.5f);
    QCOMPARE(fitCard(200, 100, true).picture, Picture::Title);
    QCOMPARE(fitCard(159, 100, true).picture, Picture::None);                // nothing drawn: the page stays see-through

    // no size: nothing
    QCOMPARE(fitCard(0, 0, false).picture, Picture::None);
    QCOMPARE(fitCard(-5, 100, false).picture, Picture::None);
}

// a retry that never reports: at the back-off's limit the PANEL is failed too (at what the retry was built for),
// told once, and is retried at another size like any failed panel
void WebPanelFailedStartTests::testRetryOverdue() {
    RetryBackoff backoff;
    FailedStart panel(backoff);
    QVERIFY(!panel.retryOverdue(0));                                         // nothing failed
    panel.startFailed(640, 480, A);
    QVERIFY(!panel.retryOverdue(0));                                         // failed, no retry under way
    QCOMPARE(panel.retryAsk(800, 600, A, 1000), Ask::Build);
    QVERIFY(!panel.retryOverdue(1001));
    QVERIFY(!panel.retryOverdue(10999));                                     // 1 ms before the limit
    QVERIFY(panel.retrying());
    QVERIFY(panel.retryOverdue(11000));                                      // the limit: 10 s after the build's start
    QVERIFY(panel.failed());
    QVERIFY(panel.showsCard());
    QVERIFY(!panel.retryOverdue(11001));                                     // told once
    QVERIFY(!backoff.unresolved());
    QCOMPARE(backoff.waitMs(), (uint64_t)2000);                              // doubled once, by the back-off's own settle
    QVERIFY(panel.silences(800, 600, A));                                    // failed at what the retry was built for
    QVERIFY(!panel.silences(640, 480, A));
    QCOMPARE(panel.retryAsk(800, 600, A, 12000), Ask::Nothing);
    QCOMPARE(panel.retryAsk(640, 480, A, 12000), Ask::Build);                // another size: retried by the clock

    // a report in time: never overdue
    RetryBackoff second;
    FailedStart reports(second);
    reports.startFailed(640, 480, A);
    QCOMPARE(reports.retryAsk(800, 600, A, 0), Ask::Build);
    reports.startFailed(800, 600, A);
    QVERIFY(!reports.retryOverdue(20000));
    QCOMPARE(second.waitMs(), (uint64_t)2000);
}

// twenty failed panels whose retries all WORK, each reporting at once: one build a second, never faster
void WebPanelFailedStartTests::testTwentySucceeding() {
    RetryBackoff backoff;
    std::vector<std::unique_ptr<FailedStart>> panels;
    for (int i = 0; i < 20; ++i) {
        panels.push_back(std::make_unique<FailedStart>(backoff));
        panels.back()->startFailed(640, 480, A);
    }
    std::vector<uint64_t> builds;
    for (uint64_t now = 0; now <= 30000; now += 100) {
        for (auto& panel : panels) {
            if (panel->retryAsk(800, 600, A, now) == Ask::Build) {
                builds.push_back(now);
                panel->started();
            }
        }
    }
    QCOMPARE((int)builds.size(), 20);
    for (size_t i = 0; i < builds.size(); ++i) {
        QCOMPARE(builds[i], (uint64_t)(i * 1000));
    }
    QCOMPARE(backoff.waiting(), 0);
    QCOMPARE(backoff.timerDelayMs(30000), RetryBackoff::NOT_ARMED);
}

// a clock that stands still builds nothing more; one that goes back (a steady clock never does) only holds
// retries, it never lets one through early
void WebPanelFailedStartTests::testClockStandsStillOrGoesBack() {
    RetryBackoff backoff;
    FailedStart first(backoff);
    FailedStart second(backoff);
    first.startFailed(640, 480, A);
    second.startFailed(640, 480, B);
    QCOMPARE(first.retryAsk(800, 600, A, 5000), Ask::Build);
    first.startFailed(800, 600, A);
    for (int i = 0; i < 100; ++i) {
        QCOMPARE(second.retryAsk(800, 600, B, 5000), Ask::Wait);             // the clock stands still
    }
    QCOMPARE(second.retryAsk(800, 600, B, 100), Ask::Wait);                  // the clock went back
    QCOMPARE(backoff.timerDelayMs(100), (int64_t)5900);
    QCOMPARE(second.retryAsk(800, 600, B, 5999), Ask::Wait);
    QCOMPARE(second.retryAsk(800, 600, B, 6000), Ask::Build);
}
