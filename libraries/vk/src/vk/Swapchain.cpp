//
//  libraries/vk/src/vk/Swapchain.cpp
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "Swapchain.h"

#include <algorithm>

namespace vkutil {

VkPresentModeKHR choosePresentMode(const std::vector<VkPresentModeKHR>& offered, bool unthrottled, UnsyncedOrder order) {
    if (!unthrottled) {
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    bool immediate = false;
    bool mailbox = false;
    for (VkPresentModeKHR mode : offered) {
        immediate = immediate || mode == VK_PRESENT_MODE_IMMEDIATE_KHR;
        mailbox = mailbox || mode == VK_PRESENT_MODE_MAILBOX_KHR;
    }
    const VkPresentModeKHR first = order == UnsyncedOrder::MailboxFirst ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR;
    const VkPresentModeKHR second = order == UnsyncedOrder::MailboxFirst ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_MAILBOX_KHR;
    const bool hasFirst = order == UnsyncedOrder::MailboxFirst ? mailbox : immediate;
    const bool hasSecond = order == UnsyncedOrder::MailboxFirst ? immediate : mailbox;
    return hasFirst ? first : (hasSecond ? second : VK_PRESENT_MODE_FIFO_KHR);
}

bool Swapchain::create(const Context& context, VkSurfaceKHR surface, VkExtent2D fallbackExtent, bool unthrottled, std::string& error) {
    VkSurfaceCapabilitiesKHR capabilities;
    VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context.physical, surface, &capabilities);
    if (result != VK_SUCCESS) {
        error = "vkGetPhysicalDeviceSurfaceCapabilitiesKHR = " + std::to_string((int)result);
        return false;
    }
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(context.physical, surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(context.physical, surface, &count, formats.data());
    if (formats.empty()) {
        error = "the surface offers no format";
        return false;
    }
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (unthrottled) {
        // a list that cannot be read is an empty list: FIFO, which every device has
        std::vector<VkPresentModeKHR> modes;
        uint32_t modeCount = 0;
        if (vkGetPhysicalDeviceSurfacePresentModesKHR(context.physical, surface, &modeCount, nullptr) == VK_SUCCESS && modeCount > 0) {
            modes.resize(modeCount);
            const VkResult listed = vkGetPhysicalDeviceSurfacePresentModesKHR(context.physical, surface, &modeCount, modes.data());
            modes.resize((listed == VK_SUCCESS || listed == VK_INCOMPLETE) ? modeCount : 0);
        }
        mode = choosePresentMode(modes, true, unsyncedOrder);
    }
    const uint32_t wanted = (mode == VK_PRESENT_MODE_MAILBOX_KHR && wantedImagesWithMailbox != 0) ? wantedImagesWithMailbox : wantedImages;
    VkSwapchainCreateInfoKHR info { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    info.surface = surface;
    info.minImageCount = std::max(capabilities.minImageCount, wanted);
    if (capabilities.maxImageCount != 0) {
        info.minImageCount = std::min(info.minImageCount, capabilities.maxImageCount);
    }
    VkSurfaceFormatKHR chosen = formats[0];
    if (preferSrgb) {
        for (const VkSurfaceFormatKHR& offered : formats) {
            if ((offered.format == VK_FORMAT_B8G8R8A8_SRGB || offered.format == VK_FORMAT_R8G8B8A8_SRGB)
                && offered.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen = offered;
                break;
            }
        }
    }
    info.imageFormat = chosen.format;
    info.imageColorSpace = chosen.colorSpace;
    info.imageExtent = capabilities.currentExtent.width != 0xFFFFFFFFu ? capabilities.currentExtent : fallbackExtent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = capabilities.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    result = vkCreateSwapchainKHR(context.device, &info, nullptr, &swapchain);
    if (result != VK_SUCCESS) {
        error = "vkCreateSwapchainKHR = " + std::to_string((int)result);
        return false;
    }
    vkGetSwapchainImagesKHR(context.device, swapchain, &count, nullptr);
    images.resize(count);
    vkGetSwapchainImagesKHR(context.device, swapchain, &count, images.data());
    format = info.imageFormat;
    extent = info.imageExtent;
    presentMode = mode;
    return true;
}

void Swapchain::destroy(const Context& context) {
    if (swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(context.device, swapchain, nullptr);
    }
    // what was asked of the swapchain outlives it: the next create (a resize) asks the same
    const bool keepPreference = preferSrgb;
    const uint32_t keepImages = wantedImages;
    const uint32_t keepImagesWithMailbox = wantedImagesWithMailbox;
    const UnsyncedOrder keepOrder = unsyncedOrder;
    *this = Swapchain();
    preferSrgb = keepPreference;
    wantedImages = keepImages;
    wantedImagesWithMailbox = keepImagesWithMailbox;
    unsyncedOrder = keepOrder;
}

}
