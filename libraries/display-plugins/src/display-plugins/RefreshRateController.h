//
//  RefreshRateController.h
//  libraries/display-pluging/src/display-plugin
//
//  Created by Dante Ruiz on 2019-04-15.
//  Copyright 2019 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//
// FROZEN: DARKRIDE VEHICLE PATH (2026-10-31). DO NOT EDIT WITHOUT THE MASTER PLAN.
// Frozen here: the whole file (see RefreshRateController.cpp).
// This code is tuned to the millisecond. The monorail, karts and every ride depend on it, and small "harmless"
// changes here have broken the ride before (strobing, judder, frame drops). Before changing anything frozen:
//   1. the physics, performance and rendering owners work on it together, all three on Claude Fable (not a
//      lighter model), with one written master plan agreed before any code;
//   2. run the full vehicle check (team/VEHICLE-PERFORMANCE.md), ending with Caity's own ride at the display's
//      real rate in a heavy world;
//   3. release merges it only as checked.
// When unsure whether a change counts, it counts.

#ifndef hifi_RefreshRateController_h
#define hifi_RefreshRateController_h

#include <DependencyManager.h>

#include <chrono>
#include <atomic>
#include <mutex>

class QThread;

class RefreshRateController {
public:
    RefreshRateController() = default;
    ~RefreshRateController() = default;

    void setRefreshRateLimitPeriod(int refreshRateLimit);
    int getRefreshRateLimitPeriod() const;

    // the display's own rate (Hz), what the display-based profile targets; 0 when unknown
    void setDisplayRefreshRate(int refreshRate) { _displayRefreshRate = refreshRate; }
    // the period the presents are paced at, in seconds (sleepThreadIfNeeded); 0 when they are not paced to a
    // sensible one (a minimized window's, or none set yet)
    float getPacedPeriodSeconds() const;
    // the slot of the next present: counts the paced intervals, one per present as a rule and more when a present
    // lost one (DisplayPlugin::presented carries it to the game loop)
    uint64_t getSlotIndex() const { return _slotIndex; }
    // presents since this pacer was made whose slot lay further off than the bound and was not slept towards
    // (sleepThreadIfNeeded); written only when it happens
    uint64_t getBoundedSleeps() const { return _boundedSleeps.load(std::memory_order_relaxed); }

    // The present cadence's counters (team/performance/INSTRUMENTS-PLAN.md, item 3): a few integers the present
    // thread keeps per present and rolls over once a second, so any thread can read what the last whole second's
    // presents looked like (one short lock per read). Paid every present: a dozen integer operations.
    // how a present was paced: in phase with the display's refreshes (the slots), on the free schedule (no refresh
    // signal, or a target that is no whole fraction of the display's rate), by vsync at the display's own rate (the
    // swap waits for the refresh: one present per refresh, which the controller cannot count), or by an HMD
    enum class Schedule { PHASE, FREE, VSYNC, HMD };
    struct CadenceCounters {
        int displayRefreshRate { 0 };   // Hz: the display link's measured rate while it runs, else the screen's
        int presents { 0 };             // presents in the second
        int onOneRefresh { 0 };         // in phase, one refresh after the last present
        int onTwoRefreshes { 0 };       // two refreshes after the last: a frame shown twice, or a present every second refresh
        int onThreeRefreshes { 0 };
        int onMoreRefreshes { 0 };
        int onFreeSchedule { 0 };       // off the display's phase: no refresh signal, or a target that is no whole fraction of the display's rate
        int withVsync { 0 };            // paced by vsync at the display's own rate (in phase by the hardware; refreshes per present unknown here)
        int inHmd { 0 };                // paced by the HMD
        int late { 0 };                 // arrived after their slot: the present before overran it
        // handed to the display with less than PRESENT_SLACK_FLOOR_US before their refresh, or past it: the compositor
        // then shows the frame a refresh late while the interval count above stays whole, so these are the misses the
        // counts above cannot see (entry 34, 2026-11-09: a heavy view at 144 with shadows, every present in phase, the
        // picture alternating on-time and one-step-old frames)
        int missed { 0 };
        int slackPresents { 0 };        // presents in phase whose slack was read (the missed count's whole)
        int minSlackUs { 1000000 };     // the least slack of the second's presents (us; negative past the refresh)
        int maxLateUs { 0 };            // the worst of them
        int repeated { 0 };             // showed the frame before again (no new frame was ready)
        // the frames' fit, what the cadence governor's return reads (RefreshRateManager): each stage's own work
        // against 70 % of one refresh of the display, never its waits (with vsync the swap waits for the refresh, and
        // a gate that counted the wait parked a session at half rate for good: performance's ride, 2026-10-31)
        int newFrames { 0 };
        int slowMainFrames { 0 };       // whose main-thread frame took over 70 % of a refresh
        int slowBuildFrames { 0 };      // whose render-thread build took over 70 % of a refresh
        int maxMainUs { 0 };
        int maxBuildUs { 0 };
        int slowExecutes { 0 };         // presents whose own work (the present less its swap) took over half a refresh (its real budget at full rate)
        int maxExecuteUs { 0 };
        float gpuMs { 0.0f };           // the GPU's frame time as last averaged
        // 0 on a healthy display, read by no decision (2026-11-16, GitHub #87): the display link's callbacks refused
        // in the second (DisplayLink::onRefresh's range check), and the presents whose slot lay further off than the
        // pacer's bound and was not slept towards (sleepThreadIfNeeded)
        int refusedCallbacks { 0 };
        int boundedSleeps { 0 };
        int64_t rolledAtNs { 0 };       // when the second ended, on std::chrono::steady_clock; 0 before the first second
        int64_t startedAtNs { 0 };      // when it began, on the same clock (the governor skips a second that began before a change of target)
    };
    CadenceCounters getCadenceCounters() const;
    // the present under way, for the frame trace (present thread): refreshes since the last present (0 off the
    // display's phase) and how late it came past its slot, in microseconds (0 when on time)
    int getPresentRefreshes() const { return _presentRefreshes; }
    int getPresentLateUs() const { return _presentLateUs; }
    // the present thread says whether the present under way shows a new frame; a held one counts as repeated
    void notePresentedFrame(bool newFrame);
    // a new frame's own work (the main thread's frame and the render thread's build, microseconds, stamped on the
    // gpu::Frame), and the present's own work (the present less its swap) with the GPU's frame time; present thread
    void noteNewFrame(int mainUs, int buildUs);
    void notePresentCost(int executeUs, float gpuMs);
    // how long before its refresh the present under way returned (microseconds; negative when past it); present thread.
    // Under PRESENT_SLACK_FLOOR_US the frame is counted as missed: the flush's hand-off to the compositor within a
    // millisecond of a refresh waits 1.4 to 2.4 ms (the pacing's measurements of 2026-10-20), past the refresh
    void notePresentSlack(int slackUs);
    static const int PRESENT_SLACK_FLOOR_US = 1000;
    // whether the presents are in phase with the display's refreshes (the slots) or on the free schedule
    bool isInPhase() const { return _inPhase; }
    // the refresh the present under way is due for, on std::chrono::steady_clock (nanoseconds); 0 off the phase
    int64_t getPresentDeadlineNs() const { return _lastDeadlineNs; }

