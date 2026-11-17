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

    // fallbackExtent is used where the surface leaves the size to us; unthrottled asks for a present mode that
    // doesn't wait for the display (for a bench), falling back to the one every device has
    bool create(const Context& context, VkSurfaceKHR surface, VkExtent2D fallbackExtent, bool unthrottled, std::string& error);
    void destroy(const Context& context);
};

}
