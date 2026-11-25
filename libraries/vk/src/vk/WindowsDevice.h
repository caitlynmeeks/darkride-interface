//
//  libraries/vk/src/vk/WindowsDevice.h
//
//  Created by rendering (Darkride) on 2026-11-25.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  Windows only (master plan entry 63): what the process's Vulkan device said when it was made, for the code that
//  takes a panel's shared Direct3D 11 texture in as an image (libraries/gpu-vk VKExternalTexture.cpp).
//
//  Kept OUTSIDE vkutil::Context on purpose. The display path holds a Context by value and reads its members every
//  frame, so a member added to that type moves the ones after it and changes that code's compiled form. These values
//  live in Context.cpp instead: set by Context::createDevice, cleared by Context::destroy, read through the one
//  function below. No type in Context.h changes.
//
//  ONE device lives in a process at a time (Context::createDevice has one caller, the display plugin). A second
//  device alive beside the first would overwrite these values; nothing makes one.
//
#pragma once

#if defined(_WIN32)

#include <cstdint>

namespace vkutil {

struct WindowsDevice {
    // Which device, by COUNT: 1 for the first device this process made, 2 for the next, never used twice. 0 while no
    // device lives. An answer a device gave is kept with this number, not with the device's handle: a handle's value
    // can come back for another device (after a lost device, on the other card), a count cannot.
    uint64_t serial { 0 };
    // VK_KHR_external_memory_win32 was offered by the device and turned on
    bool externalMemoryWin32 { false };
    // the card's id as Windows names a card (its LUID: the low part, then the high part), read once at the device's
    // making; not valid = no panel's picture is taken in
    bool luidValid { false };
    uint32_t luidLow { 0 };
    int32_t luidHigh { 0 };
};

// Any thread; no lock, no wait (six loads: the count is read before and after the four answers, and when the two
// readings differ, a device having ended or been made in between, the answer is "no device": count 0).
WindowsDevice windowsDevice();

}  // namespace vkutil

#endif
