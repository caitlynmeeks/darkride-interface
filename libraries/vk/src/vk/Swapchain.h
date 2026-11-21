//
//  libraries/vk/src/vk/Swapchain.h
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#pragma once

#include "Context.h"

namespace vkutil {

struct Swapchain {
    VkSwapchainKHR swapchain { VK_NULL_HANDLE };
    VkFormat format { VK_FORMAT_UNDEFINED };
    VkExtent2D extent { 0, 0 };
    std::vector<VkImage> images;
    // the present mode the swapchain was made with (what the surface gave, not what was asked), so whoever made it
    // can say it in the log
    VkPresentModeKHR presentMode { VK_PRESENT_MODE_FIFO_KHR };
    // set before create: the image count asked for, never under the surface's minimum nor over its maximum (3 leaves
    // one image free under FIFO while one is shown and one waits)
    uint32_t wantedImages { 2 };
    // set before create: an sRGB format is taken when the surface offers one, so a copy from an sRGB target keeps
    // the texels as they are stored. Off: the surface's first format, as before.
    bool preferSrgb { false };

    // fallbackExtent is used where the surface leaves the size to us; unthrottled asks for a present mode that
    // doesn't wait for the display (for a bench), falling back to the one every device has
    bool create(const Context& context, VkSurfaceKHR surface, VkExtent2D fallbackExtent, bool unthrottled, std::string& error);
    void destroy(const Context& context);
};

}
