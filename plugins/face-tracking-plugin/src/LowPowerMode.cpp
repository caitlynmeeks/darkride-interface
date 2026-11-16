//
//  LowPowerMode.cpp
//  plugins/face-tracking-plugin/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LowPowerMode.h"

#ifndef __APPLE__  // LowPowerMode_mac.mm

#ifdef _WIN32
#include <windows.h>
#endif

bool lowPowerMode() {
#ifdef _WIN32
    SYSTEM_POWER_STATUS status;
    return GetSystemPowerStatus(&status) && status.SystemStatusFlag == 1;
#else
    return false;
#endif
}

#endif
