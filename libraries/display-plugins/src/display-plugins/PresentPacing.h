//
//  PresentPacing.h
//  libraries/display-plugins/src/display-plugins
//
//  Created on 2026-11-15 for Darkride (the Vulkan plan's step (b), the shared frame-pacing interface).
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE or https://opensource.org/licenses/MIT
//
// FROZEN: DARKRIDE VEHICLE PATH (2026-10-31). DO NOT EDIT WITHOUT THE MASTER PLAN.
// Frozen here: the whole file (the frame pacer's ownership, and the refresh-rate and cadence operators the
// refresh-rate manager is handed; see PresentPacing.cpp).
// This code is tuned to the millisecond. The monorail, karts and every ride depend on it, and small "harmless"
// changes here have broken the ride before (strobing, judder, frame drops). Before changing anything frozen:
//   1. the physics, performance and rendering owners work on it together, all three on Claude Fable (not a
//      lighter model), with one written master plan agreed before any code;
//   2. run the full vehicle check (team/VEHICLE-PERFORMANCE.md), ending with Caity's own ride at the display's
//      real rate in a heavy world;
//   3. release merges it only as checked.
// When unsure whether a change counts, it counts.
//
//  The process's one frame pacer (RefreshRateController) and the two function objects the refresh-rate manager
//  reaches it through, in a place that names no graphics backend: every display path paces with this one pacer,
//  so the governor, the cadence counters and the physics' paced clock read the same thing whichever backend draws.
//
//  THE CONTRACT: what a display path owes the pacer, per pass of its present thread, in this order (today's
//  OpenGL order, OpenGLDisplayPlugin::present and PresentThread::run):
//   1. At the start of the present: clockStartTime(); then the slot is handed to the game loop
//      (DisplayPlugin::_presentSlot = getSlotIndex(), then incrementPresentCount(), which emits presented(frame, slot)).
//   2. With the frame in hand: notePresentedFrame(new or held); for a new frame noteNewFrame(mainUs, buildUs) from
//      the stamps on the gpu::Frame. A held frame is composited again, not executed again (headsets excepted).
//   3. Before the picture is handed to the display: clockEndTime().
//   4. After the hand-over returns: notePresentCost(the present's own work, never its wait for the display; GPU ms),
//      then, when getPresentDeadlineNs() is not 0, notePresentSlack(the deadline less now).
//   5. After the present, with every lock the present held let go: sleepThreadIfNeeded(thread, isHmd, swapWaits).
//      This is the frame's one pacing wait.
//   6. The period reported upward (DisplayPlugin::getPresentPeriod): 0 for a headset, 0 when the hand-over to the
//      display itself waits for the refresh in place of the pacer, else getPacedPeriodSeconds(). Never a period of
//      the display path's own.
//   7. The refresh signal (DisplayLink) is the signal of the display the window is on, never of the GPU that draws.
//   8. The target rate and the display's rate come only from the refresh-rate manager, through refreshRateOperator().
//  controller() is for a present thread's constructor and the two operators below: never called per present or per
//  game-loop update (a present thread keeps the pointer it took).
//

#pragma once

#include <functional>
#include <memory>

#include "RefreshRateController.h"

namespace PresentPacing {
    // the process's one pacer: made at the first call and never destroyed (deliberately kept: no destructor runs on
    // it at exit, so a present thread that did not stop in time can never sleep on a pacer that is gone)
    std::shared_ptr<RefreshRateController> controller();

    // a present thread is pacing with it: set by the present thread's constructor, cleared by its destructor
    void attach();
    void detach();
    bool attached();

    // the function object the refresh-rate manager sets (the target rate, the display's own rate) through; it sets
    // nothing while no present thread is attached
    std::function<void(int, int)> refreshRateOperator();
    // the present cadence's last whole second, for the refresh governor and the Stats line (any thread); empty
    // counters while no present thread is attached
    std::function<RefreshRateController::CadenceCounters()> cadenceCountersOperator();
}
