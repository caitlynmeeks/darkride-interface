//
//  VKTexture.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  A gpu::Texture's image on the Vulkan device (LAB: team/rendering/VULKAN-BENCH-M1.md). First cut: the images a
//  framebuffer draws into (one mip; layers for arrays and cube faces), with one view per layer made when first asked.
//  Second cut: a texture that carries stored texels (from a file: a material's maps, a sky) gets every stored mip,
//  copied once when the image is made.
//
#pragma once

#include <string>
#include <gpu/Texture.h>
#include <vk/Context.h>

#include "VKWritten.h"

#include <functional>
#include <vector>

namespace gpu { namespace vk {

// What a whole new image is first filled with (recordFirstContents): the pass's clear value where the image can be
// drawn into; one texel's four bytes where it cannot (zeros = every byte 0, any plain format).
struct FirstFill {
    VkClearValue clear {};
    uint8_t texel[4] { 0, 0, 0, 0 };
    bool zeros { true };
};
// since the start: whole new images given their first contents by passes, by one buffer copy (and its bytes), and
// images left without because neither way could be recorded (never expected)
// copyBytes: texel bytes written by copies. copyNsMax: the longest single recording of one (the cut and the copy
// command; nothing is allocated or filled for zeros). deferred: copies that waited for a later frame (the frame's byte
// allowance, VKWritten.h). Never expected: overCap (of the refused: more texel bytes than FIRST_COPY_REFUSE_BYTES),
// viewsNotMade (a layer's attachment view could not be made: VKTexture::layerView).
struct FirstContentsCounts {
    uint64_t byPass { 0 };
    uint64_t byCopy { 0 };
    uint64_t copyBytes { 0 };
    uint64_t copyNsMax { 0 };
    uint64_t deferred { 0 };
    uint64_t refused { 0 };
    uint64_t overCap { 0 };
    uint64_t viewsNotMade { 0 };
};
FirstContentsCounts firstContentsCounts();
// The shared zero source (VKWritten.h, ZERO_SOURCE_BYTES): the backend makes it at its start and names it here; null
// at its end. It must hold zeros in every byte, never be written after, and outlive every recording that names it.
// THE NAME IS THE PROCESS'S (one device is live in a process, as VKLive.h's frame number and trash): a second
// backend's end un-names the first's source (zeros copies are then refused and counted: it fails safe). If two
// devices are ever live at once the name must move to the context.
void setFirstContentsZeroSource(VkBuffer buffer, uint64_t bytes);
// First contents of a WHOLE new image (every level, every layer and depth slice), recorded into 'commands': the image
// goes from UNDEFINED to finalLayout with every texel written. The way is VKWritten.h's firstWayFor(the image's usage).
// 'after' is what must be destroyed once the recording has RUN (the pass's views, or the copy's buffer): the caller
// calls it after a waited submit, or hands it to destroyLater. False = nothing was recorded and the image is unwritten.
bool recordFirstContents(const vkutil::Context& context, VkCommandBuffer commands, VkImage image, const VkImageCreateInfo& info,
                         VkImageAspectFlags aspect, const FirstFill& fill, VkImageLayout finalLayout, std::function<void()>& after);

// the Vulkan format for a texel format; VK_FORMAT_UNDEFINED when this backend has none yet
VkFormat evalFormat(const Element& element);
// What a log line may say of a texture's address: the file name alone (the rule is at its definition in
// VKTexture.cpp). EVERY line in this library that names a texture goes through it; grep for 'source()' in both its
// forms, '.source()' and '->source()', before adding one (security, 11-19: two lines of the draw path were missed).
std::string fileNameOnly(const std::string& source);
VkImageAspectFlags evalAspect(VkFormat format);

#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
struct PanelState;   // what a panel's object keeps (VKExternalTexture.cpp; the Mac with Qt 6)
#endif

class VKTexture : public GPUObject {
public:
    // null when the texture's format or shape isn't covered yet (the reason is logged once per format)
    // A texture drawn into gets an empty image; one with stored texels gets them copied in, through a set-up command
    // buffer of its own that is waited for (so: never inside a frame's timing; fine for the lab's first replay).
    static VKTexture* sync(const vkutil::Context& context, const Texture& texture);
    // (First contents, 11-21: a flat one is made and NOT written: it reads the zeros stand-in until a pass first draws
    // into it; a cube or a 3D one gets zeros over every texel by one buffer copy. No clear command.)
    // LAB: a colour target a saved frame reads but never draws: its image at real size, every mip and layer, all zeros.
    // Also what a texture gets whose saved frame holds no readable texels (flat, cube or 3D): OpenGL's replay gives it
    // storage of its real shape that is never written
    // deferred (when given): set true when null was handed back ONLY because this frame's allowance of first-contents
    // copy bytes is used up (live; VKWritten.h): the texture is to be asked for again in a later frame, not refused.
    static VKTexture* syncCleared(const vkutil::Context& context, const Texture& texture, bool* deferred = nullptr);
    // how many stored textures were given their texels, how many bytes, and how many were refused, since the start
    // (zeroed: no readable texels in the saved frame, so an image of the real shape, all zeros)
    // madeAgain: of the made, a texture made anew from a larger mip that arrived (sync). notYet: asks that found a
    // live texture's texels not arrived (one a texture a frame at most). viewsMadeAgain: views sent to the trash by
    // generateMips' first fill of a texture (it stands still once every such texture had its first fill).
    // newest: the last one made, file name alone and its mip, kept ONLY while setStoredNames(true) (the diagnostic
    // line's switch; security's ask of 11-18: a line that shows when an avatar's own textures land).
    struct StoredStats {
        uint32_t made { 0 }, refused { 0 }, zeroed { 0 }, madeAgain { 0 }, notYet { 0 }, viewsMadeAgain { 0 };
        uint64_t bytes { 0 }, lastBytes { 0 };
        std::string newest;
    };
    static const StoredStats& storedStats();
    static void setStoredNames(bool on);
    // security, 11-19: the file-name rule of this file's log lines held against five made-up addresses; one PASS /
    // FAIL line, once, before the first stored texture is made (sync calls it)
    static void fileNameCheck();
    ~VKTexture() override;

#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    // A PANEL'S PICTURES (the Mac with Qt 6; VKExternalTexture.cpp has the rules). A texture of another context's
    // pictures (TextureUsageType::EXTERNAL) never goes through sync: the draw's bind asks bindPanel EVERY time.
    // bindPanel: the object to read (it holds a whole picture of the source the texture names at this moment), or
    // null: the see-through stand-in is drawn. `made` is the texture's object when it has one; a first bind makes it.
    static VKTexture* bindPanel(const vkutil::Context& context, const Texture& texture, VKTexture* made);
    // VKBackend::beginFrame, before any draw: holds whose frames are finished go back, and each panel bound lately
    // gets its newest picture copied in (recorded into commands). Waits for nothing.
    static void pollPanels(const vkutil::Context& context, VkCommandBuffer commands, bool newFrame);
    // the 3D view's thread, once, last in its shutdown after the last frame was noted finished
    static void endPanels(const vkutil::Context& context);
    // since the start (the 3D view's thread reads them). Expected to stand still: noRoom, looksSkipped, sourceBusy,
    // importsFailed, ownImagesNotMade, deathsFoundBusy; one log line names them when they move. takesBusy and
    // giveBacksBusy move now and then in a healthy run (two threads trying one lock at the display's rate).
    struct PanelCounts {
        uint32_t panels { 0 };               // states alive now
        uint64_t pictures { 0 };             // taken from a source
        uint64_t copies { 0 };               // recorded into an own image
        uint64_t givenBack { 0 };
        uint64_t takesBusy { 0 };
        uint64_t giveBacksBusy { 0 };
        uint64_t noRoom { 0 };
        uint64_t looksSkipped { 0 };
        uint64_t sourceBusy { 0 };
        uint64_t sourcesNamed { 0 };         // a texture's source seen changed (or first seen)
        uint64_t imports { 0 };
        uint64_t importsRetired { 0 };
        uint64_t importsFailed { 0 };
        uint64_t ownImages { 0 };
        uint64_t ownImagesNotMade { 0 };
        uint64_t bindsWithoutPicture { 0 };  // binds that drew the stand-in
        // for the timing rows; each written only where its event happens (no clock is read in a frame that takes
        // in no surface and makes no own image)
        uint64_t picturesLeftForLater { 0 }; // looks that ended with the frame's copies used up (PANEL_COPIES_A_FRAME)
        uint64_t framesWithTwoCopies { 0 };  // frames that recorded two copies or more
        uint32_t mostCopiesInAFrame { 0 };
        uint64_t importNsSum { 0 };          // taking a surface in as an image: the time of the making, and the longest
        uint64_t importNsMax { 0 };
        uint64_t ownImageNsSum { 0 };        // making an own image: the same
        uint64_t ownImageNsMax { 0 };
        uint64_t mostFramesAHoldWasOut { 0 };
        uint64_t deathsFoundBusy { 0 };      // an object's death that found the list's lock held and waited for it
        // for the quit rows (endPanels' two log lines print them)
        uint64_t importsDestroyed { 0 };     // retired surface images the trash has destroyed
        uint64_t endMisses { 0 };            // endPanels found the list's lock held: nothing was given back (0 or 1)
    };
    static const PanelCounts& panelCounts();
#endif

