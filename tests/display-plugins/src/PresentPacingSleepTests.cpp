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

    // One call of the pacer on a thread of its own. The time it took, or -1 ms when it did not return.
    milliseconds timedCall(const Pacer& pacer) {
        auto done = std::make_shared<std::promise<milliseconds>>();
        auto result = done->get_future();
        std::thread([pacer, done] {
            auto start = steady_clock::now();
            pacer->sleepThreadIfNeeded(nullptr, false, false);
            done->set_value(duration_cast<milliseconds>(steady_clock::now() - start));
        }).detach();
        if (result.wait_for(GIVE_UP) != std::future_status::ready) {
            return milliseconds(-1);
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
        explicit Feeder(double hz) : _thread([this, hz] {
            const auto period = duration_cast<nanoseconds>(duration<double>(1.0 / hz));
            auto next = steady_clock::now();
            while (!_stop) {
                // a callback arrives about a period before the refresh it announces
                feedRefresh(1.0 / hz, 1.0 / hz);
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
    feedRefresh(3600.0, 1.0 / 60.0);
    auto took = timedCall(pacer);
    QVERIFY2(took >= milliseconds(0),
        "the pacer slept towards a refresh an hour ahead and did not return (given up after 2 s)");
    QVERIFY2(took < BOUND, qPrintable(QString("the call after a far output time took %1 ms").arg(took.count())));
    // good callbacks follow: the presents go on
    Feeder display(60.0);
    std::this_thread::sleep_for(milliseconds(40));
    for (int i = 0; i < 6; i++) {
        auto after = timedCall(pacer);
        QVERIFY2(after >= milliseconds(0) && after < BOUND, "a call after the signal recovered did not return in time");
    }
}
