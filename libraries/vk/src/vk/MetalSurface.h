//
//  libraries/vk/src/vk/MetalSurface.h
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  The Mac's window surface. The Mac's Qt 6.11.3 is built without its Vulkan support, so the surface is made here from
//  a Metal layer of our own laid over the window's view (it doesn't depend on what Qt has made for the view).
//
#pragma once

#include "Context.h"

namespace vkutil {

// the instance extensions a Mac window surface needs
std::vector<const char*> metalSurfaceExtensions();

// nsView is the window's NSView* (a QWindow's winId()); width and height in points, scale the window's pixel ratio.
// The layer made lives as long as the view.
VkSurfaceKHR createMetalSurface(VkInstance instance, void* nsView, int width, int height, double scale, std::string& error);

}
