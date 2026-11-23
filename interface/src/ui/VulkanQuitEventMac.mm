//
//  VulkanQuitEventMac.mm
//  interface/src/ui
//
//  macOS: the quit Apple event while a Vulkan closing dialog is up (VulkanQuitEventMac.h).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VulkanQuitEventMac.h"

#if DARKRIDE_VULKAN_SETTING && defined(Q_OS_MACOS)

#import <CoreServices/CoreServices.h>

namespace vulkanmenu {
namespace mac {

static std::function<void()> whenAsked;
static bool taken { false };
// the handler that was there before ours (AppKit's), kept exactly as the system gave it, to put back
static bool hadEarlier { false };
static AEEventHandlerUPP earlierHandler { nullptr };
static SRefCon earlierRefcon { nullptr };
static AEEventHandlerUPP ourHandler { nullptr };

// The event's sender and contents are not read: whoever asks, and for whatever reason, the answer is the same
// (the dialog closes, as its one button does). Nothing is sent back but "handled".
static OSErr quitAsked(const AppleEvent*, AppleEvent*, SRefCon) {
    if (whenAsked) {
        whenAsked();
    }
    return noErr;
}

bool takeQuitEvent(std::function<void()> asked) {
    whenAsked = std::move(asked);
    if (taken) {
        return true;
    }
    hadEarlier = AEGetEventHandler(kCoreEventClass, kAEQuitApplication, &earlierHandler, &earlierRefcon, false) == noErr;
    if (!ourHandler) {
        ourHandler = NewAEEventHandlerUPP(quitAsked);
    }
    taken = AEInstallEventHandler(kCoreEventClass, kAEQuitApplication, ourHandler, nullptr, false) == noErr;
    if (!taken) {
        whenAsked = nullptr;
    }
    return taken;
}

void giveBackQuitEvent() {
    whenAsked = nullptr;
    if (!taken) {
        return;
    }
    taken = false;
    if (hadEarlier) {
        AEInstallEventHandler(kCoreEventClass, kAEQuitApplication, earlierHandler, earlierRefcon, false);
    } else {
        AERemoveEventHandler(kCoreEventClass, kAEQuitApplication, ourHandler, false);
    }
}

}   // namespace mac
}   // namespace vulkanmenu

#endif // DARKRIDE_VULKAN_SETTING && Q_OS_MACOS
