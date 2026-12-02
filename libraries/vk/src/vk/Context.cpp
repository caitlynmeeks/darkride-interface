//
//  libraries/vk/src/vk/Context.cpp
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#define VMA_IMPLEMENTATION
// the allocator takes its Vulkan functions from pointers we hand it (createDevice), never from linked symbols
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#include "Context.h"
#include "Loader.h"
#include "CardChoice.h"
#if defined(_WIN32)
#include "WindowsDevice.h"   // the device's answers kept outside the Context type
#endif

#include <vulkan/vulkan_beta.h>   // the portability subset's structures

// the process's own memory figures (readMemory)
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/resource.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace vkutil {

static std::string failed(const char* what, VkResult result) {
    return std::string(what) + " = " + std::to_string((int)result);
}

// Where the library's lines go (Context.h): null = stdout. One pointer, set once at start; read at every line.
static std::atomic<LogFunction> logFunction { nullptr };

void setLogFunction(LogFunction function) {
    logFunction.store(function, std::memory_order_release);
}

void logLine(const char* format, ...) {
    static const char PREFIX[] = "vk: ";
    static const size_t PREFIX_LENGTH = sizeof(PREFIX) - 1;
    char fixed[1024];
    memcpy(fixed, PREFIX, PREFIX_LENGTH);
    va_list arguments;
    va_start(arguments, format);
    va_list again;
    va_copy(again, arguments);
    const int needed = vsnprintf(fixed + PREFIX_LENGTH, sizeof(fixed) - PREFIX_LENGTH, format, arguments);
    va_end(arguments);
    std::string longer;   // only a line that does not fit the fixed buffer (a validation message can be long)
    const char* line = fixed;
    if (needed < 0) {
        memcpy(fixed + PREFIX_LENGTH, "(a line that could not be formatted)", 37);
    } else if ((size_t)needed >= sizeof(fixed) - PREFIX_LENGTH) {
        longer.resize(PREFIX_LENGTH + (size_t)needed + 1);
        memcpy(&longer[0], PREFIX, PREFIX_LENGTH);
        vsnprintf(&longer[PREFIX_LENGTH], (size_t)needed + 1, format, again);
        longer.resize(PREFIX_LENGTH + (size_t)needed);
        line = longer.c_str();
    }
    va_end(again);
    if (const LogFunction function = logFunction.load(std::memory_order_acquire)) {
        function(line);
    } else {
        fputs(line, stdout);
        fputc('\n', stdout);
        fflush(stdout);
    }
}

static std::atomic<uint32_t> validationErrorCount { 0 };
// What the calling thread is making. One for each thread: the layer reports an error on the thread whose call raised
// it, so threads that make objects at the same time never name each other's, and the layer's callback takes no lock.
// Made at a thread's first use, never at launch (the client carries this library whether or not Vulkan is chosen).
static std::string& validationLabel() {
    static thread_local std::string label;
    return label;
}

uint32_t validationErrors() {
    return validationErrorCount.load();
}

void setValidationLabel(const std::string& label) {
    validationLabel() = label;
}

static VKAPI_ATTR VkBool32 VKAPI_CALL validationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
                                                        const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        ++validationErrorCount;
        logLine("VKVALIDATION ERROR [%s] %s: %s", validationLabel().c_str(), (data && data->pMessageIdName) ? data->pMessageIdName : "",
                (data && data->pMessage) ? data->pMessage : "");
    }
    return VK_FALSE;
}

// what the start turned on (Context.h, startedInstanceNames): written on the thread that starts Vulkan, before any
// reader exists; never changed while a device lives
static std::vector<std::string> keptInstanceNames;
static std::vector<std::string> keptDeviceNames;

const std::vector<std::string>& startedInstanceNames() {
    return keptInstanceNames;
}

const std::vector<std::string>& startedDeviceNames() {
    return keptDeviceNames;
}

