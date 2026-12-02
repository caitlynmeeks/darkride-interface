//
//  VKExternalTexture.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  A PANEL'S PICTURES ON VULKAN (the Mac with Qt 6; master plan entry 61). A panel (the 2D layer, a web page in the
//  world) is drawn by Qt Quick with Metal into surfaces both sides share; its gpu::Texture only NAMES the producer
//  (Texture::setSharedSurfaceSource) and this file takes the pictures from it:
//
//  - One VKTexture per panel texture, kept for the texture's life. Its image is the backend's OWN COPY of the newest
//    picture (BGRA8, every mip), made at the surface's size.
//  - At the START of each frame's command buffer (pollPanels, from VKBackend::beginFrame, before any draw) every
//    panel a draw bound lately that has a new picture gets one copy into level 0, rows turned over, and one blit a
//    level below it. A panel with no new picture, or not drawn lately, records nothing. Nothing is waited for.
//  - A shared surface is taken in as a Vulkan image once (VK_EXT_metal_objects), kept by the surface's identity
//    with this file's own retain of it.
//  - A picture's hold goes back to its source at the start of a later frame, once the frame that read it is KNOWN
//    finished (VKLive.h, lastFinishedFrame).
//
//  THE RULES KEPT HERE (shared/SharedSurfaceSource.h; VKPanelHolds.h has the ones with no Vulkan in them):
//  - A draw reads the copy only while it holds a whole picture of the source the texture names AT THAT BIND (one
//    atomic load a bind). Otherwise it draws the SEE-THROUGH stand-in: before a first picture, after the name was
//    cleared (also by a frame made before the clearing and drawn after it), and after another source was named,
//    until that source's first picture.
//  - When the texture's source changes or is cleared, nothing of the source before stays: the copy and the
//    surfaces taken in are let go at that frame's start; holds already out go back to their own source.
//  - THE 3D VIEW'S THREAD NEVER RELEASES A SURFACE AND WAITS FOR NOTHING: sources are only tried; the registry's
//    lock is only tried (a busy one skips the panels' start work for one frame); this file's retain of a surface
//    is given up on a system queue, after the Vulkan image over it has been destroyed.
//  - An own image is made unwritten and is read by nothing before a copy has written every level of it.
//
#include "VKTexture.h"

#if GPU_TEXTURE_SHARED_SURFACE_SOURCE

#include "VKLive.h"
#include "VKPanelHolds.h"
#include "VKPanelLevels.h"

#include <gpu/Context.h>

#include <QtCore/QDebug>

#if defined(Q_OS_WIN)
// Windows (master plan entry 63): a panel's shared picture is a Direct3D 11 texture, taken in through
// VK_KHR_external_memory_win32. Everything Windows' own in this file is under this guard; the Mac's lines are under
// its #else and are not changed.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// the structures that name a Windows handle to Vulkan: this file is compiled without the platform define
// (libraries/vk has it for volk's table), so vulkan.h did not take vulkan_win32.h in
#include <vulkan/vulkan_win32.h>
#include <shared/SharedD3D11Picture.h>
#include <vk/WindowsDevice.h>
#else
#include <dispatch/dispatch.h>
// the structure that names a shared surface to Vulkan, by its extension's own names: this file is compiled without
// the platform define (libraries/vk has it for volk's table), so vulkan.h did not take vulkan_metal.h in
#include <vulkan/vulkan_metal.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <vector>

#if !defined(Q_OS_WIN)
extern "C" {
// (IOSurface's own header is not taken in: the three calls used, as it declares them)
size_t IOSurfaceGetWidth(IOSurfaceRef surface);
size_t IOSurfaceGetHeight(IOSurfaceRef surface);
uint32_t IOSurfaceGetID(IOSurfaceRef surface);
// (CoreFoundation's header is not taken in either: its MacTypes.h declares a global "Duration", and so does
// libraries/shared's Profile.h, which gpu/Context.h takes in. The two calls used, as CFBase.h declares them:
// CFTypeRef is const void*)
const void* CFRetain(const void* cf);
void CFRelease(const void* cf);
}
#endif

namespace gpu { namespace vk { void noteDeviceObjectDied(); } }

using namespace gpu;
using namespace gpu::vk;

namespace gpu { namespace vk {

// What a panel's object keeps beside its own image. Made at the texture's first bind and deleted by pollPanels, on
// the 3D view's thread, once the object has died AND every hold has gone back: it outlives the VKTexture, which can
// die on any thread while holds are out.
struct PanelState {
    // null once the object has died (written under the registry's lock; read under it by pollPanels)
    VKTexture* object { nullptr };
    const Texture* texture { nullptr };
    std::atomic<bool> dead { false };

    // ---- the 3D view's thread only, from here ----
    // the source pictures are taken from, and the texture's stamp that came with it
    std::shared_ptr<SharedSurfaceSource> source;
    uint32_t sourceStamp { 0 };
    bool sourceAsked { false };     // the texture has been asked for its source at least once
    uint32_t stampAtBind { 0 };     // the stamp the newest bind read
    // the own image holds a whole picture, taken from the source that came with this stamp
    bool pictureWhole { false };
    uint32_t pictureStamp { 0 };
    bool wantsPicture { false };    // this look: bound lately and it has a source (pollPanels' second pass)
    PanelHolds holds;
#if defined(Q_OS_WIN)
    struct Import {
        uint64_t serial { 0 };              // SharedD3D11Picture::serial: never 0, never given twice in a process
        VkImage image { VK_NULL_HANDLE };
        VkDeviceMemory memory { VK_NULL_HANDLE };
        // NOTHING of the panel's side is kept: not the picture's pointer (good only while its hold is out) and not
        // its handle (the panel's side owns and closes it; the import holds the texture's memory by itself).
        // Nothing here is keyed by the handle's value or the picture's address: the system uses both again.
    };
    // THREE places, a generation's three textures (the Mac's array has four and retires all four when a fifth
    // surface comes: four imports a size change; here it is three, by the generation below: performance's M2)
    std::array<Import, 3> imports;
    uint32_t importGeneration { 0 };        // SharedD3D11Picture::generation of what `imports` and `refused` hold
    // serials whose import the device refused in this generation: not tried again until the generation changes
    // (performance's M1: else a refusing card pays the whole making at the panel's picture rate, for good)
    std::array<uint64_t, 3> refused {};
    // the device, by its count in this process (vkutil::windowsDevice().serial), that `imports` and `refused` were
    // made with. Another count = another device: its images are not this device's to copy from or to destroy.
    uint64_t importDevice { 0 };
#else
    // the shared surfaces taken in as Vulkan images, by identity
    struct Import {
        uint32_t surfaceId { 0 };
        IOSurfaceRef surface { nullptr };   // retained by this file while the image lives
        VkImage image { VK_NULL_HANDLE };
        VkDeviceMemory memory { VK_NULL_HANDLE };
        bool read { false };                // moved to the layout it is copied from
    };
    std::array<Import, 4> imports;
#endif
    // when a draw last bound the texture, each in its own count: in a new frame, and in a present that showed a
    // held frame again (so "bound lately" does not depend on how many presents show one frame)
    uint64_t boundAtFrame { 0 };
    uint64_t boundAtHeldFrame { 0 };
};

} }

