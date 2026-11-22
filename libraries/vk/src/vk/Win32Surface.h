//
//  libraries/vk/src/vk/Win32Surface.h
//
//  Created by rendering (Darkride) on 2026-11-13.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  Windows' window surface, from the window's own handle (it doesn't depend on Qt's Vulkan support).
//  written on the Mac; built and run on the Windows laptop since 11-18, both graphics cards.
//
#pragma once

#include "Context.h"

namespace vkutil {

// the instance extensions a Windows window surface needs
std::vector<const char*> win32SurfaceExtensions();

// hwnd is the window's HWND (a QWindow's winId())
VkSurfaceKHR createWin32Surface(VkInstance instance, void* hwnd, std::string& error);

}