bool Context::createInstance(const char* name, const std::vector<const char*>& surfaceExtensions, std::string& error) {
    if (!loadVulkan(error)) {
        return false;
    }
    uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> offered(count);
    vkEnumerateInstanceExtensionProperties(nullptr, &count, offered.data());
    std::vector<const char*> extensions = surfaceExtensions;
    VkInstanceCreateInfo info { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    // the validation layer's own extension, when the layer is loaded (the runner's VALIDATE=1): its errors come to
    // validationMessage, so a run can count them and stop on one
    bool debugUtils = false;
    {
        static const char VALIDATION_LAYER[] = "VK_LAYER_KHRONOS_validation";
        // A layer's extensions are asked for by the layer's name ONLY when the library lists that layer. A loader
        // answers a name it does not know with an error; a driver opened with no loader in between (the Mac product:
        // MoltenVK itself, Loader.h) is not made to be asked for a name it does not list, and MoltenVK reads through
        // a null layer there (the first product start on the Mac, 11-21, ended by that read).
        bool layerListed = false;
        uint32_t layerCount = 0;
        if (vkEnumerateInstanceLayerProperties && vkEnumerateInstanceLayerProperties(&layerCount, nullptr) == VK_SUCCESS && layerCount > 0) {
            std::vector<VkLayerProperties> listed(layerCount);
            const VkResult listResult = vkEnumerateInstanceLayerProperties(&layerCount, listed.data());
            if (listResult == VK_SUCCESS || listResult == VK_INCOMPLETE) {
                for (uint32_t i = 0; i < layerCount && i < (uint32_t)listed.size(); ++i) {
                    layerListed = layerListed || strcmp(listed[i].layerName, VALIDATION_LAYER) == 0;
                }
            }
        }
        uint32_t layerExtensions = 0;
        if (layerListed && vkEnumerateInstanceExtensionProperties(VALIDATION_LAYER, &layerExtensions, nullptr) == VK_SUCCESS && layerExtensions > 0) {
            std::vector<VkExtensionProperties> ofLayer(layerExtensions);
            vkEnumerateInstanceExtensionProperties(VALIDATION_LAYER, &layerExtensions, ofLayer.data());
            for (const auto& e : ofLayer) {
                debugUtils = debugUtils || strcmp(e.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0;
            }
        }
        // not a switch of ours: the Vulkan loader's own variable, which the loader itself reads to turn the layer on;
        // read here only to know whether to listen for its errors
        const char* layers = getenv("VK_INSTANCE_LAYERS");
        debugUtils = debugUtils && layers && strstr(layers, VALIDATION_LAYER);
        if (debugUtils) {
            extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }
    }
    for (const auto& e : offered) {
        if (strcmp(e.extensionName, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME) == 0) {
            extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
    }
#if defined(_WIN32)
    // THE HEADSET RUNTIME'S INSTANCE NAMES (entry 67, V1; the laptop's OpenXR runtime listed them, 11-29): each is
    // turned on when the library offers it, at every Windows start, so a desktop run can enter the headset without a
    // restart. All four are core since Vulkan 1.1; the runtime asks for them BY NAME (OpenXR's rule: "enabled"), and
    // turning a promoted name on changes nothing made or drawn. No OpenXR call is made here.
    {
        static const char* const HEADSET_INSTANCE_NAMES[] = {
            "VK_KHR_external_memory_capabilities", "VK_KHR_external_fence_capabilities",
            "VK_KHR_external_semaphore_capabilities", "VK_KHR_get_physical_device_properties2",
        };
        uint32_t on = 0;
        for (const char* wanted : HEADSET_INSTANCE_NAMES) {
            bool listed = false;   // in the list already (the caller's names, ours above): never asked for twice
            for (const char* have : extensions) {
                listed = listed || strcmp(have, wanted) == 0;
            }
            for (const auto& e : offered) {
                if (strcmp(e.extensionName, wanted) == 0) {
                    if (!listed) {
                        extensions.push_back(wanted);
                    }
                    ++on;
                    break;
                }
            }
        }
        logLine("headset names (instance): %u of %u offered, on", on, (uint32_t)(sizeof(HEADSET_INSTANCE_NAMES) / sizeof(HEADSET_INSTANCE_NAMES[0])));
    }
#endif
    VkApplicationInfo app { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = name;
    app.apiVersion = VK_API_VERSION_1_2;
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = (uint32_t)extensions.size();
    info.ppEnabledExtensionNames = extensions.data();
    const VkResult result = vkCreateInstance(&info, nullptr, &instance);
    if (result != VK_SUCCESS) {
        error = failed("vkCreateInstance", result);
        return false;
    }
    keptInstanceNames.assign(extensions.begin(), extensions.end());   // what this start turned on: written once, read after
    volkLoadInstance(instance);   // the instance's functions (and the device's, through the instance, until createDevice)
    if (debugUtils) {
        const auto create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT messengerInfo { VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
        messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        messengerInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        messengerInfo.pfnUserCallback = validationMessage;
        if (!create || create(instance, &messengerInfo, nullptr, &messenger) != VK_SUCCESS) {
            messenger = VK_NULL_HANDLE;
        }
    }
    // said in both cases, so a log shows whether "0 validation errors" could have been anything else
    logLine("VKVALIDATION %s", messenger != VK_NULL_HANDLE ? "on: the validation layer's errors are counted"
            : "off: the validation layer is not loaded (VK_INSTANCE_LAYERS), so no error can be counted");
    return true;
}

#if defined(_WIN32)
// What the process's device said at its making (WindowsDevice.h says why these are not members of Context). Set in
// createDevice once the device is made, cleared in destroy before the device goes. The count is never used twice.
static std::atomic<uint64_t> windowsDevicesMade { 0 };
static std::atomic<uint64_t> windowsDeviceSerial { 0 };   // 0 = no device lives
static std::atomic<bool> windowsExternalMemory { false };
static std::atomic<bool> windowsLuidValid { false };
static std::atomic<uint32_t> windowsLuidLow { 0 };
static std::atomic<int32_t> windowsLuidHigh { 0 };

WindowsDevice windowsDevice() {
    WindowsDevice now;
    now.serial = windowsDeviceSerial.load();
    now.externalMemoryWin32 = windowsExternalMemory.load();
    now.luidValid = windowsLuidValid.load();
    now.luidLow = windowsLuidLow.load();
    now.luidHigh = windowsLuidHigh.load();
    // The count is read AGAIN: a device ended, or ended and made again, between the loads above could pair one
    // device's count with another's answers. Then nothing is answered (count 0 = no picture is taken in); the next
    // call reads the settled values.
    if (windowsDeviceSerial.load() != now.serial) {
        return WindowsDevice();
    }
    return now;
}

#endif
bool Context::createDevice(VkSurfaceKHR surface, std::string& error) {
    vkEnumeratePhysicalDevices(instance, &devicesSeen, nullptr);
    std::vector<VkPhysicalDevice> devices(devicesSeen);
    vkEnumeratePhysicalDevices(instance, &devicesSeen, devices.data());
    // each card's name, kind and the first of its queue families that draws and can present to the window; then
    // the one rule (CardChoice.h), which also reads a card asked for by name
    std::vector<CardCandidate> cards(devices.size());
    std::vector<uint32_t> cardFamily(devices.size(), 0);
    for (size_t at = 0; at < devices.size(); ++at) {
        VkPhysicalDeviceProperties candidateProperties;
        vkGetPhysicalDeviceProperties(devices[at], &candidateProperties);
        cards[at].name = candidateProperties.deviceName;
        cards[at].discrete = candidateProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        cards[at].usable = false;
        uint32_t families = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[at], &families, nullptr);
        std::vector<VkQueueFamilyProperties> queues(families);
        vkGetPhysicalDeviceQueueFamilyProperties(devices[at], &families, queues.data());
        for (uint32_t i = 0; i < families && !cards[at].usable; ++i) {
            VkBool32 presents = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(devices[at], i, surface, &presents);
            if ((queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && presents == VK_TRUE) {
                cards[at].usable = true;
                cardFamily[at] = i;
            }
        }
    }
    const int picked = pickCard(cards, askedCard());
    if (picked < 0) {
        error = askedCard().empty() ? std::string("no device can present to the window") : cardNotFound(cards, askedCard());
        return false;
    }
    physical = devices[picked];
    family = cardFamily[picked];
    vkGetPhysicalDeviceProperties(physical, &properties);
#if defined(_WIN32)
    // the card's id as Windows names a card, read as the start's probe reads it (Loader.cpp): Vulkan 1.1's call, asked
    // only of a card that says 1.1 or newer. Once, here; no id = no panel's picture is taken in (VKExternalTexture.cpp).
    // Locals: they are handed to WindowsDevice.h's values below, once the device is made.
    bool externalMemoryWin32 = false;
    bool luidValid = false;
    uint32_t luidLow = 0;
    int32_t luidHigh = 0;
    if (properties.apiVersion >= VK_API_VERSION_1_1 && vkGetPhysicalDeviceProperties2) {
        VkPhysicalDeviceIDProperties id {};
        id.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
        VkPhysicalDeviceProperties2 properties2 {};
        properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties2.pNext = &id;
        vkGetPhysicalDeviceProperties2(physical, &properties2);
        luidValid = id.deviceLUIDValid == VK_TRUE;
        if (luidValid) {
            // the eight bytes are Windows' LUID as it lies in memory: the low part, then the high part
            memcpy(&luidLow, id.deviceLUID, sizeof(luidLow));
            memcpy(&luidHigh, id.deviceLUID + sizeof(luidLow), sizeof(luidHigh));
        }
    }
#endif

    uint32_t extensionCount = 0;
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &extensionCount, nullptr);
    std::vector<VkExtensionProperties> offered(extensionCount);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &extensionCount, offered.data());
    std::vector<const char*> extensions { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    bool portability = false;
    for (const auto& e : offered) {
        // a layer over another API asks for this one when it offers it
        if (strcmp(e.extensionName, "VK_KHR_portability_subset") == 0) {
            extensions.push_back("VK_KHR_portability_subset");
            portability = true;
        }
        if (strcmp(e.extensionName, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME) == 0) {
            dynamicRendering = true;
        }
        // A read-only report of this process's share of each memory heap (readMemory), turned on wherever it is
        // offered. Nothing drawn changes with it.
        if (strcmp(e.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0) {
            extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
            memoryBudget = true;
        }
#if defined(__APPLE__)
        if (strcmp(e.extensionName, "VK_EXT_metal_objects") == 0) {
            extensions.push_back("VK_EXT_metal_objects");
            metalObjects = true;
        }
#endif
#if defined(_WIN32)
        if (strcmp(e.extensionName, "VK_KHR_external_memory_win32") == 0) {
            extensions.push_back("VK_KHR_external_memory_win32");
            externalMemoryWin32 = true;
        }
#endif
    }
#if defined(__APPLE__)
    logLine("shared surfaces (VK_EXT_metal_objects): %s", metalObjects ? "offered, on" : "not offered");
#endif
#if defined(_WIN32)
    logLine("shared textures (VK_KHR_external_memory_win32): %s; the card's id: %s", externalMemoryWin32 ? "offered, on" : "not offered",
            luidValid ? "read" : "not given");
#endif
    logLine("memory budget (VK_EXT_memory_budget): %s", memoryBudget ? "offered, on" : "not offered");
#if defined(_WIN32)
    // THE HEADSET RUNTIME'S DEVICE NAMES (entry 67, V1): as the instance's, each turned on when the card offers it.
    // Five are core since Vulkan 1.1 and asked for by name; the two _win32 names are not core. VK_KHR_swapchain and
    // VK_KHR_external_memory_win32, the runtime's other two, are in the list above already. Nothing uses them here.
    {
        static const char* const HEADSET_DEVICE_NAMES[] = {
            "VK_KHR_external_memory", "VK_KHR_external_fence", "VK_KHR_external_semaphore",
            "VK_KHR_get_memory_requirements2", "VK_KHR_dedicated_allocation",
            "VK_KHR_external_fence_win32", "VK_KHR_external_semaphore_win32",
        };
        uint32_t on = 0;
        for (const char* wanted : HEADSET_DEVICE_NAMES) {
            bool listed = false;   // in the list already (the caller's names, ours above): never asked for twice
            for (const char* have : extensions) {
                listed = listed || strcmp(have, wanted) == 0;
            }
            for (const auto& e : offered) {
                if (strcmp(e.extensionName, wanted) == 0) {
                    if (!listed) {
                        extensions.push_back(wanted);
                    }
                    ++on;
                    break;
                }
            }
        }
        logLine("headset names (device): %u of %u offered, on", on, (uint32_t)(sizeof(HEADSET_DEVICE_NAMES) / sizeof(HEADSET_DEVICE_NAMES[0])));
    }
#endif
    // Rendering without render pass objects (Vulkan 1.3's, an extension on 1.2): a target is named when drawing to it
    // begins, which is how the gpu library's batches name theirs.
    if (!dynamicRendering) {
        error = "the device has no dynamic rendering (VK_KHR_dynamic_rendering)";
        return false;
    }
    extensions.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dynamicFeatures { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR };
    dynamicFeatures.dynamicRendering = VK_TRUE;
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    queueInfo.queueFamilyIndex = family;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    VkDeviceCreateInfo info { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    info.pNext = &dynamicFeatures;
    // Such a layer also lists what the API beneath it may lack; each is turned on where it is there (shadow samplers,
    // which compare, are one: off unless asked for).
    VkPhysicalDevicePortabilitySubsetFeaturesKHR portabilityFeatures { (VkStructureType)1000163000 };   // ..._PORTABILITY_SUBSET_FEATURES_KHR, which these headers don't name
    if (portability) {
        VkPhysicalDeviceFeatures2 query { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
        query.pNext = &portabilityFeatures;
        vkGetPhysicalDeviceFeatures2(physical, &query);
        portabilityFeatures.pNext = nullptr;
        dynamicFeatures.pNext = &portabilityFeatures;
    }
    // The features the engine's shaders and pipeline states use, each turned on where the device has it (a shader that
    // names one the device lacks is refused when its module is made, which says so in the log).
    VkPhysicalDeviceFeatures offeredFeatures {};
    vkGetPhysicalDeviceFeatures(physical, &offeredFeatures);
    features = VkPhysicalDeviceFeatures {};
    features.imageCubeArray = offeredFeatures.imageCubeArray;               // reflection probes, light shadows
    features.samplerAnisotropy = offeredFeatures.samplerAnisotropy;
    features.textureCompressionBC = offeredFeatures.textureCompressionBC;   // the file textures' block formats
    features.depthClamp = offeredFeatures.depthClamp;
    features.depthBiasClamp = offeredFeatures.depthBiasClamp;
    features.fillModeNonSolid = offeredFeatures.fillModeNonSolid;           // wireframe
    features.independentBlend = offeredFeatures.independentBlend;
    features.dualSrcBlend = offeredFeatures.dualSrcBlend;
    features.multiDrawIndirect = offeredFeatures.multiDrawIndirect;
    features.drawIndirectFirstInstance = offeredFeatures.drawIndirectFirstInstance;
    features.shaderClipDistance = offeredFeatures.shaderClipDistance;
    features.sampleRateShading = offeredFeatures.sampleRateShading;
    features.textureCompressionBC = offeredFeatures.textureCompressionBC;
    features.textureCompressionETC2 = offeredFeatures.textureCompressionETC2;
    // Buffer reads and writes in shaders stay inside the bound range. On wherever the device has it; there is no
    // switch. The start's line says which, so a report can quote it.
    features.robustBufferAccess = offeredFeatures.robustBufferAccess;
    logLine("robust buffer access: %s", features.robustBufferAccess ? "ON" : "not offered");
    info.pEnabledFeatures = &features;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queueInfo;
    info.enabledExtensionCount = (uint32_t)extensions.size();
    info.ppEnabledExtensionNames = extensions.data();
    VkResult result = vkCreateDevice(physical, &info, nullptr, &device);
    if (result != VK_SUCCESS) {
        error = failed("vkCreateDevice", result);
        return false;
    }
    keptDeviceNames.assign(extensions.begin(), extensions.end());   // what this device has on: written once, read after
    volkLoadDevice(device);   // the device's functions straight from the device (one device in a process)
    // the device's answers on formats, once (Context.h, formatAnswers): 184 queries of the physical device, here and
    // nowhere later
    formatAnswers.clear();
    formatAnswers.reserve((size_t)VK_FORMAT_ASTC_12x12_SRGB_BLOCK);
    for (int format = (int)VK_FORMAT_R4G4_UNORM_PACK8; format <= (int)VK_FORMAT_ASTC_12x12_SRGB_BLOCK; ++format) {
        VkFormatProperties answer {};
        vkGetPhysicalDeviceFormatProperties(physical, (VkFormat)format, &answer);
        FormatAnswer kept;
        kept.format = (VkFormat)format;
        kept.optimalTiling = answer.optimalTilingFeatures;
        kept.buffer = answer.bufferFeatures;
        formatAnswers.push_back(kept);
    }
    vkGetDeviceQueue(device, family, 0, &queue);
    beginRendering = (PFN_vkCmdBeginRenderingKHR)vkGetDeviceProcAddr(device, "vkCmdBeginRenderingKHR");
    endRendering = (PFN_vkCmdEndRenderingKHR)vkGetDeviceProcAddr(device, "vkCmdEndRenderingKHR");
    if (!beginRendering || !endRendering) {
        error = "the device names dynamic rendering but gives no calls for it";
        return false;
    }

    VkCommandPoolCreateInfo poolInfo { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = family;
    result = vkCreateCommandPool(device, &poolInfo, nullptr, &pool);
    if (result != VK_SUCCESS) {
        error = failed("vkCreateCommandPool", result);
        return false;
    }

    VmaVulkanFunctions functions {};
    functions.vkGetPhysicalDeviceProperties = vkGetPhysicalDeviceProperties;
    functions.vkGetPhysicalDeviceMemoryProperties = vkGetPhysicalDeviceMemoryProperties;
    functions.vkAllocateMemory = vkAllocateMemory;
    functions.vkFreeMemory = vkFreeMemory;
    functions.vkMapMemory = vkMapMemory;
    functions.vkUnmapMemory = vkUnmapMemory;
    functions.vkFlushMappedMemoryRanges = vkFlushMappedMemoryRanges;
    functions.vkInvalidateMappedMemoryRanges = vkInvalidateMappedMemoryRanges;
    functions.vkBindBufferMemory = vkBindBufferMemory;
    functions.vkBindImageMemory = vkBindImageMemory;
    functions.vkGetBufferMemoryRequirements = vkGetBufferMemoryRequirements;
    functions.vkGetImageMemoryRequirements = vkGetImageMemoryRequirements;
    functions.vkCreateBuffer = vkCreateBuffer;
    functions.vkDestroyBuffer = vkDestroyBuffer;
    functions.vkCreateImage = vkCreateImage;
    functions.vkDestroyImage = vkDestroyImage;
    functions.vkCmdCopyBuffer = vkCmdCopyBuffer;
    // core since Vulkan 1.1 (the instance asks for 1.2), under the names the allocator's table gives them
    functions.vkGetBufferMemoryRequirements2KHR = vkGetBufferMemoryRequirements2;
    functions.vkGetImageMemoryRequirements2KHR = vkGetImageMemoryRequirements2;
    functions.vkBindBufferMemory2KHR = vkBindBufferMemory2;
    functions.vkBindImageMemory2KHR = vkBindImageMemory2;
    functions.vkGetPhysicalDeviceMemoryProperties2KHR = vkGetPhysicalDeviceMemoryProperties2;
    VmaAllocatorCreateInfo allocatorInfo {};
    allocatorInfo.pVulkanFunctions = &functions;
    allocatorInfo.instance = instance;
    allocatorInfo.physicalDevice = physical;
    allocatorInfo.device = device;
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_2;
    result = vmaCreateAllocator(&allocatorInfo, &allocator);
    if (result != VK_SUCCESS) {
        error = failed("vmaCreateAllocator", result);
        return false;
    }
#if defined(_WIN32)
    // At the function's SUCCESSFUL end only: a making that fails after vkCreateDevice names no device (a caller may
    // give such a start up without destroy()). This device's answers, then its number LAST: a reader that sees the
    // new number sees this device's answers.
    windowsExternalMemory.store(externalMemoryWin32);
    windowsLuidValid.store(luidValid);
    windowsLuidLow.store(luidLow);
    windowsLuidHigh.store(luidHigh);
    windowsDeviceSerial.store(++windowsDevicesMade);
#endif
    return true;
}

// Images and buffers made through the allocator and not yet freed, by kind (readHeld): counted where each is made
// and freed, a few relaxed integer adds, never at a draw.
static std::atomic<uint32_t> heldImages { 0 };
static std::atomic<uint32_t> heldKeptBuffers { 0 };
static std::atomic<uint32_t> heldStagingBuffers { 0 };
static std::atomic<uint64_t> heldImageBytes { 0 };
static std::atomic<uint64_t> heldKeptBufferBytes { 0 };
static std::atomic<uint64_t> heldStagingBufferBytes { 0 };
static std::atomic<uint64_t> heldStagingBufferPeakBytes { 0 };
static std::atomic<uint64_t> heldStagingBuffersMade { 0 };

HeldReading readHeld() {
    HeldReading held;
    held.images = heldImages.load();
    held.keptBuffers = heldKeptBuffers.load();
    held.stagingBuffers = heldStagingBuffers.load();
    held.imageBytes = heldImageBytes.load();
    held.keptBufferBytes = heldKeptBufferBytes.load();
    held.stagingBufferBytes = heldStagingBufferBytes.load();
    held.stagingBufferPeakBytes = heldStagingBufferPeakBytes.load();
    held.stagingBuffersMade = heldStagingBuffersMade.load();
    return held;
}

VkResult createImageCounted(VmaAllocator allocator, const VkImageCreateInfo* info, const VmaAllocationCreateInfo* allocationInfo,
                            VkImage* image, VmaAllocation* allocation, VmaAllocationInfo* made) {
    VmaAllocationInfo own {};
    const VkResult result = vmaCreateImage(allocator, info, allocationInfo, image, allocation, &own);
    if (result == VK_SUCCESS) {
        ++heldImages;
        heldImageBytes += own.size;
    }
    if (made) {
        *made = own;
    }
    return result;
}

void destroyImageCounted(VmaAllocator allocator, VkImage image, VmaAllocation allocation) {
    if (allocation != VK_NULL_HANDLE) {
        VmaAllocationInfo own {};
        vmaGetAllocationInfo(allocator, allocation, &own);
        --heldImages;
        heldImageBytes -= own.size;
    }
    vmaDestroyImage(allocator, image, allocation);
}

MemoryReading readMemory(const Context& context, bool withAllocator) {
    const auto start = std::chrono::steady_clock::now();
    MemoryReading reading;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX counters {};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) {
        reading.privateBytes = (uint64_t)counters.PrivateUsage;
        reading.privatePeakBytes = (uint64_t)counters.PeakPagefileUsage;
        reading.workingSetBytes = (uint64_t)counters.WorkingSetSize;
        reading.workingSetPeakBytes = (uint64_t)counters.PeakWorkingSetSize;
    }
    // the working set's private part: PROCESS_MEMORY_COUNTERS_EX2 (Windows 10 / 11 22H2 with the 2023-09 update), laid
    // out here so an older SDK's headers do; an older system refuses the size and the figure stays 0
    struct CountersEx2 {
        PROCESS_MEMORY_COUNTERS_EX ex;
        SIZE_T PrivateWorkingSetSize;
        ULONG64 SharedCommitUsage;
    };
    CountersEx2 counters2 {};
    counters2.ex.cb = sizeof(counters2);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters2), sizeof(counters2))) {
        reading.privateWorkingSetBytes = (uint64_t)counters2.PrivateWorkingSetSize;
    }
#elif defined(__APPLE__)
    task_vm_info_data_t info {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
        reading.privateBytes = (uint64_t)info.phys_footprint;
        reading.workingSetBytes = (uint64_t)info.resident_size;
        if (count >= TASK_VM_INFO_REV1_COUNT && info.ledger_phys_footprint_peak > 0) {
            reading.privatePeakBytes = (uint64_t)info.ledger_phys_footprint_peak;
        }
    }
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        reading.workingSetPeakBytes = (uint64_t)usage.ru_maxrss;   // bytes on macOS
    }
#endif
    if (context.physical != VK_NULL_HANDLE) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT };
        VkPhysicalDeviceMemoryProperties2 properties { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2 };
        if (context.memoryBudget) {
            properties.pNext = &budget;
        }
        vkGetPhysicalDeviceMemoryProperties2(context.physical, &properties);
        reading.budgetOffered = context.memoryBudget;
        reading.heapCount = properties.memoryProperties.memoryHeapCount < VK_MAX_MEMORY_HEAPS
            ? properties.memoryProperties.memoryHeapCount : VK_MAX_MEMORY_HEAPS;
        for (uint32_t heap = 0; heap < reading.heapCount; ++heap) {
            MemoryReading::Heap& out = reading.heaps[heap];
            out.size = properties.memoryProperties.memoryHeaps[heap].size;
            out.deviceLocal = (properties.memoryProperties.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
            if (context.memoryBudget) {
                out.usage = budget.heapUsage[heap];
                out.budget = budget.heapBudget[heap];
                reading.deviceLocalUsage += out.deviceLocal ? out.usage : 0;
            }
        }
    }
    if (withAllocator && context.allocator != VK_NULL_HANDLE) {
        VmaStats stats {};
        vmaCalculateStats(context.allocator, &stats);
        reading.allocatorRead = true;
        reading.allocatorUsedBytes = stats.total.usedBytes;
        reading.allocatorUnusedBytes = stats.total.unusedBytes;
        reading.allocatorAllocations = stats.total.allocationCount;
    }
    reading.held = readHeld();
    reading.readMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return reading;
}

std::string describeMemory(const MemoryReading& reading) {
    const double MB = 1048576.0;
    char text[320];
    snprintf(text, sizeof(text), "private %.1f MB (peak %.1f), working set %.1f MB (peak %.1f)", (double)reading.privateBytes / MB,
             (double)reading.privatePeakBytes / MB, (double)reading.workingSetBytes / MB, (double)reading.workingSetPeakBytes / MB);
    std::string line = text;
#if defined(_WIN32)
    // Windows: "private" above is commit (it counts memory committed and never touched); this is the touched part
    if (reading.privateWorkingSetBytes > 0) {
        snprintf(text, sizeof(text), ", working set's private part %.1f MB", (double)reading.privateWorkingSetBytes / MB);
        line += text;
    } else {
        line += ", working set's private part not given by this system";
    }
#endif
    if (!reading.budgetOffered) {
        line += ", GPU heaps: memory budget not offered";
    } else {
        for (uint32_t heap = 0; heap < reading.heapCount; ++heap) {
            snprintf(text, sizeof(text), ", GPU heap %u %s %.1f of %.1f MB", heap, reading.heaps[heap].deviceLocal ? "device-local" : "shared",
                     (double)reading.heaps[heap].usage / MB, (double)reading.heaps[heap].budget / MB);
            line += text;
        }
    }
    if (reading.allocatorRead) {
        snprintf(text, sizeof(text), ", our allocator: %.1f MB in %u images and buffers (+%.1f MB free in its blocks)",
                 (double)reading.allocatorUsedBytes / MB, reading.allocatorAllocations, (double)reading.allocatorUnusedBytes / MB);
        line += text;
        // by kind, counted where each is made and freed (the heaps' budgets are in the "GPU heap" figures above)
        const HeldReading& held = reading.held;
        snprintf(text, sizeof(text), ": images %u = %.1f MB, kept buffers %u = %.1f MB, staging buffers %u = %.1f MB (most at once"
                 " %.1f MB, %llu made so far)", held.images, (double)held.imageBytes / MB, held.keptBuffers,
                 (double)held.keptBufferBytes / MB, held.stagingBuffers, (double)held.stagingBufferBytes / MB,
                 (double)held.stagingBufferPeakBytes / MB, (unsigned long long)held.stagingBuffersMade);
        line += text;
    }
    snprintf(text, sizeof(text), "; read in %.3f ms", reading.readMs);
    return line + text;
}

const Context::FormatAnswer& Context::formatAnswer(VkFormat format) const {
    static const FormatAnswer NOTHING;
    // the list is in the formats' order (createDevice): a binary search by value
    const auto found = std::lower_bound(formatAnswers.begin(), formatAnswers.end(), format,
                                        [](const FormatAnswer& answer, VkFormat wanted) { return (int)answer.format < (int)wanted; });
    return (found != formatAnswers.end() && found->format == format) ? *found : NOTHING;
}

void Context::destroy() {
    if (device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device);
    }
    if (allocator != VK_NULL_HANDLE) {
        vmaDestroyAllocator(allocator);
    }
    if (pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device, pool, nullptr);
    }
    if (device != VK_NULL_HANDLE) {
#if defined(_WIN32)
        // the number first: from here no answer of this device is taken for a living device's
        windowsDeviceSerial.store(0);
        windowsExternalMemory.store(false);
        windowsLuidValid.store(false);
#endif
        vkDestroyDevice(device, nullptr);
        keptDeviceNames.clear();
    }
    if (messenger != VK_NULL_HANDLE) {
        const auto destroyMessenger = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT");
        if (destroyMessenger) {
            destroyMessenger(instance, messenger, nullptr);
        }
    }
    if (instance != VK_NULL_HANDLE) {
        vkDestroyInstance(instance, nullptr);
        keptInstanceNames.clear();
    }
    *this = Context();
}

