//
//  PresentPacingSleepTests.cpp
//  tests/display-plugins/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PresentPacingSleepTests.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// The refresh signal is a process-wide object whose "running" flag only a real display link sets. The tests feed it
// by hand instead, so they reach that flag directly; the library's own code is used as built.
// (Every standard header DisplayLink.h includes is included above, before the define: a standard library may refuse a
// keyword redefined while its headers are read. Only data members are reached this way, never a private function.)
#define private public
#include <display-plugins/DisplayLink.h>
#undef private
#include <display-plugins/RefreshRateController.h>

QTEST_GUILESS_MAIN(PresentPacingSleepTests)

using namespace std::chrono;

namespace {
    // No call of the pacer may take longer than this. A healthy call sleeps a period or two (under 70 ms at the
    // slowest rate used here); a quarter second leaves room for a busy machine.
    const milliseconds BOUND { 250 };
    // how long a call is waited for before it is given up as hung (its thread is then left asleep)
    const milliseconds GIVE_UP { 2000 };

    using Pacer = std::shared_ptr<RefreshRateController>;

    // One call of the pacer on a thread of its own. The time it took, or -1 when it did not return.
    microseconds timedCall(const Pacer& pacer) {
        auto done = std::make_shared<std::promise<microseconds>>();
        auto result = done->get_future();
        std::thread([pacer, done] {
            auto start = steady_clock::now();
            pacer->sleepThreadIfNeeded(nullptr, false, false);
            done->set_value(duration_cast<microseconds>(steady_clock::now() - start));
        }).detach();
        if (result.wait_for(GIVE_UP) != std::future_status::ready) {
            return microseconds(-1);
        }
        return result.get();
    }

    // the refresh signal as a display link at this rate would feed it: a callback now, the refresh this far ahead
    void feedRefresh(double secondsToOutput, double periodSeconds) {
        DisplayLink::instance()._running = true;
        DisplayLink::instance().onRefresh(secondsToOutput, periodSeconds);
    }

    void signalOff() {
        DisplayLink::instance()._running = false;
        DisplayLink::instance()._periodNs = 0;
        DisplayLink::instance()._nextRefreshNs = 0;
        DisplayLink::instance()._lastCallbackNs = 0;
    }

    // feeds the signal like a display at this rate until stopped
    class Feeder {
    public:
        // secondsToOutput: what every callback names as its refresh; under 0 = the healthy value, a period ahead
        explicit Feeder(double hz, double secondsToOutput = -1.0) : _thread([this, hz, secondsToOutput] {
            const auto period = duration_cast<nanoseconds>(duration<double>(1.0 / hz));
            auto next = steady_clock::now();
            while (!_stop) {
                // a callback arrives about a period before the refresh it announces
                feedRefresh(secondsToOutput < 0.0 ? 1.0 / hz : secondsToOutput, 1.0 / hz);
                next += period;
                std::this_thread::sleep_until(next);
            }
        }) {}
        ~Feeder() {
            _stop = true;
            _thread.join();
        }
    private:
        std::atomic<bool> _stop { false };
        std::thread _thread;
    };
}

void PresentPacingSleepTests::init() {
    signalOff();
}

void PresentPacingSleepTests::healthyFreeScheduleSleepIsNotCut() {
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(30);
    pacer->setDisplayRefreshRate(0);
    // the first call starts the schedule and goes at once; each later one waits for its slot, a period on
    QVERIFY(timedCall(pacer) >= milliseconds(0));
    auto start = steady_clock::now();
    const int CALLS = 6;
    for (int i = 0; i < CALLS; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0), "a 30 Hz free-schedule call did not return");
        QVERIFY2(took < BOUND, "a 30 Hz free-schedule call slept past the bound");
    }
    auto total = duration_cast<milliseconds>(steady_clock::now() - start).count();
    QVERIFY2(pacer->getBoundedSleeps() == 0, "a healthy free-schedule run counted a bounded sleep");
    // six periods of 33.3 ms: 200 ms, neither cut short nor stretched
    QVERIFY2(total >= 190 && total <= 260, qPrintable(QString("six 30 Hz slots took %1 ms, 200 expected").arg(total)));
}

