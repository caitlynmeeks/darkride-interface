//
//  VulkanQuitEventMac.h
//  interface/src/ui
//
//  macOS: a quit asked from outside the app (the Dock's Quit, another app, a log out or shut down) while one of
//  the Vulkan closing dialogs is up. macOS's own handling of the quit Apple event turns it away while an
//  application-modal dialog is on the screen, so the Dock's Quit did nothing while the dialog whose one button is
//  "Close Darkride" was up. While such a dialog is up the app takes that one event itself; the dialog's owner
//  (VulkanMenuItem.cpp) then closes the dialog, which ends the app as its button does. The handler that was there
//  before is put back when the last such dialog has gone.
//
//  Empty unless the build has the setting (DARKRIDE_VULKAN_SETTING) and is for macOS.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_VulkanQuitEventMac_h
#define hifi_VulkanQuitEventMac_h

#include <QtGlobal>

#if DARKRIDE_VULKAN_SETTING && defined(Q_OS_MACOS)

#include <functional>

namespace vulkanmenu {
namespace mac {

// From now on a quit Apple event calls `asked` (on the main thread, inside the event's handler: do nothing there
// but queue the work) in place of macOS's own handling. A second call only replaces `asked`. False when the event
// couldn't be taken (the quit then behaves as before).
bool takeQuitEvent(std::function<void()> asked);

// Puts back the handler that was there before takeQuitEvent. Does nothing when the event isn't taken.
void giveBackQuitEvent();

}   // namespace mac
}   // namespace vulkanmenu

#endif // DARKRIDE_VULKAN_SETTING && Q_OS_MACOS

#endif // hifi_VulkanQuitEventMac_h
