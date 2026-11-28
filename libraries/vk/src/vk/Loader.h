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
//    Mac      one absolute path inside the app bundle, nothing outside it: Contents/Frameworks/libMoltenVK.dylib,
//             the one driver itself, with no loader in between (so no driver file and no layer is searched for).
//             The test shape (DARKRIDE_VULKAN_SDK_LOADER, team machines only) opens Contents/Frameworks/
//             libvulkan.1.dylib, the Vulkan SDK's loader, in its place.
//  On every platform the library is opened only after the VK_ and MVK_ variables were removed (Environment.h).
//
#pragma once

#include <volk.h>

#include <string>
#include <vector>

namespace vkutil {

// The Mac's library file inside the app's Frameworks folder: "libMoltenVK.dylib", or "libvulkan.1.dylib" in the test
// shape. A fixed string either way (the same on every platform, so a test can read it anywhere).
const char* macLibraryName();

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
    // The Mac only: the picked GPU offers VK_EXT_metal_objects, which the panels' shared surfaces need when the view
    // is drawn with Vulkan (Context.h). Read from the picked card's own extension list; no device is made. Elsewhere,
    // and with no GPU picked, it stays true: nothing there depends on it.
    bool panelsExtension { true };
#if defined(_WIN32)
    // Windows only (master plan entry 63): the picked GPU's id as Windows names a graphics card
    // (VkPhysicalDeviceIDProperties' deviceLUID: the low part, unsigned, then the high part, signed), read from the
    // picked card with vkGetPhysicalDeviceProperties2; no device is made. Not valid = the panels cannot be drawn
    // (their card is named by this id and by nothing else). On Windows panelsExtension above means: the picked GPU
    // offers VK_KHR_external_memory_win32 (the shared Direct3D textures are taken in through it) AND this id is valid.
    bool luidValid { false };
    uint32_t luidLow { 0 };
    int32_t luidHigh { 0 };
#endif
};

// Loads the library, makes an instance, reads the GPUs and the layers' names, destroys the instance.
ProbeResult probeVulkan(const char* applicationName);

}