void PresentPacingSleepTests::healthyInPhaseSpacingIsKept() {
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(72);
    pacer->setDisplayRefreshRate(144);
    Feeder display(144.0);
    std::this_thread::sleep_for(milliseconds(30));
    QVERIFY(timedCall(pacer) >= milliseconds(0));
    auto start = steady_clock::now();
    const int CALLS = 36;
    for (int i = 0; i < CALLS; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0), "an in-phase call did not return");
        QVERIFY2(took < BOUND, "an in-phase call slept past the bound");
    }
    auto total = duration_cast<milliseconds>(steady_clock::now() - start).count();
    QVERIFY2(pacer->getBoundedSleeps() == 0, "a healthy in-phase run counted a bounded sleep");
    // a present every second refresh of 144 Hz: 36 slots of 13.9 ms, half a second
    QVERIFY2(total >= 450 && total <= 600, qPrintable(QString("36 slots at 72 of 144 Hz took %1 ms, 500 expected").arg(total)));
}

void PresentPacingSleepTests::unsetValuesDoNotSleep() {
    // a pacer nobody has set a rate on, with no refresh signal: what the first presents of a start-up meet
    auto unset = std::make_shared<RefreshRateController>();
    for (int i = 0; i < 5; i++) {
        auto took = timedCall(unset);
        QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call on the unset pacer did not return in time");
    }
    // a signal that runs but has no period yet, and a display whose rate reads 0
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(60);
    pacer->setDisplayRefreshRate(0);
    feedRefresh(0.0, 0.0);
    for (int i = 0; i < 5; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call with no period and no display rate did not return in time");
    }
    // the display's rate known, the signal's period still none
    pacer->setDisplayRefreshRate(60);
    for (int i = 0; i < 5; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call with no period did not return in time");
    }
}

void PresentPacingSleepTests::carriedStateAcrossRateChange() {
    // one pacer for the whole run, as the client keeps it: presents at 60 Hz, then the display goes to 100 Hz and a
    // different thread presents with the slot and period the pacer still carries
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(60);
    pacer->setDisplayRefreshRate(60);
    {
        Feeder display(60.0);
        std::this_thread::sleep_for(milliseconds(40));
        for (int i = 0; i < 12; i++) {
            auto took = timedCall(pacer);
            QVERIFY2(took >= milliseconds(0) && took < BOUND, "a 60 Hz call did not return in time");
        }
    }
    {
        // the signal changes first, the target after (the order of the two is not fixed in the client)
        Feeder display(100.0);
        std::this_thread::sleep_for(milliseconds(25));
        for (int i = 0; i < 6; i++) {
            auto took = timedCall(pacer);
            QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call after the signal went to 100 Hz did not return in time");
        }
        pacer->setRefreshRateLimitPeriod(100);
        pacer->setDisplayRefreshRate(100);
        for (int i = 0; i < 12; i++) {
            auto took = timedCall(pacer);
            QVERIFY2(took >= milliseconds(0) && took < BOUND, "a 100 Hz call did not return in time");
        }
    }
    // the signal goes quiet (a cable pulled, a display asleep): no callback for over a quarter second
    std::this_thread::sleep_for(milliseconds(400));
    for (int i = 0; i < 6; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call on a quiet signal did not return in time");
    }
    // and comes back at another rate
    Feeder display(144.0);
    pacer->setRefreshRateLimitPeriod(144);
    pacer->setDisplayRefreshRate(144);
    std::this_thread::sleep_for(milliseconds(20));
    for (int i = 0; i < 12; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call after the signal came back did not return in time");
    }
}