    // the view of one layer (an array's slice, a cube's face), as a framebuffer attachment names it. NULL when there
    // is no such layer or the view could not be made (counted, asked again at the next use): a pass given a null view
    // writes nothing, so no caller may mark the layer written from it (VKWritten.h, markWhenViewed).
    VkImageView layerView(uint32_t layer);
    // the view a shader samples: of this shape (flat, array, cube, cube array), depth alone for a depth-stencil image;
    // null when the image can't be seen in that shape
    VkImageView sampleView(VkImageViewType type);
    // moves the whole image to a layout, when it isn't in it (recorded into commands, outside any rendering)
    void toLayout(VkCommandBuffer commands, VkImageLayout layout);
    // Batch::generateTextureMips: every level below the first filled from the one above it, each layer, with a
    // linear filter (recorded into commands, outside any rendering); the image ends readable by a shader. False when
    // the image has one level, several samples, no colour, or a format the device can't filter in a copy.
    bool generateMips(VkCommandBuffer commands);

    const vkutil::Context& context;
    VkImage image { VK_NULL_HANDLE };
    VmaAllocation allocation { VK_NULL_HANDLE };
    VkFormat format { VK_FORMAT_UNDEFINED };
    VkImageAspectFlags aspect { 0 };
    VkExtent2D extent { 0, 0 };
    uint32_t layers { 1 };
    uint32_t mips { 1 };
    // the levels a shader's view shows. A drawn-into image is made with every level its texture names, but only
    // level 0 is ever drawn: the rest hold nothing until generateMips fills them, so the view shows one level until
    // then (0 = all of them, every other kind of image)
    uint32_t sampledMips { 0 };
    bool cube { false };
    bool volume { false };   // a 3D image (one layer; read through a 3D view only)
    // a flat texture with no stored texels (syncCleared): until it is first drawn into, a shader reading it gets the
    // ZEROS stand-in (0, 0, 0, 0), not the unbound unit's black with full alpha. Also set on an object with NO image
    // whose texture was to be given zeros and was refused or waits for a later frame: the same stand-in answers.
    bool readsZeros { false };
    VkSampleCountFlagBits samples { VK_SAMPLE_COUNT_1_BIT };
    VkImageLayout layout { VK_IMAGE_LAYOUT_UNDEFINED };
    // which layers hold contents written over their whole extent (VKWritten.h has the rule). Unset for every layer
    // of a new object; set by the fill or copy an image is made with, a pass begun with a clear on load over the
    // whole layer, a copy or resolve into the whole layer.
    WrittenLayers written;
    // the layers a view of this shape covers
    uint32_t layersOf(VkImageViewType type) const {
        return (type == VK_IMAGE_VIEW_TYPE_2D_ARRAY || type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) ? layers
            : type == VK_IMAGE_VIEW_TYPE_CUBE ? 6 : 1;
    }
    // may a view of this shape be read: every layer it covers is written (one compare once all are)
    bool readableAs(VkImageViewType type) const { return written.written(0, layersOf(type)); }
    // its file name was put in the report's list of textures fed a stand-in by their layers (once a texture's object)
    bool standInNamed { false };
    // the frame in which a clear of its unwritten layers was tried and a layer's view could not be made
    // (VKBackend::clearUnwrittenLayers: the next try waits 30 frames, the stand-in answers meanwhile)
    uint64_t clearTriedAtFrame { UINT64_MAX };   // (no frame: a tool counts none, and frame 0 must not read as tried)
    // a stored texture's first mip in the image (0 = its largest), and the frame it was last looked at for a larger
    // one (VKTexture::sync, live only)
    uint16_t firstMip { 0 };
    uint64_t checkedAtFrame { 0 };
    // A stored texture's object with NO image (syncStored): refused for good, or (live) its texels had not arrived
    // when it was asked for in frame askedAtFrame. Such an object's layout stays VK_IMAGE_LAYOUT_UNDEFINED, which
    // is what a draw's bind tests before it reads a view: it reads the stand-in.
    bool refused { false };
    uint64_t askedAtFrame { 0 };
    bool hasImage() const { return image != VK_NULL_HANDLE; }
    // A texture's object only when it HAS an image, else null: for every place that takes a texture's object as a
    // framebuffer's picture (a target to make readable, clear, resolve or copy from). A stored texture set as an
    // attachment before its texels arrive has an object with no image; those places then see "not made".
    static VKTexture* imageOf(const Texture& texture);
    // For the draw's bind, which finds this object in the texture's GPU-object place: true when the bind must go
    // through VKTexture::sync again and use what it hands back: texels not arrived and not yet asked for in this
    // frame, or an image made from a smaller mip (sync then looks for a larger one every 30 frames). One or two
    // integer compares; false for every drawn-into image and every stored one made from its largest mip.
    bool wantsSync(uint64_t frame) const { return hasImage() ? firstMip > 0 : (!refused && askedAtFrame != frame); }

private:
    explicit VKTexture(const vkutil::Context& context) : context(context) {}
    static VKTexture* syncStored(const vkutil::Context& context, const Texture& texture);
    // the image and its views go to the trash (a frame in flight may still read them) and the object has no image
    void dropImage();
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    bool ensurePanelImage(uint32_t width, uint32_t height);
    bool recordPanelCopy(VkCommandBuffer commands, void* ioSurface);
    void panelObjectDied();
#endif
    std::vector<VkImageView> _layerViews;
    VkImageView _sampleViews[VK_IMAGE_VIEW_TYPE_CUBE_ARRAY + 1] {};
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
public:
    // A panel's object only. THE LAST MEMBER, on purpose (performance's row A7): every member above keeps the offset
    // it has without panels, so a texture's bind reads the same cache lines as before on the Mac too.
    PanelState* panel { nullptr };
#endif
};

} }
