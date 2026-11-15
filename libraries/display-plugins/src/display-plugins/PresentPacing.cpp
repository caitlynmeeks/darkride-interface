//
//  PresentPacing.cpp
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
// refresh-rate manager is handed: Display::setDisplayPlugin).
// This code is tuned to the millisecond. The monorail, karts and every ride depend on it, and small "harmless"
// changes here have broken the ride before (strobing, judder, frame drops). Before changing anything frozen:
//   1. the physics, performance and rendering owners work on it together, all three on Claude Fable (not a
//      lighter model), with one written master plan agreed before any code;
//   2. run the full vehicle check (team/VEHICLE-PERFORMANCE.md), ending with Caity's own ride at the display's
//      real rate in a heavy world;
//   3. release merges it only as checked.
// When unsure whether a change counts, it counts.
//

#include "PresentPacing.h"

#include <atomic>

namespace {
    std::atomic<bool> presentThreadAttached { false };
}

std::shared_ptr<RefreshRateController> PresentPacing::controller() {
    // kept for the life of the process and never destroyed: see the header
    static const auto* kept = new std::shared_ptr<RefreshRateController>(std::make_shared<RefreshRateController>());
    return *kept;
}

void PresentPacing::attach() {
    presentThreadAttached = true;
}

void PresentPacing::detach() {
    presentThreadAttached = false;
}

bool PresentPacing::attached() {
    return presentThreadAttached;
}

std::function<void(int, int)> PresentPacing::refreshRateOperator() {
    return [](int targetRefreshRate, int displayRefreshRate) {
        if (!attached()) {
            return;
        }
        auto refreshRateController = controller();
        refreshRateController->setRefreshRateLimitPeriod(targetRefreshRate);
        refreshRateController->setDisplayRefreshRate(displayRefreshRate);
    };
}

std::function<RefreshRateController::CadenceCounters()> PresentPacing::cadenceCountersOperator() {
    return []() -> RefreshRateController::CadenceCounters {
        if (!attached()) {
            return RefreshRateController::CadenceCounters();
        }
        return controller()->getCadenceCounters();
    };
}
