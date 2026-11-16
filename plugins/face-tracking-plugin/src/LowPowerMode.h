//
//  LowPowerMode.h
//  plugins/face-tracking-plugin/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

// whether the person has asked their computer to save energy: macOS's Low Power Mode, Windows' battery saver. Cheap
// enough to ask once a second, from any thread
bool lowPowerMode();
