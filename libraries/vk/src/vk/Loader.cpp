//
//  libraries/vk/src/vk/Loader.cpp
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  See Loader.h. The library is opened by OUR call and volk only fills its table from that handle
//  (volkInitializeCustom). volk's own open, which tries leaf names, is never called.
//
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <climits>
#include <cstdlib>
#endif

#include "Loader.h"
#include "Context.h"
#include "Environment.h"
#include "CardChoice.h"

#ifndef DARKRIDE_VULKAN_SDK_LOADER
#error "DARKRIDE_VULKAN_SDK_LOADER is defined as 0 or 1 by libraries/vk/CMakeLists.txt"
#endif

#include <cstring>
#include <mutex>

namespace vkutil {

const char* macLibraryName() {
#if DARKRIDE_VULKAN_SDK_LOADER
    return "libvulkan.1.dylib";   // the test shape: the Vulkan SDK's loader, which reads the VK_ variables
#else
    return "libMoltenVK.dylib";   // the product: the one driver itself; no loader, so no driver file and no layer
#endif
}

namespace {

// the loader's entry point from the library our own call opened; null with a reason when there is none
PFN_vkGetInstanceProcAddr openVulkanLibrary(std::string& error) {
    // FAIL CLOSED (Environment.h): no library is opened by a process that still holds a VK_ or MVK_ variable
    if (!vulkanEnvironmentCleared()) {
        error = "no Vulkan library (the start did not clear the VK_ variables)";
        return nullptr;
    }
#if defined(_WIN32)
    const HMODULE module = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) {
        error = "no Vulkan library (vulkan-1.dll is not in the system directory)";
        return nullptr;
    }
    const auto entry = (PFN_vkGetInstanceProcAddr)(void*)GetProcAddress(module, "vkGetInstanceProcAddr");
#elif defined(__APPLE__)
    // <the app>/Contents/MacOS/<executable> -> <the app>/Contents/Frameworks/<the library>, by absolute path
    char executable[PATH_MAX];
    uint32_t size = sizeof(executable);
    char resolved[PATH_MAX];
    if (_NSGetExecutablePath(executable, &size) != 0 || !realpath(executable, resolved)) {
        error = "no Vulkan library (the app's own path can't be read)";
        return nullptr;
    }
    std::string path = resolved;
    const size_t slash = path.rfind('/');
    path = path.substr(0, slash == std::string::npos ? 0 : slash) + "/../Frameworks/" + macLibraryName();
    if (!realpath(path.c_str(), resolved)) {
        error = "no Vulkan library (none in the app)";
        return nullptr;
    }
    void* const module = dlopen(resolved, RTLD_NOW | RTLD_LOCAL);
    if (!module) {
        error = "no Vulkan library (the app's own could not be opened)";
        return nullptr;
    }
    const auto entry = (PFN_vkGetInstanceProcAddr)dlsym(module, "vkGetInstanceProcAddr");
#else
    void* const module = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!module) {
        error = "no Vulkan library (libvulkan.so.1 is not installed)";
        return nullptr;
    }
    const auto entry = (PFN_vkGetInstanceProcAddr)dlsym(module, "vkGetInstanceProcAddr");
#endif
    if (!entry) {
        error = "no Vulkan library (the one found has no vkGetInstanceProcAddr)";
    }
    return entry;   // the library stays open for the life of the process
}

struct Loaded {
    std::once_flag once;
    bool ok { false };
    std::string error;
};

Loaded& loaded() {
    static Loaded state;   // made at the first call, never at launch
    return state;
}

}   // namespace

bool loadVulkan(std::string& error) {
    Loaded& state = loaded();
    std::call_once(state.once, [&state] {
        const PFN_vkGetInstanceProcAddr entry = openVulkanLibrary(state.error);
        if (entry) {
            volkInitializeCustom(entry);
            state.ok = vkCreateInstance != nullptr && vkEnumerateInstanceExtensionProperties != nullptr;
            if (!state.ok) {
                state.error = "no Vulkan library (the one found has no vkCreateInstance)";
            }
        }
    });
    if (!state.ok) {
        error = state.error;
    }
    return state.ok;
}

