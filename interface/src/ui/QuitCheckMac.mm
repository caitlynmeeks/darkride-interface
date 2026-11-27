//
//  QuitCheckMac.mm
//  interface/src/ui
//
//  macOS's part of the quit check (QuitCheck.h): whether the quit being handled is an Apple event, and whether it is
//  the system's (a log out, restart or shut down carries its reason in the event's kAEQuitReason attribute).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include <QtGlobal>
#ifdef Q_OS_MACOS

#include "QuitCheck.h"
#include "QuitCheckMenus.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <CoreServices/CoreServices.h>

namespace quitcheck {
namespace mac {

bool isQuitEvent(bool& fromSystem) {
    fromSystem = false;
    @autoreleasepool {
        NSAppleEventDescriptor* event = [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
        if (!event || [event eventClass] != kCoreEventClass || [event eventID] != kAEQuitApplication) {
            return false;
        }
        NSAppleEventDescriptor* reason = [event attributeDescriptorForKeyword:kAEQuitReason];
        if (reason) {
            OSType why = [reason typeCodeValue];
            if (why == 0) {
                why = [reason enumCodeValue];
            }
            fromSystem = why == kAELogOut || why == kAEReallyLogOut || why == kAEShowRestartDialog ||
                         why == kAEShowShutdownDialog || why == kAERestart || why == kAEShutDown;
        }
        return true;
    }
}

void bringToFront() {
    @autoreleasepool {
        if (@available(macOS 14.0, *)) {
            [NSApp activate];
        } else {
            [NSApp activateIgnoringOtherApps:YES];
        }
    }
}

// the menu and every submenu under it; the count of menus told
static int endTracking(NSMenu* menu, int depth) {
    if (!menu || depth > 16) {   // a menu tree is a few levels deep; the limit only guards a loop
        return 0;
    }
    [menu cancelTrackingWithoutAnimation];
    int told = 1;
    for (NSMenuItem* item in [menu itemArray]) {
        if ([item hasSubmenu]) {
            told += endTracking([item submenu], depth + 1);
        }
    }
    return told;
}

int endMenuTracking() {
    @autoreleasepool {
        return endTracking([NSApp mainMenu], 0);
    }
}

}
}

#endif // Q_OS_MACOS