VkCommandBuffer Context::beginOnce() const {
    VkCommandBufferAllocateInfo info { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    info.commandPool = pool;
    info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    info.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(device, &info, &commands) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    VkCommandBufferBeginInfo begin { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(commands, &begin);
    return commands;
}

bool Context::endOnce(VkCommandBuffer commands) const {
    bool ok = vkEndCommandBuffer(commands) == VK_SUCCESS;
    if (dry) {
        vkFreeCommandBuffers(device, pool, 1, &commands);   // recorded, never handed over
        return ok;
    }
    VkSubmitInfo submit { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    ok = ok && vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS;
    ok = ok && vkQueueWaitIdle(queue) == VK_SUCCESS;
    vkFreeCommandBuffers(device, pool, 1, &commands);
    return ok;
}

Context::OnceEnd Context::endOnceWithin(VkCommandBuffer commands, uint64_t waitNs, OnceLeft& left) const {
    left = OnceLeft();
    const bool ended = vkEndCommandBuffer(commands) == VK_SUCCESS;
    if (dry || !ended) {
        vkFreeCommandBuffers(device, pool, 1, &commands);   // recorded, never handed over
        return ended ? OnceEnd::DONE : OnceEnd::NOT_HANDED_OVER;
    }
    VkFenceCreateInfo fenceInfo { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence = VK_NULL_HANDLE;
    if (vkCreateFence(device, &fenceInfo, nullptr, &fence) != VK_SUCCESS) {
        vkFreeCommandBuffers(device, pool, 1, &commands);
        return OnceEnd::NOT_HANDED_OVER;
    }
    VkSubmitInfo submit { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    const VkResult submitted = vkQueueSubmit(queue, 1, &submit, fence);
    if (submitted == VK_ERROR_OUT_OF_HOST_MEMORY || submitted == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        // the two refusals after which the device answers for its state being as before the call: nothing is
        // pending, so both can go here
        vkDestroyFence(device, fence, nullptr);
        vkFreeCommandBuffers(device, pool, 1, &commands);
        return OnceEnd::NOT_HANDED_OVER;
    }
    const VkResult waited = submitted == VK_SUCCESS ? vkWaitForFences(device, 1, &fence, VK_TRUE, waitNs) : submitted;
    if (waited == VK_SUCCESS) {
        vkDestroyFence(device, fence, nullptr);
        vkFreeCommandBuffers(device, pool, 1, &commands);
        return OnceEnd::DONE;
    }
    // not known finished: the command buffer may be pending and the fence in use. Neither is touched again here
    left.commands = commands;
    left.fence = fence;
    return waited == VK_TIMEOUT ? OnceEnd::TIMED_OUT : OnceEnd::NOT_KNOWN;
}

bool Context::onceLeftFinished(const OnceLeft& left) const {
    return left.fence == VK_NULL_HANDLE || vkGetFenceStatus(device, left.fence) == VK_SUCCESS;
}

void Context::freeOnceLeft(OnceLeft& left) const {
    if (left.fence != VK_NULL_HANDLE) {
        vkDestroyFence(device, left.fence, nullptr);
    }
    if (left.commands != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(device, pool, 1, &left.commands);
    }
    left = OnceLeft();
}

bool createImage(const Context& context, VkFormat format, VkExtent2D extent, VkSampleCountFlagBits samples,
                 VkImageUsageFlags usage, VkImageAspectFlags aspect, Image& image) {
    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { extent.width, extent.height, 1 };
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = samples;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocation {};
    allocation.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    if (createImageCounted(context.allocator, &info, &allocation, &image.image, &image.allocation, nullptr) != VK_SUCCESS) {
        return false;
    }
    image.format = format;
    image.extent = extent;
    // an image that is only copied from and to has no view (none may be made of it)
    const VkImageUsageFlags viewed = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
        | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    if (!(usage & viewed)) {
        return true;
    }
    VkImageViewCreateInfo view { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    view.image = image.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = { aspect, 0, 1, 0, 1 };
    if (vkCreateImageView(context.device, &view, nullptr, &image.view) != VK_SUCCESS) {
        return false;
    }
    image.format = format;
    image.extent = extent;
    return true;
}

void destroyImage(const Context& context, Image& image) {
    if (image.view != VK_NULL_HANDLE) {
        vkDestroyImageView(context.device, image.view, nullptr);
    }
    if (image.image != VK_NULL_HANDLE) {
        destroyImageCounted(context.allocator, image.image, image.allocation);
    }
    image = Image();
}

bool createBuffer(const Context& context, VkDeviceSize size, VkBufferUsageFlags usage, BufferAccess access, Buffer& buffer) {
    VkBufferCreateInfo info { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo allocation {};
    // the tree's allocator is version 2.3 (2019): its usage names, not the later "auto" ones
    allocation.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    if (access == BufferAccess::CPU_WRITES) {
        allocation.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
        allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
    } else if (access == BufferAccess::CPU_READS) {
        allocation.usage = VMA_MEMORY_USAGE_GPU_TO_CPU;
        allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }
    VmaAllocationInfo made {};
    if (vmaCreateBuffer(context.allocator, &info, &allocation, &buffer.buffer, &buffer.allocation, &made) != VK_SUCCESS) {
        return false;
    }
    buffer.mapped = made.pMappedData;
    buffer.size = size;
    buffer.heldBytes = made.size;
    // a staging buffer: one the CPU writes that is only a copy's source (an upload's bytes on their way to an image)
    buffer.staging = access == BufferAccess::CPU_WRITES && (usage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT) != 0
        && (usage & ~(VkBufferUsageFlags)VK_BUFFER_USAGE_TRANSFER_SRC_BIT) == 0;
    if (buffer.staging) {
        ++heldStagingBuffers;
        ++heldStagingBuffersMade;
        const uint64_t now = (heldStagingBufferBytes += made.size);
        uint64_t peak = heldStagingBufferPeakBytes.load();
        while (now > peak && !heldStagingBufferPeakBytes.compare_exchange_weak(peak, now)) {
        }
    } else {
        ++heldKeptBuffers;
        heldKeptBufferBytes += made.size;
    }
    return true;
}

void destroyBuffer(const Context& context, Buffer& buffer) {
    if (buffer.buffer != VK_NULL_HANDLE) {
        if (buffer.staging) {
            --heldStagingBuffers;
            heldStagingBufferBytes -= buffer.heldBytes;
        } else {
            --heldKeptBuffers;
            heldKeptBufferBytes -= buffer.heldBytes;
        }
        vmaDestroyBuffer(context.allocator, buffer.buffer, buffer.allocation);
    }
    buffer = Buffer();
}

void changeLayout(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    barrier.dstAccessMask = to == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ? 0 : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = { aspect, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &barrier);
}

VkShaderModule loadShader(const Context& context, const std::string& path) {
    FILE* file = fopen(path.c_str(), "rb");
    if (!file) {
        return VK_NULL_HANDLE;
    }
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    std::vector<uint32_t> words((size_t)(size > 0 ? size : 0) / sizeof(uint32_t));
    const size_t got = words.empty() ? 0 : fread(words.data(), sizeof(uint32_t), words.size(), file);
    fclose(file);
    if (got == 0 || got != words.size()) {
        return VK_NULL_HANDLE;
    }
    VkShaderModuleCreateInfo info { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    info.codeSize = words.size() * sizeof(uint32_t);
    info.pCode = words.data();
    VkShaderModule shader = VK_NULL_HANDLE;
    return vkCreateShaderModule(context.device, &info, nullptr, &shader) == VK_SUCCESS ? shader : VK_NULL_HANDLE;
}

}
