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

// The library's own log lines (it has no Qt). Every line it writes goes through logLine, which puts "vk: " before it
// and hands it, without a line end, to the function set here; with none set (the default, as the tools run) the line
// goes to stdout and is flushed. The app sets one function at start, before any Vulkan call, so the lines reach its
// log file. The function may be called from any thread that makes Vulkan objects, and from inside the validation
// layer's callback: it must not call Vulkan.
using LogFunction = void (*)(const char* line);
void setLogFunction(LogFunction function);
#if defined(__GNUC__) || defined(__clang__)
void logLine(const char* format, ...) __attribute__((format(printf, 1, 2)));
#else
void logLine(const char* format, ...);
#endif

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
    // VK_EXT_memory_budget is turned on where the device offers it. It changes nothing drawn: it lets readMemory ask
    // how much of each memory heap this process uses.
    bool memoryBudget { false };
#if defined(__APPLE__)
    // The Mac: VK_EXT_metal_objects is turned on where the device offers it. A panel's shared surface is taken in as
    // an image through it (libraries/gpu-vk VKExternalTexture.cpp); nothing else uses it and nothing drawn changes.
    // (Only Qt 6 builds compile this library on the Mac: no Qt 5 build has the Vulkan backend on.)
    bool metalObjects { false };
#endif
    // an extension's calls are asked of the device by name; the loader doesn't export them
    PFN_vkCmdBeginRenderingKHR beginRendering { nullptr };
    PFN_vkCmdEndRenderingKHR endRendering { nullptr };
    // set when Khronos' validation layer is loaded (the Vulkan loader's own VK_INSTANCE_LAYERS): its errors are counted (validationErrors)
    VkDebugUtilsMessengerEXT messenger { VK_NULL_HANDLE };
    // A "dry" context makes objects (shader modules, pipelines, images, buffers) and records commands, but hands the
    // GPU nothing: endOnce drops its commands. For checking, with the validation layer, everything a frame makes
    // before any of it is run on a driver that may not survive a fault (the laptop's lost device, 11-13).
    bool dry { false };
    // What the device says each format can be used for, asked ONCE, in createDevice, for every format of Vulkan's
    // core list (the 184 from R4G4_UNORM_PACK8 to ASTC_12x12_SRGB_BLOCK): after the start nothing asks the device
    // about a format, so no frame holds such a query. An answer is FOUND by the format's value (a search of this
    // list, which is in the formats' order); a format's number is never used as an index. A format that is not in
    // the list (an extension's) reads as "nothing": no texture and no vertex input is made with it.
    struct FormatAnswer {
        VkFormat format { VK_FORMAT_UNDEFINED };
        VkFormatFeatureFlags optimalTiling { 0 };   // as an image
        VkFormatFeatureFlags buffer { 0 };          // as a buffer's contents (VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)
    };
    std::vector<FormatAnswer> formatAnswers;
    const FormatAnswer& formatAnswer(VkFormat format) const;

    // loads the Vulkan library when that hasn't been done (Loader.h), then
    // the instance with the surface extensions the platform names; a layer over another API (the Mac's) is listed too
    bool createInstance(const char* name, const std::vector<const char*>& surfaceExtensions, std::string& error);
    // the device: a discrete GPU before an integrated one, and only one whose graphics queue can present to the surface
    bool createDevice(VkSurfaceKHR surface, std::string& error);
    void destroy();

    // a command buffer for one piece of set-up work, submitted and waited for
    VkCommandBuffer beginOnce() const;
    bool endOnce(VkCommandBuffer commands) const;

    // endOnce WITH A BOUND ON ITS WAIT, for work whose caller must not wait without end (a picture's read-back on
    // the thread that presents). The commands get a fence of their own and the wait is for that fence, at most
    // waitNs: so the wait is these commands and what was handed to the queue ahead of them, never the whole queue.
    //   DONE: the commands finished (a dry context: recorded and dropped); the fence and the command buffer are gone.
    //   NOT_HANDED_OVER: the device did not take them and says its state is as before; both are gone.
    //   TIMED_OUT: handed over and not finished inside waitNs. NOT_KNOWN: the hand-over or the wait reported
    //     something else (a lost device among them). In both the command buffer may still be PENDING and the fence
    //     in use, so NEITHER is freed here: they come back in `left`, and the caller frees them (freeOnceLeft) only
    //     once onceLeftFinished says the fence is signalled; never after a lost device.
    // Nothing here notes a lost device or waits a second time. No member is added: this type's layout is as it was.
    enum class OnceEnd { DONE, NOT_HANDED_OVER, TIMED_OUT, NOT_KNOWN };
    struct OnceLeft {
        VkCommandBuffer commands { VK_NULL_HANDLE };
        VkFence fence { VK_NULL_HANDLE };
    };
    OnceEnd endOnceWithin(VkCommandBuffer commands, uint64_t waitNs, OnceLeft& left) const;
    // one question of the device, no wait: has what endOnceWithin left behind finished? (nothing left = true)
    bool onceLeftFinished(const OnceLeft& left) const;
    void freeOnceLeft(OnceLeft& left) const;
};

