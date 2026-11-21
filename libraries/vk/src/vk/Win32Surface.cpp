//
//  libraries/vk/src/vk/Win32Surface.cpp
//
//  Created by rendering (Darkride) on 2026-11-13.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  written on the Mac; built and run on the Windows laptop since 11-18, both graphics cards.
//
#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "Win32Surface.h"

namespace vkutil {

std::vector<const char*> win32SurfaceExtensions() {
    return { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME };
}

VkSurfaceKHR createWin32Surface(VkInstance instance, void* hwnd, std::string& error) {
    VkWin32SurfaceCreateInfoKHR info { VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
    info.hinstance = GetModuleHandle(nullptr);
    info.hwnd = (HWND)hwnd;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const VkResult result = vkCreateWin32SurfaceKHR(instance, &info, nullptr, &surface);
    if (result != VK_SUCCESS) {
        error = "vkCreateWin32SurfaceKHR = " + std::to_string((int)result);
        return VK_NULL_HANDLE;
    }
    return surface;
}

}

#endif
