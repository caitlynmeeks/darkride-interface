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

#include <gpu/Texture.h>
#include <vk/Context.h>

#include <vector>

namespace gpu { namespace vk {

// the Vulkan format for a texel format; VK_FORMAT_UNDEFINED when this backend has none yet
VkFormat evalFormat(const Element& element);
VkImageAspectFlags evalAspect(VkFormat format);

class VKTexture : public GPUObject {
public:
    // null when the texture's format or shape isn't covered yet (the reason is logged once per format)
    // A texture drawn into gets an empty image; one with stored texels gets them copied in, through a set-up command
    // buffer of its own that is waited for (so: never inside a frame's timing; fine for the lab's first replay).
    static VKTexture* sync(const vkutil::Context& context, const Texture& texture);
    // LAB: a colour target a saved frame reads but never draws: its image at real size, every mip and layer, all zeros.
    // Also what a texture gets whose saved frame holds no readable texels (flat, cube or 3D): OpenGL's replay gives it
    // storage of its real shape that is never written
    static VKTexture* syncCleared(const vkutil::Context& context, const Texture& texture);
    // how many stored textures were given their texels, how many bytes, and how many were refused, since the start
    // (zeroed: no readable texels in the saved frame, so an image of the real shape, all zeros)
    struct StoredStats { uint32_t made { 0 }, refused { 0 }, zeroed { 0 }; uint64_t bytes { 0 }; };
    static const StoredStats& storedStats();
    ~VKTexture() override;

    // the view of one layer (an array's slice, a cube's face), as a framebuffer attachment names it
    VkImageView layerView(uint32_t layer);
    // the view a shader samples: of this shape (flat, array, cube, cube array), depth alone for a depth-stencil image;
    // null when the image can't be seen in that shape
    VkImageView sampleView(VkImageViewType type);
    // moves the whole image to a layout, when it isn't in it (recorded into commands, outside any rendering)
    void toLayout(VkCommandBuffer commands, VkImageLayout layout);

    const vkutil::Context& context;
    VkImage image { VK_NULL_HANDLE };
    VmaAllocation allocation { VK_NULL_HANDLE };
    VkFormat format { VK_FORMAT_UNDEFINED };
    VkImageAspectFlags aspect { 0 };
    VkExtent2D extent { 0, 0 };
    uint32_t layers { 1 };
    uint32_t mips { 1 };
    bool cube { false };
    bool volume { false };   // a 3D image (one layer; read through a 3D view only)
    VkSampleCountFlagBits samples { VK_SAMPLE_COUNT_1_BIT };
    VkImageLayout layout { VK_IMAGE_LAYOUT_UNDEFINED };

private:
    explicit VKTexture(const vkutil::Context& context) : context(context) {}
    static VKTexture* syncStored(const vkutil::Context& context, const Texture& texture);
    std::vector<VkImageView> _layerViews;
    VkImageView _sampleViews[VK_IMAGE_VIEW_TYPE_CUBE_ARRAY + 1] {};
};

} }