namespace {

#if defined(Q_OS_WIN)
const VkFormat PANEL_FORMAT = VK_FORMAT_B8G8R8A8_UNORM;       // the backend's own copy, as on the Mac
const VkFormat SHARED_FORMAT = VK_FORMAT_R8G8B8A8_UNORM;      // the panel's textures: DXGI_FORMAT_R8G8B8A8_UNORM
const uint32_t SHARED_DXGI_FORMAT = 28;                       // that format's DXGI number (SharedD3D11Picture.h)
// the NT kind. The legacy (global) kind, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_KMT_BIT, is never named here.
const VkExternalMemoryHandleTypeFlagBits HANDLE_KIND = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
#else
const VkFormat PANEL_FORMAT = VK_FORMAT_B8G8R8A8_UNORM;   // the shared surfaces are 'BGRA'
#endif
const uint64_t BOUND_WITHIN = 2;
// a panel no draw bound lately is still asked whether its source moved, this often (frames): so a hidden panel
// whose name was cleared keeps nothing of that source for long
const uint64_t UNBOUND_LOOK_EVERY = 32;
// THE MOST COPIES RECORDED IN ONE FRAME, all panels together (the master plan's F1; VKPanelHolds.h,
// PanelCopyAllowance: asked before a picture is taken). The panels take turns: the look for a picture starts after
// the panel that was copied last, so no panel is copied two frames running while another's picture waits. 1 to start
// with; the timing row of a frame with several panels rules it.
const uint32_t PANEL_COPIES_A_FRAME = 1;
PanelCopyAllowance copyAllowance { PANEL_COPIES_A_FRAME };   // the 3D view's thread
#if defined(Q_OS_WIN)
// THE ALLOWANCE IS PER VIEW FRAME, over ALL panels together, not per panel; and entry 63's A7 a ('at most one import
// in a view frame') RESTS ON THIS ASSERT.
static_assert(PANEL_COPIES_A_FRAME == 1, "Windows: one import a frame of the view rests on one picture taken a frame; "
              "a larger allowance needs an import gate before the take (entry 63, performance 18:47 11-24)");
#endif

// Every panel's state. The lock is held through pollPanels' look and by an object's death (any thread, a few
// stores). THE 3D VIEW'S THREAD ONLY TRIES IT.
std::mutex registryMutex;
std::vector<PanelState*> registry;
// made by a bind since the last look (the 3D view's thread only): joined to the registry at the next look
std::vector<PanelState*> newStates;
std::atomic<uint32_t> statesAlive { 0 };
std::atomic<uint64_t> deathsFoundBusy { 0 };   // any thread (panelObjectDied)
size_t copyTurn { 0 };                // where in the registry the next look for a picture starts (the view's thread)

VKTexture::PanelCounts counts;        // the 3D view's thread
bool heldFrameNow { false };          // the frame being recorded shows a held frame again
uint64_t newFramesBegun { 0 };
uint64_t heldPresentsBegun { 0 };
bool noExtensionSaid { false };

void noteBound(PanelState& state) {
    if (heldFrameNow) {
        state.boundAtHeldFrame = heldPresentsBegun;
    } else {
        state.boundAtFrame = newFramesBegun;
    }
}

uint64_t nowNs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void changeLevels(VkCommandBuffer commands, VkImage image, uint32_t firstLevel, uint32_t levels, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, firstLevel, levels, 0, 1 };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &barrier);
}

#if defined(Q_OS_WIN)
bool otherCardSaid { false };
// Windows-only counts (the view's thread), printed by a Windows-only line; PanelCounts is not widened
uint64_t importsRefusedRemembered { 0 };   // a picture of a serial already refused in this generation: nothing tried
uint64_t importFailNsSum { 0 };            // the time of the tries that FAILED (performance's M4): the same driver calls
uint64_t importFailNsMax { 0 };
uint64_t importFailTries { 0 };            // how many tries those two clocks hold (performance's N2-a): the mean's divisor.
                                           // counts.importsFailed cannot stand in: it also grows on the early refusals
uint64_t importRefusalsOverwritten { 0 };  // a refusal with all three places taken (a fourth refused serial in one
                                           // generation): the first place is overwritten; 0 wanted
// JUDGED by the proof rows (physics' ASK 2), so a thrash cannot hide inside the import's p99: imports made AT MOST
// 3 x importGenerationsSeen (a still panel may show fewer than three textures of a generation), a panel's
// importGenerationsSeen no larger than the sets its own pool made, importFourthTextureRetires = 0 and
// importOlderGenerationPictures = 0
uint64_t importGenerationsSeen { 0 };      // a first picture of a generation not held (also after a new source)
uint64_t importFourthTextureRetires { 0 }; // a fourth serial inside one generation: all three were let go
uint64_t importsOfAnEndedDevice { 0 };     // imports found kept from a device that has ended: forgotten, never
                                           // handed to the device that lives now (0 wanted: endPanels retires them)
uint64_t importOlderGenerationPictures { 0 };   // a picture of a LOWER generation than the one held (a pool's generation
                                           // only counts up): a flip between two generations would import every
                                           // picture and still pass 'at most 3 x', so it has its own count