    void clockStartTime() { _startTime = std::chrono::high_resolution_clock::now(); }
    void clockEndTime() { _endTime = std::chrono::high_resolution_clock::now(); }
    // Paces the presents, waiting precisely for the next slot (a coarse sleep, then a spin for the last fraction of
    // a millisecond). With the display's refresh signal (DisplayLink) and a target at the display's rate, each slot
    // is just after a refresh; otherwise the slots are an absolute schedule, one every period on the steady clock.
    // The frames then land on the display's refreshes evenly (PHYSICS.md "The driver's stutter": the old sleep, whole
    // milliseconds measured from the present's own duration, wandered by a millisecond either way and the display
    // repeated or skipped a frame wherever that drifted across a refresh). On the free schedule a present that ran
    // late is followed by a shorter wait, back onto it; more than a period late, the schedule restarts from now.
    // With vsync the swap itself waits for the display's refresh, so a target at the display's rate sleeps not at
    // all; an HMD never sleeps.
    std::chrono::nanoseconds sleepThreadIfNeeded(QThread* thread, bool isHmd, bool vsync = false);
private:
    void countPresent(int64_t nowNs, Schedule schedule, int refreshes, int lateUs, int displayRate);
    // a log line when the schedule, the target or the display's rate changes (present thread)
    void logSchedule(bool inPhase, int refreshesPerPresent, int targetRate, int displayRate, bool linkRunning);
    // a slot further off than the bound was not taken, or (unsleptNs 0) the link's period was out of range and not
    // used (present thread): the count, and a log line at most once a second
    void noteBoundedSleep(int64_t nowNs, int64_t unsleptNs, int64_t linkPeriodNs, int refreshesPerPresent, bool inPhase);
    std::chrono::time_point<std::chrono::high_resolution_clock> _startTime { std::chrono::high_resolution_clock::now() };
    std::chrono::time_point<std::chrono::high_resolution_clock> _endTime { std::chrono::high_resolution_clock::now() };
    std::atomic<int64_t> _refreshRateLimitPeriod { 50 };
    std::atomic<int> _displayRefreshRate { 0 };
    std::atomic<int64_t> _pacedPeriodNs { 0 };   // the period of the slots as last paced (the display's when locked)
    std::atomic<uint64_t> _slotIndex { 0 };
    // after the free schedule restarts (a present that overran its period, a change of rate) the slots are not whole
    // periods after the last ones: the clock is reported unpaced (getPacedPeriodSeconds 0) for this many presents more
    std::atomic<int> _unpacedPresents { 0 };
    // the bound (2026-11-16): see getBoundedSleeps; the log line's limit and the counts at the last second's roll
    // (present thread only)
    std::atomic<uint64_t> _boundedSleeps { 0 };
    int64_t _boundedLoggedNs { 0 };
    uint64_t _boundedAtLastLog { 0 };
    uint64_t _boundedAtRoll { 0 };
    uint64_t _refusedAtRoll { 0 };
    // how late the kernel's sleep wakes the present thread, a decaying maximum: the spin before a slot covers it
    int64_t _sleepLateNs { 600000 };
    // the schedule (present thread only)
    uint64_t _presentCount { 0 };
    int64_t _lastSlotNs { 0 };   // the last locked slot: the next is in a later interval
    int64_t _lastDeadlineNs { 0 };   // the refresh the present in the last slot is due for
    bool _scheduled { false };
    std::chrono::nanoseconds _scheduledPeriod { 0 };
    std::chrono::steady_clock::time_point _nextPresent;
    // the cadence counters: the second being counted (present thread only) and the last whole second (under the lock)
    CadenceCounters _cadenceCounting;
    CadenceCounters _cadenceLastSecond;
    int64_t _cadenceSecondStartNs { 0 };
    mutable std::mutex _cadenceMutex;
    int _presentRefreshes { 0 };
    int _presentLateUs { 0 };
    bool _presentRepeated { false };   // the present under way shows the frame before again (repeated, never missed)
    std::atomic<bool> _inPhase { false };
    // what the last log line said (present thread only)
    int _loggedInPhase { -1 };
    int _loggedRefreshesPerPresent { 0 };
    int _loggedTargetRate { 0 };
    int _loggedDisplayRate { 0 };
};

#endif
