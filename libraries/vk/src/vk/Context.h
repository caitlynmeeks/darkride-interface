//
//  libraries/vk/src/vk/Context.h
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  Darkride's own small Vulkan helper (the lab's first cut; team/rendering/VULKAN-BENCH-M1.md): the instance, a device
//  chosen on purpose, one queue, a command pool, the memory allocator, and the few objects every user needs (images,
//  buffers, shader modules, layout changes). No Qt in here: a window's surface comes in from outside.
//
#pragma once

// every Vulkan function is a pointer in volk's table (VK_NO_PROTOTYPES): null until vkutil::loadVulkan (Loader.h)
#include <volk.h>
// the allocator's header (2.3.0) is not ours to tidy: its warnings are left out here, ours stay on
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-copy"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wunused-variable"
#endif
#include <vk_mem_alloc.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include <string>
#include <vector>

namespace vkutil {

struct Context {
    VkInstance instance { VK_NULL_HANDLE };
    VkPhysicalDevice physical { VK_NULL_HANDLE };
    VkPhysicalDeviceProperties properties {};
    VkDevice device { VK_NULL_HANDLE };
    uint32_t family { 0 };
    VkQueue queue { VK_NULL_HANDLE };
    VkCommandPool pool { VK_NULL_HANDLE };
    VmaAllocator allocator { VK_NULL_HANDLE };
    uint32_t devicesSeen { 0 };
    VkPhysicalDeviceFeatures features {};   // the ones turned on: those the engine's shaders and states use, where the device has them
    bool dynamicRendering { false };   // the device draws to targets named at draw time (required)
    // an extension's calls are asked of the device by name; the loader doesn't export them
    PFN_vkCmdBeginRenderingKHR beginRendering { nullptr };
    PFN_vkCmdEndRenderingKHR endRendering { nullptr };
    // set when Khronos' validation layer is loaded (the Vulkan loader's own VK_INSTANCE_LAYERS): its errors are counted (validationErrors)
    VkDebugUtilsMessengerEXT messenger { VK_NULL_HANDLE };
    // A "dry" context makes objects (shader modules, pipelines, images, buffers) and records commands, but hands the
    // GPU nothing: endOnce drops its commands. For checking, with the validation layer, everything a frame makes
    // before any of it is run on a driver that may not survive a fault (the laptop's lost device, 11-13).
    bool dry { false };

    // loads the Vulkan library when that hasn't been done (Loader.h), then
    // the instance with the surface extensions the platform names; a layer over another API (the Mac's) is listed too
    bool createInstance(const char* name, const std::vector<const char*>& surfaceExtensions, std::string& error);
    // the device: a discrete GPU before an integrated one, and only one whose graphics queue can present to the surface
    bool createDevice(VkSurfaceKHR surface, std::string& error);
    void destroy();

    // a command buffer for one piece of set-up work, submitted and waited for
    VkCommandBuffer beginOnce() const;
    bool endOnce(VkCommandBuffer commands) const;
};

struct Image {
    VkImage image { VK_NULL_HANDLE };
    VmaAllocation allocation { VK_NULL_HANDLE };
    VkImageView view { VK_NULL_HANDLE };
    VkFormat format { VK_FORMAT_UNDEFINED };
    VkExtent2D extent { 0, 0 };
};
bool createImage(const Context& context, VkFormat format, VkExtent2D extent, VkSampleCountFlagBits samples,
                 VkImageUsageFlags usage, VkImageAspectFlags aspect, Image& image);
void destroyImage(const Context& context, Image& image);

struct Buffer {
    VkBuffer buffer { VK_NULL_HANDLE };
    VmaAllocation allocation { VK_NULL_HANDLE };
    void* mapped { nullptr };   // set for a buffer the CPU reads or writes
    VkDeviceSize size { 0 };
};
enum class BufferAccess { GPU_ONLY, CPU_WRITES, CPU_READS };
bool createBuffer(const Context& context, VkDeviceSize size, VkBufferUsageFlags usage, BufferAccess access, Buffer& buffer);
void destroyBuffer(const Context& context, Buffer& buffer);

// How many errors the validation layer has reported in this process (zero when the layer isn't loaded). Each is
// printed as "VKVALIDATION ERROR [<label>] ..." where the label is what was being made (setValidationLabel).
uint32_t validationErrors();
void setValidationLabel(const std::string& label);

// an image's layout change, with the widest waits: correct everywhere, to be narrowed where a measurement asks
void changeLayout(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to);

// a SPIR-V file as a shader module (null when it can't be read)
VkShaderModule loadShader(const Context& context, const std::string& path);

}
