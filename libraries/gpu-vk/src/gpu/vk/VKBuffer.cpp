//
//  VKBuffer.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKBuffer.h"

#include <gpu/Context.h>

#include <QtCore/QDebug>

#include <algorithm>
#include <cstring>

using namespace gpu;
using namespace gpu::vk;

VKBuffer* VKBuffer::sync(const vkutil::Context& context, const Buffer& buffer) {
    if (VKBuffer* made = Backend::getGPUObject<VKBuffer>(buffer)) {
        return made;
    }
    const Sysmem& bytes = buffer.getSysmem();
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
    if (_texelView != VK_NULL_HANDLE) {
        vkDestroyBufferView(context.device, _texelView, nullptr);
    }
    vkutil::destroyBuffer(context, buffer);
}