// Two answers kept, EACH WITH THE DEVICE IT CAME FROM: a pointer the device gave by name belongs to that one device,
// and the format's answer to that one card. A device made again in the process (after a lost one, or a view started
// a second time) is another device: both are asked again, never used across. "Which device" is its COUNT in this
// process (vkutil::windowsDevice().serial, never used twice), not its handle: a handle's value can come back for
// another device, even one of the other card. 0 = no device lives: then nothing is asked and nothing is taken in.
uint64_t handlePropertiesOf { 0 };
PFN_vkGetMemoryWin32HandlePropertiesKHR handleProperties { nullptr };
uint64_t formatAskedOf { 0 };
bool formatImportable { false };

// The spec asks that the format is asked of the device for this handle kind before an image is made for it. Once a
// device; the answer is kept with the count of the device it was asked under.
bool sharedFormatImportable(const vkutil::Context& context, uint64_t deviceSerial) {
    if (deviceSerial == 0) {
        return false;
    }
    if (formatAskedOf == deviceSerial) {
        return formatImportable;
    }
    formatAskedOf = deviceSerial;
    formatImportable = false;
    VkPhysicalDeviceExternalImageFormatInfo outside { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO };
    outside.handleType = HANDLE_KIND;
    VkPhysicalDeviceImageFormatInfo2 asked { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2 };
    asked.pNext = &outside;
    asked.format = SHARED_FORMAT;
    asked.type = VK_IMAGE_TYPE_2D;
    asked.tiling = VK_IMAGE_TILING_OPTIMAL;
    asked.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkExternalImageFormatProperties outsideAnswer { VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES };
    VkImageFormatProperties2 answer { VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2 };
    answer.pNext = &outsideAnswer;
    const VkResult result = vkGetPhysicalDeviceImageFormatProperties2(context.physical, &asked, &answer);
    formatImportable = result == VK_SUCCESS
        && (outsideAnswer.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) != 0;
    if (!formatImportable) {
        qWarning() << "Vulkan panels: the device does not take a Direct3D 11 texture in for the panels' format; no panel's picture can be read (said once)";
    }
    return formatImportable;
}

// A shared texture taken in is let go: its Vulkan image and the memory over it through the trash (a frame in flight
// may still copy from it). Nothing of the panel's side is released here: this file holds no handle and no reference
// of the texture but the import itself, and freeing that memory is Vulkan's own work on the thread that empties
// the trash, as for any image. (performance's recorded-once copy, when it comes, is dropped HERE with its import.)
void retireImport(const vkutil::Context* device, PanelState::Import& taken) {
    if (taken.image == VK_NULL_HANDLE) {
        return;
    }
    const PanelState::Import dead = taken;
    taken = PanelState::Import();
    destroyLater([device, dead] {
        vkDestroyImage(device->device, dead.image, nullptr);
        vkFreeMemory(device->device, dead.memory, nullptr);
        ++counts.importsDestroyed;
    });
    ++counts.importsRetired;
}
#else
// a system queue's work: this file's retain of a shared surface, given up there and never on the 3D view's thread
void releaseSurfaceOnQueue(void* surface) {
    CFRelease((const void*)surface);
}

// A surface taken in is let go: its Vulkan image through the trash (a frame in flight may still copy from it), and
// only AFTER that image is destroyed this file's retain, on a system queue of the default class that nobody waits
// for. So the release that frees the surface, when it is the last, never runs on the thread that empties the trash.
// (After a lost device the trash is never emptied: image and retain go with the process.)
void retireImport(const vkutil::Context* device, PanelState::Import& taken) {
    if (taken.image == VK_NULL_HANDLE) {
        return;
    }
    const PanelState::Import dead = taken;
    taken = PanelState::Import();
    destroyLater([device, dead] {
        vkDestroyImage(device->device, dead.image, nullptr);
        vkFreeMemory(device->device, dead.memory, nullptr);
        ++counts.importsDestroyed;   // (the trash runs on the 3D view's thread, or at once on it when not live)
        dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), (void*)dead.surface, releaseSurfaceOnQueue);
    });
    ++counts.importsRetired;
}
#endif

void retireImports(const vkutil::Context* device, PanelState& state) {
#if defined(Q_OS_WIN)
    // Kept from ANOTHER device than the one that lives now (importFor's rule, for the callers that come here without
    // a new picture: a panel's end, a new source, the end of the panels): forgotten, not destroyed through this one.
    if (state.importDevice != vkutil::windowsDevice().serial) {
        for (auto& taken : state.imports) {
            if (taken.image != VK_NULL_HANDLE) {
                ++importsOfAnEndedDevice;
            }
            taken = PanelState::Import();
        }
    }
#endif
    for (auto& taken : state.imports) {
        retireImport(device, taken);
    }
#if defined(Q_OS_WIN)
    // a new source named for the panel's texture, the panel's end and a new generation all forget the panel's side
    // together
    state.refused.fill(0);
    state.importGeneration = 0;   // 0 is never a real generation: the next picture starts a generation
#endif
}

