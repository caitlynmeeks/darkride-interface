//
//  ScreenHooks.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ScreenHooks.h"

#include "Panels.h"

void ScreenSlotHook::closeWanted() {
    Panels::screenCloseWanted();
}
