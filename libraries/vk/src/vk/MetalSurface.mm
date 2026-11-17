//
//  libraries/vk/src/vk/MetalSurface.mm
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

#include "MetalSurface.h"

namespace vkutil {

std::vector<const char*> metalSurfaceExtensions() {
    return { VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_METAL_SURFACE_EXTENSION_NAME };
}

VkSurfaceKHR createMetalSurface(VkInstance instance, void* nsView, int width, int height, double scale, std::string& error) {
    NSView* view = (__bridge NSView*)nsView;
    if (!view) {
        error = "no view";
        return VK_NULL_HANDLE;
    }
    view.wantsLayer = YES;
    CAMetalLayer* layer = [CAMetalLayer layer];
    layer.frame = view.bounds;
    layer.contentsScale = scale;
    layer.drawableSize = CGSizeMake(width * scale, height * scale);
    layer.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
    [view.layer addSublayer:layer];   // the view's layer keeps it
    VkMetalSurfaceCreateInfoEXT info { VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT };
    info.pLayer = layer;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const VkResult result = vkCreateMetalSurfaceEXT(instance, &info, nullptr, &surface);
    if (result != VK_SUCCESS) {
        error = "vkCreateMetalSurfaceEXT = " + std::to_string((int)result);
        return VK_NULL_HANDLE;
    }
    return surface;
}

}