#if defined(Q_OS_WIN)
// the shared texture as a Vulkan image, made ONCE per texture (by its serial): three a panel, at a size change only
PanelState::Import* importFor(const vkutil::Context& context, PanelState& state, const SharedD3D11Picture& picture) {
    // The device that lives NOW, by its count (the device's own answers are not members of the context:
    // vk/WindowsDevice.h). Count 0 = no device, or one ending or being made at this very read: nothing is taken in,
    // nothing is said and nothing is remembered; the next picture asks again.
    const vkutil::WindowsDevice windows = vkutil::windowsDevice();
    if (windows.serial == 0) {
        ++counts.importsFailed;
        return nullptr;
    }
    // WHAT THE PANEL KEEPS BELONGS TO ONE DEVICE. Kept from a device that has ended (the end found the list busy, or a
    // lost device): forgotten here, NOT retired: the images went with their device, and this device must neither
    // copy from them nor destroy them. The refusals and the generation go with them.
    if (state.importDevice != windows.serial) {
        for (auto& taken : state.imports) {
            if (taken.image != VK_NULL_HANDLE) {
                ++importsOfAnEndedDevice;
            }
            taken = PanelState::Import();
        }
        state.refused.fill(0);
        state.importGeneration = 0;
        state.importDevice = windows.serial;
    }
    // A NEW GENERATION (the panel's size changed): what was kept of the one before goes at its FIRST picture, so the
    // three places are free for the new three: exactly three imports a size change. (A picture of an OLDER
    // generation cannot come after a newer one's: the mailbox retires the older set at the remake.)
    if (picture.generation != state.importGeneration) {
        if (state.importGeneration != 0 && picture.generation < state.importGeneration) {
            ++importOlderGenerationPictures;   // not expected (0 wanted: judged); handled like any change below
        }
        retireImports(&context, state);   // (its Windows block also empties `refused`)
        state.importGeneration = picture.generation;
        ++importGenerationsSeen;
    }
    PanelState::Import* empty = nullptr;
    for (auto& taken : state.imports) {
        if (taken.image != VK_NULL_HANDLE && taken.serial == picture.serial) {
            return &taken;
        }
        if (taken.image == VK_NULL_HANDLE && !empty) {
            empty = &taken;
        }
    }
    for (const uint64_t serial : state.refused) {
        if (serial != 0 && serial == picture.serial) {
            ++importsRefusedRemembered;   // refused once in this generation: not tried again (M1)
            return nullptr;
        }
    }
    // A FAILURE OF A DRIVER CALL below is REMEMBERED for this serial (the first free refusal place; three textures a
    // generation). The three EARLY refusals that follow (no extension, another card, a bad picture or format) are NOT
    // remembered: they cost compares only, no driver call, so they are met again at every picture of such a panel and
    // counts.importsFailed then grows AT THE PICTURE RATE: a proof row must not read that count as tries (the tries
    // are counts.imports + the clocked failures).
    const auto refuse = [&state, &picture](uint64_t startedNs) {
        bool remembered = false;
        for (uint64_t& serial : state.refused) {
            if (serial == 0) {
                serial = picture.serial;
                remembered = true;
                break;
            }
        }
        if (!remembered) {
            // all three places taken: a refusal is never left unremembered (it would be tried at every picture)
            state.refused[0] = picture.serial;
            ++importRefusalsOverwritten;
        }
        if (startedNs != 0) {
            const uint64_t ns = nowNs() - startedNs;
            importFailNsSum += ns;
            importFailNsMax = std::max(importFailNsMax, ns);
            ++importFailTries;
        }
        ++counts.importsFailed;
    };
    // The one call of the extension this file makes, asked of the device by name, once a DEVICE: this file is
    // compiled without the platform define, so the function table's header declares no pointer for it here. The
    // pointer is kept with its device's count and asked again when the device is another. Not given = as if the
    // extension were not offered.
    if (handlePropertiesOf != windows.serial) {
        handlePropertiesOf = windows.serial;
        handleProperties = (windows.serial != 0 && windows.externalMemoryWin32)
            ? (PFN_vkGetMemoryWin32HandlePropertiesKHR)vkGetDeviceProcAddr(context.device, "vkGetMemoryWin32HandlePropertiesKHR")
            : nullptr;
    }
    if (windows.serial == 0 || !windows.externalMemoryWin32 || !handleProperties) {
        if (!noExtensionSaid) {
            noExtensionSaid = true;
            qWarning() << "Vulkan panels: the device does not offer VK_KHR_external_memory_win32; no panel's picture can be read (said once)";
        }
        ++counts.importsFailed;
        return nullptr;
    }
    // TW1: the texture must live on THIS device's card, by the card's id. Another card's picture is refused: it is
    // never read through memory, and no other card is tried.
    if (!windows.luidValid || picture.adapterLuidLow != windows.luidLow || picture.adapterLuidHigh != windows.luidHigh) {
        if (!otherCardSaid) {
            otherCardSaid = true;
            qWarning() << "Vulkan panels: a panel's picture is on another graphics card than the 3D view's; it is not read (said once)";
        }
        ++counts.importsFailed;
        return nullptr;
    }
    if (picture.serial == 0 || !picture.ntHandle || picture.dxgiFormat != SHARED_DXGI_FORMAT || picture.width == 0
        || picture.height == 0 || !sharedFormatImportable(context, windows.serial)) {
        ++counts.importsFailed;
        return nullptr;
    }
    if (!empty) {
        // a FOURTH texture of one generation: the panel's side makes three, so this is not expected. The ones
        // before go, and its own count says it happened (0 wanted: judged).
        retireImports(&context, state);
        state.importGeneration = picture.generation;   // (retireImports' Windows block set it to 0)
        ++importFourthTextureRetires;
        empty = &state.imports[0];
    }
    const uint64_t makingStart = nowNs();   // (a clock read only here, where a texture is taken in)
    VkExternalMemoryImageCreateInfo outside { VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO };
    outside.handleTypes = HANDLE_KIND;
    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.pNext = &outside;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = SHARED_FORMAT;
    info.extent = { picture.width, picture.height, 1 };
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    PanelState::Import made;
    made.serial = picture.serial;
    if (vkCreateImage(context.device, &info, nullptr, &made.image) != VK_SUCCESS) {
        refuse(makingStart);
        return nullptr;
    }
    // the memory type comes from the handle's own properties, met with the image's
    VkMemoryRequirements requirements {};
    vkGetImageMemoryRequirements(context.device, made.image, &requirements);
    VkMemoryWin32HandlePropertiesKHR handleAnswer { VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR };
    const VkResult asked = handleProperties(context.device, HANDLE_KIND, (HANDLE)picture.ntHandle, &handleAnswer);
    const uint32_t fits = asked == VK_SUCCESS ? (requirements.memoryTypeBits & handleAnswer.memoryTypeBits) : 0;
    if (fits == 0) {
        vkDestroyImage(context.device, made.image, nullptr);
        refuse(makingStart);
        return nullptr;
    }
    uint32_t chosen = 0;
    while (!(fits & (1u << chosen))) {
        ++chosen;
    }
    // a dedicated allocation that takes the handle in (required for this handle kind); the size is the image's.
    // Vulkan does NOT take the handle's ownership, and this file does not either: the panel's side made it and
    // closes it when the texture is let go (entry 63's TW3). The handle is opened here once per IMPORT, while the
    // picture's hold is out (a live texture can be taken in again after its imports were dropped), never
    // duplicated, never logged, never passed on. The import may outlive the handle: SharedD3D11Picture.h.
    VkImportMemoryWin32HandleInfoKHR import { VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR };
    import.handleType = HANDLE_KIND;
    import.handle = (HANDLE)picture.ntHandle;
    VkMemoryDedicatedAllocateInfo dedicated { VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO };
    dedicated.pNext = &import;
    dedicated.image = made.image;
    VkMemoryAllocateInfo allocate { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    allocate.pNext = &dedicated;
    allocate.allocationSize = requirements.size;
    allocate.memoryTypeIndex = chosen;
    if (vkAllocateMemory(context.device, &allocate, nullptr, &made.memory) != VK_SUCCESS
        || vkBindImageMemory(context.device, made.image, made.memory, 0) != VK_SUCCESS) {
        // refused for this TEXTURE until its generation changes (remembered: M1): the panel keeps its last picture
        // (the paper's 4.6, "After start-up"); nothing on this thread waits or tries again. A lost device is found
        // by the frame's own submit, as any loss is.
        vkDestroyImage(context.device, made.image, nullptr);
        if (made.memory != VK_NULL_HANDLE) {
            vkFreeMemory(context.device, made.memory, nullptr);
        }
        refuse(makingStart);
        return nullptr;
    }
    ++counts.imports;
    const uint64_t makingNs = nowNs() - makingStart;
    counts.importNsSum += makingNs;
    counts.importNsMax = std::max(counts.importNsMax, makingNs);
    *empty = made;
    return empty;
}

// The hand-over of a shared picture between its outside owner (Direct3D) and our queue family, by the book (the
// lab's '-Acquire external', the way every lab row ran): outside Vulkan the picture is in GENERAL; taking it keeps
// its contents only when the old layout says GENERAL. Two barriers a new picture, nothing waited for.
void handOver(VkCommandBuffer commands, VkImage image, uint32_t family, bool take) {
    VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.image = image;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (take) {
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
        barrier.dstQueueFamilyIndex = family;
        barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &barrier);
    } else {
        barrier.srcQueueFamilyIndex = family;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = 0;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr,
                             1, &barrier);
    }
}
#else
// the shared surface as a Vulkan image, made once per surface
PanelState::Import* importFor(const vkutil::Context& context, PanelState& state, IOSurfaceRef surface, uint32_t width, uint32_t height) {
    const uint32_t surfaceId = IOSurfaceGetID(surface);
    PanelState::Import* empty = nullptr;
    for (auto& taken : state.imports) {
        if (taken.image != VK_NULL_HANDLE && taken.surfaceId == surfaceId && taken.surface == surface) {
            return &taken;
        }
        if (taken.image == VK_NULL_HANDLE && !empty) {
            empty = &taken;
        }
    }
    if (!context.metalObjects) {
        if (!noExtensionSaid) {
            noExtensionSaid = true;
            qWarning() << "Vulkan panels: the device does not offer VK_EXT_metal_objects; no panel's picture can be read (said once)";
        }
        ++counts.importsFailed;
        return nullptr;
    }
    if (!empty) {
        // a fifth surface: a new generation (the panel's size changed); the ones before go
        retireImports(&context, state);
        empty = &state.imports[0];
    }
    const uint64_t makingStart = nowNs();   // (a clock read only here, where a surface is taken in)
    VkImportMetalIOSurfaceInfoEXT fromSurface { VK_STRUCTURE_TYPE_IMPORT_METAL_IO_SURFACE_INFO_EXT };
    fromSurface.ioSurface = surface;
    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.pNext = &fromSurface;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = PANEL_FORMAT;
    info.extent = { width, height, 1 };
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    PanelState::Import made;
    made.surfaceId = surfaceId;
    if (vkCreateImage(context.device, &info, nullptr, &made.image) != VK_SUCCESS) {
        ++counts.importsFailed;
        return nullptr;
    }
    // Vulkan's rule: an image has memory bound before it is used, also one whose texels are the shared surface's
    VkMemoryRequirements requirements {};
    vkGetImageMemoryRequirements(context.device, made.image, &requirements);
    // asked of the device once (one device is live in a process)
    static VkPhysicalDeviceMemoryProperties memory {};
    static bool memoryAsked = false;
    if (!memoryAsked) {
        memoryAsked = true;
        vkGetPhysicalDeviceMemoryProperties(context.physical, &memory);
    }
    int chosen = -1, chosenScore = -1;
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        if (!(requirements.memoryTypeBits & (1u << i))) {
            continue;
        }
        const VkMemoryPropertyFlags flags = memory.memoryTypes[i].propertyFlags;
        const int score = ((flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? 2 : 0) + ((flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? 0 : 1);
        if (score > chosenScore) {
            chosen = (int)i;
            chosenScore = score;
        }
    }
    VkMemoryAllocateInfo allocate { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    allocate.allocationSize = requirements.size;
    allocate.memoryTypeIndex = (uint32_t)std::max(chosen, 0);
    if (chosen < 0 || vkAllocateMemory(context.device, &allocate, nullptr, &made.memory) != VK_SUCCESS
        || vkBindImageMemory(context.device, made.image, made.memory, 0) != VK_SUCCESS) {
        vkDestroyImage(context.device, made.image, nullptr);
        if (made.memory != VK_NULL_HANDLE) {
            vkFreeMemory(context.device, made.memory, nullptr);
        }
        ++counts.importsFailed;
        return nullptr;
    }
    // this file's own retain: the image outlives the hold the surface came with
    made.surface = (IOSurfaceRef)CFRetain((const void*)surface);
    ++counts.imports;
    const uint64_t makingNs = nowNs() - makingStart;
    counts.importNsSum += makingNs;
    counts.importNsMax = std::max(counts.importNsMax, makingNs);
    *empty = made;
    return empty;
}
#endif

}   // namespace

// the object's own image at the surface's size, every level. Made UNWRITTEN: `pictureWhole` is false and no layer is
// marked written until a copy has been recorded over every level (recordPanelCopy)
bool VKTexture::ensurePanelImage(uint32_t width, uint32_t height) {
    if (hasImage() && extent.width == width && extent.height == height) {
        return true;
    }
    const uint64_t makingStart = nowNs();   // (a clock read only here, where an own image is made)
    dropImage();
    panel->pictureWhole = false;
    uint32_t levels = 1;
    for (uint32_t side = std::max(width, height); side > 1; side >>= 1) {
        ++levels;
    }
    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = PANEL_FORMAT;
    info.extent = { width, height, 1 };
    info.mipLevels = levels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo {};
    allocationInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    if (vkutil::createImageCounted(context.allocator, &info, &allocationInfo, &image, &allocation, nullptr) != VK_SUCCESS) {
        image = VK_NULL_HANDLE;
        allocation = VK_NULL_HANDLE;
        ++counts.ownImagesNotMade;
        return false;
    }
    format = PANEL_FORMAT;
    aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    extent = { width, height };
    layers = 1;
    mips = levels;
    sampledMips = 0;
    samples = VK_SAMPLE_COUNT_1_BIT;
    layout = VK_IMAGE_LAYOUT_UNDEFINED;
    written.reset(1);
    _layerViews.assign(1, VK_NULL_HANDLE);
    ++counts.ownImages;
    const uint64_t makingNs = nowNs() - makingStart;
    counts.ownImageNsSum += makingNs;
    counts.ownImageNsMax = std::max(counts.ownImageNsMax, makingNs);
    return true;
}

#if defined(Q_OS_WIN)
// One new picture (Windows). What the take gave is a `const SharedD3D11Picture*`, read HERE and not kept: it is good
// only while the picture's hold is out, and the hold is out for this whole frame.
bool VKTexture::recordPanelCopy(VkCommandBuffer commands, void* taken) {
    const SharedD3D11Picture* picture = static_cast<const SharedD3D11Picture*>(taken);
    if (!picture || picture->width == 0 || picture->height == 0) {
        return false;
    }
    const uint32_t width = picture->width;
    const uint32_t height = picture->height;
    // the texture first: when it cannot be taken in, the own image and the picture in it stay as they are
    PanelState::Import* from = importFor(context, *panel, *picture);
    if (!from || !ensurePanelImage(width, height)) {
        return false;
    }
    handOver(commands, from->image, context.family, true);
    toLayout(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    // Level 0, turned over (a Direct3D texture's first row is its top one, as a shared surface's on the Mac), and
    // RGBA to the own image's BGRA by the blit itself: same size, nearest, over the WHOLE level.
    const int32_t w = (int32_t)width, h = (int32_t)height;
    VkImageBlit turned {};
    turned.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    turned.srcOffsets[0] = { 0, h, 0 };
    turned.srcOffsets[1] = { w, 0, 1 };
    turned.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    turned.dstOffsets[1] = { w, h, 1 };
    vkCmdBlitImage(commands, from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &turned,
                   VK_FILTER_NEAREST);
    // the picture goes back to its outside owner in the same recording: the copy above is the only read of it
    handOver(commands, from->image, context.family, false);
    for (uint32_t level = 1; level < mips; ++level) {
        changeLevels(commands, image, level - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit blit {};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1 };
        // read exactly twice what is written, so each texel is the average of its own two by two (VKPanelLevels.h)
        const PanelLevelRegions regions = panelLevelRegions(width, height, level);
        blit.srcOffsets[1] = { regions.readWidth, regions.readHeight, 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1 };
        blit.dstOffsets[1] = { regions.writtenWidth, regions.writtenHeight, 1 };
        vkCmdBlitImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                       VK_FILTER_LINEAR);
    }
    changeLevels(commands, image, mips - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;   // every level is, now
    toLayout(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    written.markAll();
    ++counts.copies;
    return true;
}
#else
// One new picture: level 0 copied from the surface's image with the rows turned over, each level below blitted from
// the one above; the image ends readable by a shader with every level written.
bool VKTexture::recordPanelCopy(VkCommandBuffer commands, void* ioSurface) {
    const IOSurfaceRef surface = (IOSurfaceRef)ioSurface;
    const uint32_t width = (uint32_t)IOSurfaceGetWidth(surface);
    const uint32_t height = (uint32_t)IOSurfaceGetHeight(surface);
    if (width == 0 || height == 0) {
        return false;
    }
    // the surface first: when it cannot be taken in, the own image and the picture in it stay as they are
    PanelState::Import* from = importFor(context, *panel, surface, width, height);
    if (!from || !ensurePanelImage(width, height)) {
        return false;
    }
    if (!from->read) {
        // (the texels are the surface's, written by Metal outside Vulkan's knowledge: the lab's panel tool showed
        // that this first change of layout keeps them)
        changeLevels(commands, from->image, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        from->read = true;
    }
    toLayout(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    // Level 0, turned over: the backend keeps a texture's rows as OpenGL keeps them (the first is the bottom one), a
    // shared surface's first row is its top one. Same size, same format, nearest: a copy in all but the row order,
    // over the WHOLE level (the own image was made at this surface's size).
    const int32_t w = (int32_t)width, h = (int32_t)height;
    VkImageBlit turned {};
    turned.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    turned.srcOffsets[0] = { 0, h, 0 };
    turned.srcOffsets[1] = { w, 0, 1 };
    turned.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    turned.dstOffsets[1] = { w, h, 1 };
    vkCmdBlitImage(commands, from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &turned,
                   VK_FILTER_NEAREST);
    for (uint32_t level = 1; level < mips; ++level) {
        changeLevels(commands, image, level - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit blit {};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1 };
        // read exactly twice what is written, so each texel is the average of its own two by two (VKPanelLevels.h)
        const PanelLevelRegions regions = panelLevelRegions(width, height, level);
        blit.srcOffsets[1] = { regions.readWidth, regions.readHeight, 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1 };
        blit.dstOffsets[1] = { regions.writtenWidth, regions.writtenHeight, 1 };
        vkCmdBlitImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                       VK_FILTER_LINEAR);
    }
    changeLevels(commands, image, mips - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;   // every level is, now
    toLayout(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    written.markAll();
    ++counts.copies;
    return true;
}
#endif

const VKTexture::PanelCounts& VKTexture::panelCounts() {
    counts.panels = statesAlive.load(std::memory_order_relaxed);
    counts.deathsFoundBusy = deathsFoundBusy.load(std::memory_order_relaxed);
    return counts;
}

VKTexture* VKTexture::bindPanel(const vkutil::Context& context, const Texture& texture, VKTexture* made) {
    if (!made) {
        if (!isLive()) {
            return nullptr;   // a tool that draws one frame: no later frame would give a hold back
        }
        // the texture's first bind: its object, with no image. Its first picture is taken at the next frame's start.
        made = new VKTexture(context);
        made->readsZeros = true;
        made->panel = new PanelState();
        made->panel->object = made;
        made->panel->texture = &texture;
        newStates.push_back(made->panel);
        statesAlive.fetch_add(1, std::memory_order_relaxed);
        Backend::setGPUObject(texture, made);
    }
    if (!made->panel) {
        return nullptr;
    }
    PanelState& state = *made->panel;
    noteBound(state);
    const uint32_t stampNow = texture.getSharedSurfaceSourceStamp();
    state.stampAtBind = stampNow;
    if (!panelPictureMayBeRead(made->hasImage() && state.pictureWhole, state.pictureStamp, stampNow)) {
        ++counts.bindsWithoutPicture;
        return nullptr;
    }
    return made;
}

// The object dies (any thread): its state stays for pollPanels, which gives the holds back and lets the rest go.
// The lock is TAKEN here (a few stores inside; the only other holder is pollPanels' look or another death), so when
// this returns no look is reading the texture. That is enough because gpu::Texture's destructor destroys a panel
// texture's object in its BODY (Texture.cpp, "Force the GL object to be destroyed here"), before any member of the
// texture dies: the look never reads the source's pointer or stamp of a texture whose members are going.
// A TRY FIRST, COUNTED: a death that finds the lock held waits for the holder, and when that is the look, for
// whatever the look is doing (taking a surface in, making an own image). The count says how often a thread waited so.
void VKTexture::panelObjectDied() {
    std::unique_lock<std::mutex> lock(registryMutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        deathsFoundBusy.fetch_add(1, std::memory_order_relaxed);
        lock.lock();
    }
    panel->object = nullptr;
    panel->texture = nullptr;
    panel->dead.store(true, std::memory_order_release);
    panel = nullptr;
}

namespace {

#if defined(Q_OS_WIN)
// Windows' own counts (this file's statics; the shared PanelCounts is not widened), in one line: "so far" from
// reportCounts, and "at the end" once from endPanels. The 3D view's thread.
void sayWindowsCounts(const char* when) {
    qInfo().nospace() << "Vulkan panels " << when << " (Windows): refused textures met again " << importsRefusedRemembered
                      << ", failed tries " << importFailTries << " (ns sum " << importFailNsSum << ", worst " << importFailNsMax
                      << "), refusals overwritten " << importRefusalsOverwritten << ", generations seen " << importGenerationsSeen
                      << ", fourth-texture retires " << importFourthTextureRetires << ", older-generation pictures "
                      << importOlderGenerationPictures << ", kept from an ended device " << importsOfAnEndedDevice;
}
#endif

// One line when a count that should stand still has moved, AT MOST ONCE IN TEN SECONDS: a log write on the 3D
// view's thread, so never more. Takes and give-backs skipped busy are printed in it but do not start it: two threads
// trying one lock at the display's rate miss now and then in a healthy run.
void reportCounts() {
    static uint64_t lastSum = 0;
    static std::chrono::steady_clock::time_point lastAt;
    const uint64_t died = deathsFoundBusy.load(std::memory_order_relaxed);
    uint64_t notExpected = counts.noRoom + counts.looksSkipped + counts.sourceBusy + counts.importsFailed + counts.ownImagesNotMade
        + died;
#if defined(Q_OS_WIN)
    // 0 wanted (security, 11-28): an import kept from a device that has ended starts the line too
    notExpected += importsOfAnEndedDevice;
#endif
    if (notExpected == lastSum) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (lastSum != 0 && now - lastAt < std::chrono::seconds(10)) {
        return;
    }
    lastSum = notExpected;
    lastAt = now;
    qInfo().nospace() << "Vulkan panels so far: takes with no place free " << counts.noRoom
                      << ", frames whose look was skipped (the list was busy) " << counts.looksSkipped << ", source reads skipped busy "
                      << counts.sourceBusy << ", surfaces not taken in " << counts.importsFailed << ", own images not made "
                      << counts.ownImagesNotMade << ", texture deaths that waited for the list " << died << "; takes skipped busy "
                      << counts.takesBusy << ", give-backs answered busy " << counts.giveBacksBusy;
#if defined(Q_OS_WIN)
    sayWindowsCounts("so far");
#endif
}

}   // namespace

void VKTexture::pollPanels(const vkutil::Context& context, VkCommandBuffer commands, bool newFrame) {
    heldFrameNow = !newFrame;
    const uint64_t count = newFrame ? ++newFramesBegun : ++heldPresentsBegun;
    if (statesAlive.load(std::memory_order_relaxed) == 0) {
        return;   // no panel: one load a frame
    }
    std::unique_lock<std::mutex> lock(registryMutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        ++counts.looksSkipped;   // an object is dying on another thread this instant: everything waits one frame
        return;
    }
    if (!newStates.empty()) {
        registry.insert(registry.end(), newStates.begin(), newStates.end());
        newStates.clear();
    }
    const uint64_t frame = frameNumber();
    const uint64_t finished = lastFinishedFrame();
    PanelHolds::Counts before, after;
    // FIRST, every panel (a handful: the 2D layer and the web pages in view; each costs a few loads and compares
    // when nothing changed): holds back, and which source it has.
    for (size_t index = 0; index < registry.size();) {
        PanelState& state = *registry[index];
        before = state.holds.counts();
        // the frames that read these pictures are finished: the surfaces go back to their own sources
        const uint32_t out = state.holds.giveBackFinished(finished, frame);
        if (state.dead.load(std::memory_order_acquire)) {
            // the texture is gone: nothing more is taken; the state goes once every hold is back
            retireImports(&context, state);
            state.source.reset();
            state.wantsPicture = false;
            after = state.holds.counts();
            counts.givenBack += after.givenBack - before.givenBack;
            counts.giveBacksBusy += after.giveBacksBusy - before.giveBacksBusy;
            counts.mostFramesAHoldWasOut = std::max(counts.mostFramesAHoldWasOut, after.mostFramesOut);
            if (out == 0) {
                delete registry[index];
                registry[index] = registry.back();
                registry.pop_back();
                statesAlive.fetch_sub(1, std::memory_order_relaxed);
            } else {
                ++index;
            }
            continue;
        }
        ++index;
        const uint64_t bound = newFrame ? state.boundAtFrame : state.boundAtHeldFrame;
        const bool boundLately = bound + BOUND_WITHIN >= count;
        // Has the texture's source moved? A panel bound lately: by the stamp its bind read (no load here). Another:
        // by a load of its own, now and then.
        bool moved = !state.sourceAsked;
        if (boundLately) {
            moved = moved || state.stampAtBind != state.sourceStamp;
        } else if (!moved && count % UNBOUND_LOOK_EVERY == 0) {
            moved = state.texture->getSharedSurfaceSourceStamp() != state.sourceStamp;
        }
        if (moved) {
            // a TRY of the texture's lock, with an EMPTY pointer handed in: what comes back in it is the pair of
            // this moment
            std::shared_ptr<SharedSurfaceSource> named;
            uint32_t stamp = 0;
            if (state.texture->tryGetSharedSurfaceSource(named, stamp)) {
                state.source.swap(named);
                state.sourceStamp = stamp;
                state.sourceAsked = true;
                // NOTHING OF WHAT WAS NAMED BEFORE STAYS, also when the same source is named again (a panel that
                // came back from the spare panels shows another page): the picture in the own image, the image,
                // the surfaces taken in. Holds that are out keep their own pointers and go back as their frames
                // finish.
                state.pictureWhole = false;
                state.object->dropImage();
                retireImports(&context, state);
                ++counts.sourcesNamed;
                // `named` now holds the source before: let go here, outside the texture's lock. If it is that
                // source's last pointer, the source is closed and empty (VKPanelHolds.h, giveBackFinished).
            } else {
                ++counts.sourceBusy;   // the source it had is kept for this frame, and asked again at the next
            }
        }
        state.wantsPicture = boundLately && state.source;
        after = state.holds.counts();
        counts.givenBack += after.givenBack - before.givenBack;
        counts.giveBacksBusy += after.giveBacksBusy - before.giveBacksBusy;
        counts.mostFramesAHoldWasOut = std::max(counts.mostFramesAHoldWasOut, after.mostFramesOut);
    }
    // THEN the frame's copies, PANEL_COPIES_A_FRAME at most, the panels in turn from the one after the last copied.
    // Once the frame's copies are used up no source is asked: a picture not copied stays with its source.
    copyAllowance.beginFrame();
    const size_t panels = registry.size();
    for (size_t step = 0; step < panels; ++step) {
        const size_t index = (copyTurn + step) % panels;
        PanelState& state = *registry[index];
        if (!state.wantsPicture) {
            continue;
        }
        if (!copyAllowance.room()) {
            ++counts.picturesLeftForLater;   // (a panel that wanted one was not asked; it may have had none)
            break;
        }
        before = state.holds.counts();
        uint32_t hold = 0;
        void* ioSurface = nullptr;
        if (state.holds.take(state.source, frame, hold, ioSurface) == PanelHolds::Took::Picture) {
            // (a picture that could not be copied keeps its place until this frame is finished, as any other)
            if (state.object->recordPanelCopy(commands, ioSurface)) {
                state.pictureWhole = true;
                state.pictureStamp = state.sourceStamp;
            }
            copyAllowance.used();   // also when the copy could not be recorded: the making was this frame's work
            copyTurn = index + 1;
        }
        after = state.holds.counts();
        counts.pictures += after.pictures - before.pictures;
        counts.takesBusy += after.takesBusy - before.takesBusy;
        counts.noRoom += after.noRoom - before.noRoom;
    }
    if (copyAllowance.usedThisFrame() >= 2) {
        ++counts.framesWithTwoCopies;
    }
    counts.mostCopiesInAFrame = std::max(counts.mostCopiesInAFrame, copyAllowance.usedThisFrame());
    lock.unlock();
    reportCounts();
}

// The 3D view's thread, ONCE, last in its shutdown: after the last frame handed over was waited for and noted
// finished (as emptyTrash, VKLive.h). Every hold whose frame is finished goes back (a try, as ever); what a busy
// source keeps, and holds of a frame never finished, stay out and go with the process. No more panel is polled.
// THE TRY THAT MISSES IS COUNTED AND SAID (security's MUST, 11-24): a panel texture ending on another thread at
// this instant holds the lock; nothing is waited for and nothing is tried again, and that quit's counts say nothing
// about a leak. TWO LOG LINES for the quit rows: the first here, always; the second from the trash, as its last
// entry of this call, so it is printed only when the caller's emptyTrash has destroyed the images retired here.
void VKTexture::endPanels(const vkutil::Context& context) {
    std::unique_lock<std::mutex> lock(registryMutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        ++counts.endMisses;
        qInfo().nospace() << "Vulkan panels at the end: the list was busy (a panel's texture was ending on another thread), so"
                             " nothing was given back: end misses " << counts.endMisses << "; this quit's counts are not to be judged";
        return;
    }
    registry.insert(registry.end(), newStates.begin(), newStates.end());
    newStates.clear();
    const uint64_t finished = lastFinishedFrame();
    uint64_t stillOut = 0;
    for (PanelState* state : registry) {
        const PanelHolds::Counts before = state->holds.counts();
        const uint32_t out = state->holds.giveBackFinished(finished);
        const PanelHolds::Counts after = state->holds.counts();
        counts.givenBack += after.givenBack - before.givenBack;
        counts.giveBacksBusy += after.giveBacksBusy - before.giveBacksBusy;
        stillOut += out;
        if (out == 0) {
            state->source.reset();
        }
        state->pictureWhole = false;
        retireImports(&context, *state);
    }
    lock.unlock();
    qInfo().nospace() << "Vulkan panels at the end: end misses " << counts.endMisses << "; pictures taken " << counts.pictures
                      << ", given back " << counts.givenBack << ", still out " << stillOut << " (give-backs answered busy "
                      << counts.giveBacksBusy << "); surfaces taken in " << counts.imports << ", retired " << counts.importsRetired
                      << ", destroyed so far " << counts.importsDestroyed << "; frame " << frameNumber() << ", last finished "
                      << finished << " (when they differ, what was retired here stays in the trash and goes with the device)";
#if defined(Q_OS_WIN)
    // once, after the retires above, so a quit's log holds the 0-wanted Windows counts (security, 11-28)
    sayWindowsCounts("at the end");
#endif
    destroyLater([] {
        qInfo().nospace() << "Vulkan panels at the end: the trash was emptied: surfaces taken in " << counts.imports << ", retired "
                          << counts.importsRetired << ", destroyed " << counts.importsDestroyed;
    });
}

#endif
