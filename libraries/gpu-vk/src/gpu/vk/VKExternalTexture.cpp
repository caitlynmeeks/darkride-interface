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

#include <gpu/Context.h>

#include <QtCore/QDebug>

#include <dispatch/dispatch.h>
// the structure that names a shared surface to Vulkan, by its extension's own names: this file is compiled without
// the platform define (libraries/vk has it for volk's table), so vulkan.h did not take vulkan_metal.h in
#include <vulkan/vulkan_metal.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <vector>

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
    // the shared surfaces taken in as Vulkan images, by identity
    struct Import {
        uint32_t surfaceId { 0 };
        IOSurfaceRef surface { nullptr };   // retained by this file while the image lives
        VkImage image { VK_NULL_HANDLE };
        VkDeviceMemory memory { VK_NULL_HANDLE };
        bool read { false };                // moved to the layout it is copied from
    };
    std::array<Import, 4> imports;
    // when a draw last bound the texture, each in its own count: in a new frame, and in a present that showed a
    // held frame again (so "bound lately" does not depend on how many presents show one frame)
    uint64_t boundAtFrame { 0 };
    uint64_t boundAtHeldFrame { 0 };
};

} }

namespace {

const VkFormat PANEL_FORMAT = VK_FORMAT_B8G8R8A8_UNORM;   // the shared surfaces are 'BGRA'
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

void retireImports(const vkutil::Context* device, PanelState& state) {
    for (auto& taken : state.imports) {
        retireImport(device, taken);
    }
}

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
        blit.srcOffsets[1] = { std::max(1, w >> (level - 1)), std::max(1, h >> (level - 1)), 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1 };
        blit.dstOffsets[1] = { std::max(1, w >> level), std::max(1, h >> level), 1 };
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

// One line when a count that should stand still has moved, AT MOST ONCE IN TEN SECONDS: a log write on the 3D
// view's thread, so never more. Takes and give-backs skipped busy are printed in it but do not start it: two threads
// trying one lock at the display's rate miss now and then in a healthy run.
void reportCounts() {
    static uint64_t lastSum = 0;
    static std::chrono::steady_clock::time_point lastAt;
    const uint64_t died = deathsFoundBusy.load(std::memory_order_relaxed);
    const uint64_t notExpected = counts.noRoom + counts.looksSkipped + counts.sourceBusy + counts.importsFailed + counts.ownImagesNotMade
        + died;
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
    destroyLater([] {
        qInfo().nospace() << "Vulkan panels at the end: the trash was emptied: surfaces taken in " << counts.imports << ", retired "
                          << counts.importsRetired << ", destroyed " << counts.importsDestroyed;
    });
}

#endif