ProbeResult probeVulkan(const char* applicationName) {
    ProbeResult result;
    result.library = loadVulkan(result.error);
    if (!result.library) {
        return result;
    }
    uint32_t layerCount = 0;
    if (vkEnumerateInstanceLayerProperties && vkEnumerateInstanceLayerProperties(&layerCount, nullptr) == VK_SUCCESS && layerCount > 0) {
        std::vector<VkLayerProperties> layers(layerCount);
        if (vkEnumerateInstanceLayerProperties(&layerCount, layers.data()) == VK_SUCCESS) {
            for (uint32_t i = 0; i < layerCount; ++i) {
                result.layers.emplace_back(layers[i].layerName);
            }
        }
    }
    Context context;
    result.instance = context.createInstance(applicationName, {}, result.error);
    if (!result.instance) {
        return result;
    }
    vkEnumeratePhysicalDevices(context.instance, &result.gpusSeen, nullptr);
    std::vector<VkPhysicalDevice> devices(result.gpusSeen);
    vkEnumeratePhysicalDevices(context.instance, &result.gpusSeen, devices.data());
    // every card's name and kind, then the one rule (CardChoice.h), which also reads a card asked for by name
    std::vector<VkPhysicalDeviceProperties> seen(result.gpusSeen);
    std::vector<CardCandidate> cards(result.gpusSeen);
    for (uint32_t i = 0; i < result.gpusSeen; ++i) {
        vkGetPhysicalDeviceProperties(devices[i], &seen[i]);
        cards[i].name = seen[i].deviceName;
        cards[i].discrete = seen[i].deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    }
    const int picked = pickCard(cards, askedCard());
    if (picked >= 0) {
        const VkPhysicalDeviceProperties& properties = seen[picked];
        result.gpuName = properties.deviceName;
        result.driverVersion = std::to_string(properties.driverVersion) + ", Vulkan "
            + std::to_string(VK_VERSION_MAJOR(properties.apiVersion)) + "." + std::to_string(VK_VERSION_MINOR(properties.apiVersion))
            + "." + std::to_string(VK_VERSION_PATCH(properties.apiVersion));
#if defined(__APPLE__)
        // the panels' extension, on the picked card (a list that cannot be read is "not offered")
        result.panelsExtension = false;
        uint32_t extensionCount = 0;
        if (vkEnumerateDeviceExtensionProperties(devices[picked], nullptr, &extensionCount, nullptr) == VK_SUCCESS && extensionCount > 0) {
            std::vector<VkExtensionProperties> extensions(extensionCount);
            if (vkEnumerateDeviceExtensionProperties(devices[picked], nullptr, &extensionCount, extensions.data()) == VK_SUCCESS) {
                for (uint32_t i = 0; i < extensionCount; ++i) {
                    if (strcmp(extensions[i].extensionName, "VK_EXT_metal_objects") == 0) {
                        result.panelsExtension = true;
                    }
                }
            }
        }
#elif defined(_WIN32)
        // Windows (entry 63): the picked card's id as Windows names a card, and the extension the panels' shared
        // Direct3D textures are taken in through. A card that cannot give its id, or a list that cannot be read,
        // is "the panels cannot be drawn". The id call is Vulkan 1.1's: asked only of a card that says 1.1 or newer.
        result.panelsExtension = false;
        if (properties.apiVersion >= VK_API_VERSION_1_1 && vkGetPhysicalDeviceProperties2) {
            VkPhysicalDeviceIDProperties id {};
            id.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
            VkPhysicalDeviceProperties2 properties2 {};
            properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            properties2.pNext = &id;
            vkGetPhysicalDeviceProperties2(devices[picked], &properties2);
            result.luidValid = id.deviceLUIDValid == VK_TRUE;
            if (result.luidValid) {
                // the eight bytes are Windows' LUID as it lies in memory: the low part, then the high part
                memcpy(&result.luidLow, id.deviceLUID, sizeof(result.luidLow));
                memcpy(&result.luidHigh, id.deviceLUID + sizeof(result.luidLow), sizeof(result.luidHigh));
            }
        }
        uint32_t extensionCount = 0;
        if (result.luidValid && vkEnumerateDeviceExtensionProperties(devices[picked], nullptr, &extensionCount, nullptr) == VK_SUCCESS &&
            extensionCount > 0) {
            std::vector<VkExtensionProperties> extensions(extensionCount);
            if (vkEnumerateDeviceExtensionProperties(devices[picked], nullptr, &extensionCount, extensions.data()) == VK_SUCCESS) {
                for (uint32_t i = 0; i < extensionCount; ++i) {
                    if (strcmp(extensions[i].extensionName, "VK_KHR_external_memory_win32") == 0) {
                        result.panelsExtension = true;
                    }
                }
            }
        }
#endif
    } else if (cards.empty()) {
        result.error = "the Vulkan library lists no GPU";
    } else {
        result.error = cardNotFound(cards, askedCard());   // only a card asked for by name can leave a list unpicked
    }
    context.destroy();
    return result;
}

}
