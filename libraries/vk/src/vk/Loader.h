//
//  libraries/vk/src/vk/Loader.h
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  The system's Vulkan library, opened at run time by our own call and only when Vulkan is asked for. Nothing in the
//  client links it: every Vulkan function is a pointer (volk's table, VK_NO_PROTOTYPES) that is null until
//  loadVulkan() has filled it. With OpenGL selected loadVulkan() is never called, so no Vulkan library is mapped.
//
//  Where the library is looked for (security's rules, team/security/reviews/vulkan-step-c.md):
//    Windows  vulkan-1.dll from the system directory only (never the app's folder, the current folder or PATH)
//    Linux    libvulkan.so.1 by the system's search path; not bundled
//    Mac      one absolute path inside the app bundle (Contents/Frameworks/libvulkan.1.dylib); nothing outside it
//
#pragma once

#include <volk.h>

#include <string>
#include <vector>

namespace vkutil {

// Opens the library and fills the loader-level functions. The first call does the work; later calls give its answer.
// False with a reason when there is no library (or it is not a Vulkan loader).
bool loadVulkan(std::string& error);

// What a probe found. No device is created and no window is touched.
struct ProbeResult {
    bool library { false };            // the Vulkan library was found and opened
    bool instance { false };           // an instance could be made
    std::string error;                 // why not, when either is false
    std::string gpuName;               // the GPU the plan's rule picks (a discrete one before an integrated one)
    std::string driverVersion;         // its driver's version number as the driver packs it, and its Vulkan version
    uint32_t gpusSeen { 0 };
    std::vector<std::string> layers;   // the layers the loader knows on this machine, by name (overlays are among them)
};

// Loads the library, makes an instance, reads the GPUs and the layers' names, destroys the instance.
ProbeResult probeVulkan(const char* applicationName);

}
