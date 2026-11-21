//
//  VKBuffer.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  A gpu::Buffer's bytes on the Vulkan device (LAB: team/rendering/VULKAN-BENCH-M1.md). First cut, for a saved frame:
//  the buffer's bytes are copied once, when the buffer is first met, into memory the CPU writes straight into. One
//  kind serves every use (vertices, indices, uniform blocks, texture buffers). What a client needs later: the
//  engine's page updates (a changed buffer copied again, off the frame's own copy).
//
#pragma once

#include <gpu/Buffer.h>
#include <vk/Context.h>

namespace gpu { namespace vk {

class VKBuffer : public GPUObject {
public:
    // null only when the device has no memory for it
    static VKBuffer* sync(const vkutil::Context& context, const Buffer& buffer);
    ~VKBuffer() override;

    // the whole buffer read as four floats a texel (how the Mac's shader dialect reads a resource buffer)
    VkBufferView texelView();

    const vkutil::Context& context;
    vkutil::Buffer buffer;
    VkDeviceSize size { 0 };   // the gpu::Buffer's bytes (the Vulkan buffer is never empty)
    Stamp stamp { 0 };         // the render copy's stamp when this was made (it changes with the size)

private:
    explicit VKBuffer(const vkutil::Context& context) : context(context) {}
    VkBufferView _texelView { VK_NULL_HANDLE };
};

// every use a gpu::Buffer or the backend's own per-frame memory is put to
static const VkBufferUsageFlags ALL_BUFFER_USES = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT
    | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

} }
