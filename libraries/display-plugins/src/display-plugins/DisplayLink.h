//
//  DisplayLink.h
//  libraries/display-plugins/src/display-plugins
//
//  The display's refresh signal (on macOS a CVDisplayLink, one callback per refresh of the display the window is on),
//  for pacing the presents in phase with the refreshes (RefreshRateController::sleepThreadIfNeeded presents just
//  after each refresh, so the frame is flushed early in the refresh's interval and the compositor shows it at the
//  next one, whatever the flush's own wait) and for a scripted test's record of the refreshes (Test.takeRefreshTrace).
//  Elsewhere a stub that never has a refresh, and the presents keep a schedule of their own. PHYSICS.md "The driver's
//  stutter" (2026-10-20).
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//
// FROZEN: DARKRIDE VEHICLE PATH (2026-10-31). DO NOT EDIT WITHOUT THE MASTER PLAN.
// Frozen here: the whole file (see DisplayLink.cpp).
// This code is tuned to the millisecond. The monorail, karts and every ride depend on it, and small "harmless"
// changes here have broken the ride before (strobing, judder, frame drops). Before changing anything frozen:
//   1. the physics, performance and rendering owners work on it together, all three on Claude Fable (not a
//      lighter model), with one written master plan agreed before any code;
//   2. run the full vehicle check (team/VEHICLE-PERFORMANCE.md), ending with Caity's own ride at the display's
//      real rate in a heavy world;
//   3. release merges it only as checked.
// When unsure whether a change counts, it counts.

#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

class DisplayLink {
public:
    static DisplayLink& instance();

    // the display under that point of the global screen space (a CGDirectDisplayID), 0 when none or unsupported
    static uint32_t displayAt(int globalX, int globalY);

    // (re)starts on the display (0 for the main display); a no-op where unsupported
    void start(uint32_t displayId);
    void stop();
    bool isRunning() const { return _running; }
    // the display the link runs on (a CGDirectDisplayID), 0 when it is not running
    uint32_t displayId() const { return _running ? _displayId : 0; }
    // running, yet no refresh callback for half a second (since the start, or since the last one): the display
    // went quiet, or the link is on a display that is not refreshing; the plugin's watchdog restarts it
    bool isQuiet(int64_t nowNs) const;

    // The next refresh's instant on std::chrono::steady_clock (nanoseconds since its epoch), predicted from the last
    // callback, and the refresh period; false when there is no recent refresh (none within a quarter second: the
    // link is off, or the display went away)
    bool nextRefresh(int64_t nowNs, int64_t& refreshNs, int64_t& periodNs) const;

    // the trace: usecTimestampNow() of each refresh, from the callback's own prediction of it
    void setTracing(bool on);
    std::vector<uint64_t> takeTrace();

    // the callback (the display link's own thread). A callback is REFUSED, and stores nothing (not the refresh, not
    // the period, not "a callback arrived"), when its time stamp's host time is not flagged valid, its period lies
    // outside PERIOD_MIN_NS to PERIOD_MAX_NS (0 = none reported: the period stored last stands), or its output time lies outside
    // OUTPUT_LOW_PERIODS to OUTPUT_HIGH_PERIODS periods from now. A signal sending only such callbacks reads quiet
    // after a quarter second, as a silent one does. (2026-11-16, GitHub #87: a display changing its rate handed out
    // one refresh far ahead, the present thread slept towards it for good, and Quit hung behind it.)
    // stampFlags: the time stamp's own flags, for the refusal's log line only.
    void onRefresh(double secondsToOutput, double periodSeconds, bool hostTimeValid = true, uint64_t stampFlags = 0);

    // The range of a usable callback. The period: what RefreshRateController::getPacedPeriodSeconds calls sensible
    // (20 to 1000 Hz). The output time, in periods from now: measured healthy at 1.24 to 1.50 periods ahead, never
    // behind (performance, 2026-11-16: 144, 100, 60 and 50 Hz on two displays, 18 pacing states), so 4 ahead is
    // over twice the largest healthy value. Behind is accepted to 16 periods: lateness there is the
    // callback's delivery delay on a loaded machine, not a bad stamp (it is still a true point on the display's
    // grid, and nextRefresh steps on from it); the low limit only has to stop the far past.
    static constexpr int64_t PERIOD_MIN_NS = 1000000;
    static constexpr int64_t PERIOD_MAX_NS = 50000000;
    static constexpr double OUTPUT_LOW_PERIODS = -16.0;
    static constexpr double OUTPUT_HIGH_PERIODS = 4.0;
    // callbacks refused since the process began (any thread; written only when one is refused)
    uint64_t refusedCallbacks() const { return _refusedCallbacks.load(std::memory_order_relaxed); }

private:
    DisplayLink() = default;
    ~DisplayLink();

    void* _link { nullptr };
    uint32_t _displayId { 0 };
    std::atomic<bool> _running { false };
    std::atomic<int64_t> _nextRefreshNs { 0 };
    std::atomic<int64_t> _periodNs { 0 };
    std::atomic<int64_t> _lastCallbackNs { 0 };
    std::atomic<int64_t> _startedNs { 0 };
    std::atomic<uint64_t> _refusedCallbacks { 0 };
    // the refusals' log line, at most one a second (the link's own thread only)
    int64_t _refusedLoggedNs { 0 };
    uint64_t _refusedAtLastLog { 0 };
    std::atomic<bool> _tracing { false };
    std::mutex _traceMutex;
    std::vector<uint64_t> _trace;
};