void PresentPacingSleepTests::farOutputTimeDoesNotSleepForever() {
    // In phase at 60 Hz. Then ONE callback names a refresh an hour ahead, with its period as before: what a display
    // can hand out while it switches its mode. The present that reads it must still come back within the bound.
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(60);
    pacer->setDisplayRefreshRate(60);
    {
        Feeder display(60.0);
        std::this_thread::sleep_for(milliseconds(40));
        for (int i = 0; i < 6; i++) {
            auto took = timedCall(pacer);
            QVERIFY2(took >= milliseconds(0) && took < BOUND, "a healthy 60 Hz call did not return in time");
        }
    }
    uint64_t slotBefore = pacer->getSlotIndex();
    feedRefresh(3600.0, 1.0 / 60.0);
    auto took = timedCall(pacer);
    QVERIFY2(took >= milliseconds(0),
        "the pacer slept towards a refresh an hour ahead and did not return (given up after 2 s)");
    QVERIFY2(pacer->getSlotIndex() - slotBefore <= 2, "the call after a far output time advanced the slot index by more than 2");
    QVERIFY2(took < BOUND, qPrintable(QString("the call after a far output time took %1 us").arg(took.count())));
    // good callbacks follow: the presents are back at one a refresh within a few presents, not one per bound (the
    // far slot must not stay behind as "the last slot taken")
    Feeder display(60.0);
    std::this_thread::sleep_for(milliseconds(40));
    for (int i = 0; i < 4; i++) {
        auto after = timedCall(pacer);
        QVERIFY2(after >= milliseconds(0) && after < BOUND, "a call after the signal recovered did not return in time");
    }
    auto start = steady_clock::now();
    for (int i = 0; i < 12; i++) {
        auto after = timedCall(pacer);
        QVERIFY2(after >= milliseconds(0) && after < BOUND, "a call after the signal recovered did not return in time");
    }
    auto total = duration_cast<milliseconds>(steady_clock::now() - start).count();
    QVERIFY2(total >= 170 && total <= 260,
        qPrintable(QString("12 slots at 60 Hz after the recovery took %1 ms, 200 expected").arg(total)));
}

void PresentPacingSleepTests::farPastOutputTimeIsNotWalked() {
    // One callback names a refresh days in the past. The reader must not step from it to now a period at a time.
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(100);
    pacer->setDisplayRefreshRate(100);
    feedRefresh(-10.0 * 24.0 * 3600.0, 1.0 / 100.0);
    for (int i = 0; i < 5; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0), "a call after a far-past output time did not return");
        // a slot at most a period and a half away, and no long walk before it
        QVERIFY2(took < milliseconds(40), qPrintable(QString("a call after a far-past output time took %1 us").arg(took.count())));
    }
    // the reader alone: well under a millisecond
    int64_t refreshNs = 0;
    int64_t periodNs = 0;
    auto start = steady_clock::now();
    int64_t nowNs = duration_cast<nanoseconds>(start.time_since_epoch()).count();
    DisplayLink::instance().nextRefresh(nowNs, refreshNs, periodNs);
    auto took = duration_cast<microseconds>(steady_clock::now() - start).count();
    QVERIFY2(took < 1000, qPrintable(QString("reading the next refresh after a far-past output time took %1 us").arg(took)));
}

void PresentPacingSleepTests::badPeriodDoesNotSleepForever() {
    // In phase at 60 Hz, then callbacks whose period is nonsense (an hour; a nanosecond) with a sane output time.
    const double badPeriods[] = { 3600.0, 1.0e-9 };
    for (double badPeriod : badPeriods) {
        signalOff();
        auto pacer = std::make_shared<RefreshRateController>();
        pacer->setRefreshRateLimitPeriod(60);
        pacer->setDisplayRefreshRate(60);
        {
            Feeder display(60.0);
            std::this_thread::sleep_for(milliseconds(40));
            for (int i = 0; i < 6; i++) {
                auto took = timedCall(pacer);
                QVERIFY2(took >= milliseconds(0) && took < BOUND, "a healthy 60 Hz call did not return in time");
            }
        }
        feedRefresh(1.0 / 60.0, badPeriod);
        for (int i = 0; i < 3; i++) {
            auto took = timedCall(pacer);
            QVERIFY2(took >= milliseconds(0),
                qPrintable(QString("a call after a callback with a period of %1 s did not return").arg(badPeriod)));
            QVERIFY2(took < BOUND,
                qPrintable(QString("a call after a callback with a period of %1 s took %2 us").arg(badPeriod).arg(took.count())));
        }
    }
}

