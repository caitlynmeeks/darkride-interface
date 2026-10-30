//
//  LowPowerMode_mac.mm
//  plugins/face-tracking-plugin/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LowPowerMode.h"

#import <Foundation/Foundation.h>

bool lowPowerMode() {
    @autoreleasepool {
        // macOS 12 and later
        if (@available(macOS 12.0, *)) {
            return [[NSProcessInfo processInfo] isLowPowerModeEnabled];
        }
        return false;
    }
}
