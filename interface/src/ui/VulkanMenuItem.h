//
//  VulkanMenuItem.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Developer > Render > "Use Vulkan (experimental)" and its notices, as widgets (they must show when the panels
//  over the view don't): the menu item, the small notice after a tick, the dialog after a start that asked for
//  Vulkan and didn't get it, and what a run's notices show. The words and rules: VulkanNoticeText.h. The stored tick
//  and what a start did: rendering's graphics/VulkanSetting.h; this file never names a Settings key.
//
//  The item is a plain action: it has no name in the menu's table of options, so a script can't tick, trigger or
//  read it, and the tick is stored from its triggered(bool) only (a person's click). The menu's own saved ticks
//  leave it out (Menu::TICK_NOT_SAVED), so no start triggers it from a settings file.
//
//  Empty unless the build has the setting (DARKRIDE_VULKAN_SETTING).
//

#ifndef hifi_VulkanMenuItem_h
#define hifi_VulkanMenuItem_h

#if DARKRIDE_VULKAN_SETTING

class QAction;

namespace graphics {
class VulkanNotices;
}

namespace vulkanmenu {

// Makes `action` the item and adds it to the menu it was made for (MenuWrapper::newAction: its parent is the real
// menu). Nothing is added when the build's platform doesn't offer the setting; the action is deleted then.
void addItem(QAction* action);

// At the start, after the main window: says what the last start has to say (a dialog or a small notice), a moment
// after the window is up.
void install();

// A run's notices (the plain-shader line, the lost GPU, the lost picture). install() connects the app's one
// notices object (graphics::vulkanNotices()), so nothing else needs to call it.
void listenTo(graphics::VulkanNotices* notices);

}   // namespace vulkanmenu

#endif // DARKRIDE_VULKAN_SETTING

#endif // hifi_VulkanMenuItem_h
