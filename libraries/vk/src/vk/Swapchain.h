//
//  libraries/vk/src/vk/Swapchain.h
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#pragma once

#include "Context.h"

namespace vkutil {

// Which present mode that does not wait for the display is taken first, of those the surface offers.
//   ImmediateFirst: IMMEDIATE, else MAILBOX, else FIFO. As the helper always chose (the tools, the bench, the Mac).
//   MailboxFirst:   MAILBOX, else IMMEDIATE, else FIFO. MAILBOX shows whole pictures only (the newest one at each
//                   refresh); IMMEDIATE can show a picture split across a refresh ("can tear").
// FIFO (every device has it) waits for the display inside the present call.
enum class UnsyncedOrder { ImmediateFirst, MailboxFirst };

// The mode a swapchain is made with, from what the surface offers. unthrottled false = FIFO whatever is offered.
// A plain function, so the order has unit rows (tests/gpu-vk); Swapchain::create is its one caller.
VkPresentModeKHR choosePresentMode(const std::vector<VkPresentModeKHR>& offered, bool unthrottled, UnsyncedOrder order);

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
    // set before create: the image count asked for when the mode got is MAILBOX (0 = wantedImages whatever the
    // mode). MAILBOX wants one more than the others: one shown, one waiting to be shown, one to draw into.
    uint32_t wantedImagesWithMailbox { 0 };
    // set before create: see UnsyncedOrder. Read only when create is asked for an unthrottled mode.
    UnsyncedOrder unsyncedOrder { UnsyncedOrder::ImmediateFirst };
    // set before create: an sRGB format is taken when the surface offers one, so a copy from an sRGB target keeps
    // the texels as they are stored. Off: the surface's first format, as before.
    bool preferSrgb { false };

    // fallbackExtent is used where the surface leaves the size to us; unthrottled asks for a present mode that
    // doesn't wait for the display (for a bench), falling back to the one every device has
    bool create(const Context& context, VkSurfaceKHR surface, VkExtent2D fallbackExtent, bool unthrottled, std::string& error);
    void destroy(const Context& context);
};

}