void PresentPacingSleepTests::onlyBadCallbacksReadAsQuietSignal() {
    // In phase at 60 Hz, then the signal sends nothing but callbacks naming a refresh an hour ahead. They must count
    // for nothing: after a quarter second the signal reads quiet and the presents go on at the target rate on the
    // free schedule, as with a silent signal.
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(60);
    pacer->setDisplayRefreshRate(60);
    {
        Feeder display(60.0);
        std::this_thread::sleep_for(milliseconds(40));
        for (int i = 0; i < 6; i++) {
            auto took = timedCall(pacer);
            QVERIFY2(took >= milliseconds(0) && took < BOUND, "a healthy 60 Hz call did not return in time");
        }
    }
    Feeder bad(60.0, 3600.0);
    std::this_thread::sleep_for(milliseconds(400));
    for (int i = 0; i < 4; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call under bad callbacks only did not return in time");
    }
    int64_t refreshNs = 0;
    int64_t periodNs = 0;
    int64_t nowNs = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    QVERIFY2(!DisplayLink::instance().nextRefresh(nowNs, refreshNs, periodNs),
        "a signal sending only far output times still hands out a next refresh");
    auto start = steady_clock::now();
    for (int i = 0; i < 12; i++) {
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0) && took < BOUND, "a call under bad callbacks only did not return in time");
    }
    auto total = duration_cast<milliseconds>(steady_clock::now() - start).count();
    QVERIFY2(total >= 170 && total <= 260,
        qPrintable(QString("12 free-schedule slots at 60 Hz under bad callbacks took %1 ms, 200 expected").arg(total)));
}

void PresentPacingSleepTests::farSlotPastTheLinkCheckIsBounded() {
    // The pacer's own bound, whatever the link lets through: the link's stored values are written directly here (a
    // refresh an hour ahead; then a period of an hour), round any check the callback makes. The call must return
    // inside the bound, count as ONE slot for the paced clock (not the far slot's thousands), and leave nothing
    // behind: the next presents are back at one a refresh.
    for (int variant = 0; variant < 2; variant++) {
        signalOff();
        auto pacer = std::make_shared<RefreshRateController>();
        pacer->setRefreshRateLimitPeriod(60);
        pacer->setDisplayRefreshRate(60);
        {
            Feeder display(60.0);
            std::this_thread::sleep_for(milliseconds(40));
            for (int i = 0; i < 6; i++) {
                auto took = timedCall(pacer);
                QVERIFY2(took >= milliseconds(0) && took < BOUND, "a healthy 60 Hz call did not return in time");
            }
        }
        const int64_t HOUR_NS = 3600LL * 1000000000LL;
        int64_t nowNs = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
        DisplayLink::instance()._running = true;
        DisplayLink::instance()._lastCallbackNs = nowNs;
        if (variant == 0) {
            DisplayLink::instance()._periodNs = 1000000000LL / 60;
            DisplayLink::instance()._nextRefreshNs = nowNs + HOUR_NS;
        } else {
            DisplayLink::instance()._periodNs = HOUR_NS;
            DisplayLink::instance()._nextRefreshNs = nowNs + 1000000000LL / 60;
        }
        uint64_t slotBefore = pacer->getSlotIndex();
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0),
            qPrintable(QString("variant %1: the pacer slept towards a far slot and did not return").arg(variant)));
        QVERIFY2(took < BOUND, qPrintable(QString("variant %1: the call took %2 us").arg(variant).arg(took.count())));
        // one slot exactly: the far slot is never counted (the game loop steps the ride by the slots it sees)
        uint64_t advanced = pacer->getSlotIndex() - slotBefore;
        QVERIFY2(advanced == 1,
            qPrintable(QString("variant %1: the bounded call advanced the slot index by %2").arg(variant).arg(advanced)));
        // and it is counted, once: the pacer's own count of slots it did not sleep towards
        QVERIFY2(pacer->getBoundedSleeps() == 1,
            qPrintable(QString("variant %1: the bounded-sleep count reads %2, 1 expected").arg(variant).arg(pacer->getBoundedSleeps())));
        Feeder display(60.0);
        std::this_thread::sleep_for(milliseconds(40));
        for (int i = 0; i < 4; i++) {
            auto after = timedCall(pacer);
            QVERIFY2(after >= milliseconds(0) && after < BOUND, "a call after the far slot did not return in time");
        }
        auto start = steady_clock::now();
        slotBefore = pacer->getSlotIndex();
        for (int i = 0; i < 12; i++) {
            auto after = timedCall(pacer);
            QVERIFY2(after >= milliseconds(0) && after < BOUND, "a call after the far slot did not return in time");
        }
        auto total = duration_cast<milliseconds>(steady_clock::now() - start).count();
        QVERIFY2(total >= 170 && total <= 260,
            qPrintable(QString("variant %1: 12 slots at 60 Hz after the far slot took %2 ms, 200 expected").arg(variant).arg(total)));
        advanced = pacer->getSlotIndex() - slotBefore;
        QVERIFY2(advanced >= 11 && advanced <= 14,
            qPrintable(QString("variant %1: 12 presents advanced the slot index by %2").arg(variant).arg(advanced)));
    }
}