// The extension names the process's Vulkan start turned on: the instance's (written once, when createInstance
// succeeds) and the device's (when createDevice's vkCreateDevice succeeds); emptied by destroy(). One device in a
// process. They are kept OUTSIDE Context so that struct's size and every member's place stay as they were (it is held
// by value in the view). Read-only after the start: entering the headset compares the OpenXR runtime's two lists with
// these instead of asking the device again (vehicle master plan entry 67, V1 and V4). Names only.
const std::vector<std::string>& startedInstanceNames();
const std::vector<std::string>& startedDeviceNames();

// Images and buffers made through the allocator and not yet freed, by kind, with each allocation's own size. A
// staging buffer is one the CPU writes that is only a copy's source (an upload's bytes on their way to an image).
struct HeldReading {
    uint32_t images { 0 };
    uint32_t keptBuffers { 0 };
    uint32_t stagingBuffers { 0 };
    uint64_t imageBytes { 0 };
    uint64_t keptBufferBytes { 0 };
    uint64_t stagingBufferBytes { 0 };
    uint64_t stagingBufferPeakBytes { 0 };   // the most held at once since the start
    uint64_t stagingBuffersMade { 0 };       // since the start
};
HeldReading readHeld();
// vmaCreateImage / vmaDestroyImage with the count above kept: every image of the backend goes through these
VkResult createImageCounted(VmaAllocator allocator, const VkImageCreateInfo* info, const VmaAllocationCreateInfo* allocationInfo,
                            VkImage* image, VmaAllocation* allocation, VmaAllocationInfo* made);
void destroyImageCounted(VmaAllocator allocator, VkImage image, VmaAllocation allocation);

// This process's memory and, where the device has VK_EXT_memory_budget, its share of each of the device's memory heaps
// (the driver's own allocations included, such as compiled pipelines). Own process only.
// FOR THE LOG ONLY (security's rule): none of these numbers may reach anything a script can read (a fingerprint and
// a side channel).
// WHEN IT IS READ (performance's rule): only inside the diagnostics switch's 10 s line and the quit line. With the
// switch off there is no call at all. Never at a draw, never every frame.
struct MemoryReading {
    // Windows: private commit and its peak, the working set and its peak. Mac: the footprint, the footprint's
    // peak where the system gives one, resident memory and its peak. Elsewhere 0.
    uint64_t privateBytes { 0 };
    uint64_t privatePeakBytes { 0 };
    uint64_t workingSetBytes { 0 };
    uint64_t workingSetPeakBytes { 0 };
    // Windows only: the working set's private part (touched private pages, the like of the Mac's footprint), beside
    // the commit above, which also counts memory committed and never touched. 0 where the system does not give it
    // (before Windows 10 / 11 22H2 with the 2023-09 update) and elsewhere.
    uint64_t privateWorkingSetBytes { 0 };
    struct Heap {
        uint64_t usage { 0 };     // this process's use, as the driver estimates it (0 without the extension)
        uint64_t budget { 0 };    // what the driver says this process may use (0 without the extension)
        uint64_t size { 0 };
        bool deviceLocal { false };
    };
    uint32_t heapCount { 0 };
    Heap heaps[VK_MAX_MEMORY_HEAPS];
    bool budgetOffered { false };
    uint64_t deviceLocalUsage { 0 };   // the device-local heaps' usage, summed
    // our own allocator's totals (every image and buffer the backend made through it; one total, this version
    // of the allocator does not tell images from buffers): filled only when asked for (it walks every block)
    bool allocatorRead { false };
    uint64_t allocatorUsedBytes { 0 };
    uint64_t allocatorUnusedBytes { 0 };   // free space inside the blocks it holds
    uint32_t allocatorAllocations { 0 };
    // what the backend holds through the allocator by kind, counted where each is made and freed (the allocator's
    // totals above do not tell them apart): always filled (a few atomic reads)
    HeldReading held;
    double readMs { 0.0 };             // what the read itself took (performance: over 0.2 ms and it moves off the present thread)
};
// Two system calls and one query of the physical device; from any thread while the instance lives.
// withAllocator: also the allocator's totals (the 10 s line and the quit line; not beside each pipeline).
MemoryReading readMemory(const Context& context, bool withAllocator = false);
// "private 812.4 MB (peak 840.1), working set 640.2 MB (peak 655.0), GPU heap 0 device-local 301.2 of 7900.0 MB, ...;
// read in 0.031 ms": numbers only
std::string describeMemory(const MemoryReading& reading);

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
    VkDeviceSize heldBytes { 0 };   // the allocation's own size, as counted in readHeld()
    bool staging { false };
};
enum class BufferAccess { GPU_ONLY, CPU_WRITES, CPU_READS };
bool createBuffer(const Context& context, VkDeviceSize size, VkBufferUsageFlags usage, BufferAccess access, Buffer& buffer);
void destroyBuffer(const Context& context, Buffer& buffer);

// How many errors the validation layer has reported in this process (zero when the layer isn't loaded). Each is
// printed as "VKVALIDATION ERROR [<label>] ..." where the label is what the calling thread was making
// (setValidationLabel: one label a thread).
uint32_t validationErrors();
void setValidationLabel(const std::string& label);

// an image's layout change, with the widest waits: correct everywhere, to be narrowed where a measurement asks
void changeLayout(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to);

// a SPIR-V file as a shader module (null when it can't be read)
VkShaderModule loadShader(const Context& context, const std::string& path);

}
