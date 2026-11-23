//
//  VKBuffer.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKBuffer.h"

#include <gpu/Context.h>
#include "VKLive.h"

#include <QtCore/QDebug>

#include <algorithm>
#include <cstring>

using namespace gpu;
using namespace gpu::vk;

// A gpu::Buffer's render copy and its changed pages are for its backends' objects (gpu/Buffer.h names VKBuffer a
// friend beside the OpenGL ones). Both are read on the render thread only, as OpenGL's buffer objects read them.

VKBuffer* VKBuffer::sync(const vkutil::Context& context, const Buffer& buffer) {
    // live (the client): the render copy, as the OpenGL backend reads it; else (a saved frame) the buffer's own bytes
    const bool live = isLive();
    const Sysmem& bytes = live ? buffer._renderSysmem : buffer.getSysmem();
    if (VKBuffer* made = Backend::getGPUObject<VKBuffer>(buffer)) {
        if (!live) {
            return made;
        }
        if (made->stamp == bytes.getStamp()) {
            PageManager& pages = buffer._renderPages;
            if (pages._flags & PageManager::DIRTY) {
                // the changed pages copied again. The frame handed over last has finished (the display path waits for
                // it before it records), and draws recorded earlier in this frame that read the buffer read what it
                // holds when the frame runs, as OpenGL's buffer update between two draws of a batch does not: a
                // known difference from OpenGL
                Size offset = 0, size = 0, currentPage = 0;
                const Byte* data = bytes.readData();
                while (pages.getNextTransferBlock(offset, size, currentPage)) {
                    // whole pages come back, so the last block can reach past the buffer's own bytes: the copy
                    // stops at made->size (the bytes the source holds), not at the rounded-up Vulkan size
                    if (offset < made->size) {
                        memcpy(static_cast<uint8_t*>(made->buffer.mapped) + offset, data + offset,
                               std::min<VkDeviceSize>(size, made->size - offset));
                    }
                }
                pages._flags &= ~PageManager::DIRTY;
            }
            return made;
        }
        // its size changed: another buffer (the old one goes when setGPUObject replaces it, through the trash)
    }
    const VkDeviceSize size = bytes.getSize();
    // never empty, and whole texels for the texture-buffer reading
    const VkDeviceSize allocated = std::max<VkDeviceSize>((size + 15) & ~(VkDeviceSize)15, 16);
    VKBuffer* made = new VKBuffer(context);
    if (!vkutil::createBuffer(context, allocated, ALL_BUFFER_USES, vkutil::BufferAccess::CPU_WRITES, made->buffer) || !made->buffer.mapped) {
        qWarning() << "VK buffer not made:" << (qulonglong)allocated << "bytes";
        delete made;
        return nullptr;
    }
    memset(made->buffer.mapped, 0, allocated);
    if (size > 0) {
        memcpy(made->buffer.mapped, bytes.readData(), size);
    }
    made->size = size;
    made->stamp = bytes.getStamp();
    if (live) {
        buffer._renderPages._flags &= ~PageManager::DIRTY;   // everything was just copied
    }
    Backend::setGPUObject(buffer, made);
    return made;
}

VkBufferView VKBuffer::texelView() {
    if (_texelView == VK_NULL_HANDLE) {
        VkBufferViewCreateInfo info { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
        info.buffer = buffer.buffer;
        info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        info.range = VK_WHOLE_SIZE;
        vkCreateBufferView(context.device, &info, nullptr, &_texelView);
    }
    return _texelView;
}

namespace gpu { namespace vk { void noteDeviceObjectDied(); } }

VKBuffer::~VKBuffer() {
    noteDeviceObjectDied();
    const vkutil::Context* device = &context;
    const VkBufferView view = _texelView;
    vkutil::Buffer dead = buffer;
    destroyLater([device, view, dead]() mutable {
        if (view != VK_NULL_HANDLE) {
            vkDestroyBufferView(device->device, view, nullptr);
        }
        vkutil::destroyBuffer(*device, dead);
    });
}