void PresentPacingSleepTests::farValuesInForceStayPaced() {
    // Far values that STAY in force round the link's check, across 12 presents with no good callback between: every
    // present declines its slot. They must not run flat out: the first goes at once, the rest keep the target rate on
    // the free schedule. All return, about 12 target periods in all, one slot and one count each.
    auto pacer = std::make_shared<RefreshRateController>();
    pacer->setRefreshRateLimitPeriod(60);
    pacer->setDisplayRefreshRate(60);
    {
        Feeder display(60.0);
        std::this_thread::sleep_for(milliseconds(40));
        for (int i = 0; i < 6; i++) {
            auto took = timedCall(pacer);
            QVERIFY2(took >= milliseconds(0) && took < BOUND, "a healthy 60 Hz call did not return in time");
        }
    }
    const int64_t HOUR_NS = 3600LL * 1000000000LL;
    uint64_t slotBefore = pacer->getSlotIndex();
    auto start = steady_clock::now();
    const int CALLS = 12;
    for (int i = 0; i < CALLS; i++) {
        // the far refresh, as if a callback had just brought it (so the signal never reads stale)
        int64_t nowNs = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
        DisplayLink::instance()._running = true;
        DisplayLink::instance()._periodNs = 1000000000LL / 60;
        DisplayLink::instance()._nextRefreshNs = nowNs + HOUR_NS;
        DisplayLink::instance()._lastCallbackNs = nowNs;
        auto took = timedCall(pacer);
        QVERIFY2(took >= milliseconds(0), "a call under far values in force did not return");
        QVERIFY2(took < BOUND, qPrintable(QString("a call under far values in force took %1 us").arg(took.count())));
    }
    auto total = duration_cast<milliseconds>(steady_clock::now() - start).count();
    // the first at once, then 11 periods of 16.7 ms: 183 ms; flat out would be a few milliseconds
    QVERIFY2(total >= 150 && total <= 260,
        qPrintable(QString("12 declined presents at 60 Hz took %1 ms, about 183 expected").arg(total)));
    uint64_t advanced = pacer->getSlotIndex() - slotBefore;
    QVERIFY2(advanced == (uint64_t)CALLS, qPrintable(QString("12 declined presents advanced the slot index by %1").arg(advanced)));
    QVERIFY2(pacer->getBoundedSleeps() == (uint64_t)CALLS,
        qPrintable(QString("12 declined presents counted %1 bounded sleeps").arg(pacer->getBoundedSleeps())));
}
