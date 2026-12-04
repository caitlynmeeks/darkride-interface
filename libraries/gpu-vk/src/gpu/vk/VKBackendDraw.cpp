//
//  VKBackendDraw.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  What a draw needs beyond its pipeline (LAB: team/rendering/VULKAN-BENCH-M1.md): the batch's vertex and index
//  buffers, the camera and object transforms, uniform buffers and textures in descriptor sets, and the draw itself.
//
#include "VKBackend.h"
#include "VKLive.h"

#include "VKBuffer.h"
#include "VKFileRelease.h"
#include "VKShader.h"
#include "VKTexture.h"

#include <gpu/Pipeline.h>
#include <gpu/ShaderConstants.h>
#include <gpu/TextureTable.h>

#include <QtCore/QDebug>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>

using namespace gpu;
using namespace gpu::vk;

// LAB (performance, 11-14): see VKBackend::Stage. One of these stands around a stage's work; with the clocks off it
// reads no clock. A stage inside another is taken out of the outer one's time.
struct VKBackend::StageClock {
    StageClock(VKBackend& backend, Stage stage) : _backend(backend._stageClocksOn ? &backend : nullptr), _stage(stage) {
        if (_backend) {
            _parent = _backend->_stageOpen;
            _backend->_stageOpen = this;
            _start = std::chrono::steady_clock::now();
        }
    }
    ~StageClock() { stop(); }
    void stop() {
        if (_backend) {
            const uint64_t elapsed = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - _start).count();
            _backend->_stageTimes.ns[_stage] += elapsed > _inside ? elapsed - _inside : 0;
            ++_backend->_stageTimes.calls[_stage];
            if (_parent) {
                _parent->_inside += elapsed;
            }
            _backend->_stageOpen = _parent;
            _backend = nullptr;
        }
    }
    VKBackend* _backend;
    Stage _stage;
    StageClock* _parent { nullptr };
    uint64_t _inside { 0 };
    std::chrono::steady_clock::time_point _start;
};

// Descriptor sets are made again every frame (level 0). Keeping them across frames (levels 1 and 2 of the code below)
// is its own design item and entry (the master plan's sections 5 to 7); until then the level is a constant.
// A kept set that was written with a stand-in for an unwritten layer must also be made again once that layer is
// written (VKBackend::bindDescriptorSets' test of VKTexture::readableAs), beside the rule at VKTexture::sync.
int gpu::vk::keepSetsLevel() {
    return 0;
}

bool gpu::vk::keepSets() {
    return keepSetsLevel() >= 1;
}

static std::atomic<uint64_t> deviceObjectsDied { 0 };
void gpu::vk::noteDeviceObjectDied() {
    ++deviceObjectsDied;
}
namespace gpu { namespace vk {
uint64_t deviceObjectDeaths() {
    return deviceObjectsDied.load();
}
} }

void VKBackend::dropKeptSets() {
    if (_keptPool != VK_NULL_HANDLE) {
        vkResetDescriptorPool(_context->device, _keptPool, 0);
    }
    _keptSets.clear();
    _keptSetsByHash.clear();
    for (const auto& view : _keptViews) {
        vkDestroyBufferView(_context->device, view.second, nullptr);
    }
    _keptViews.clear();
    _keptDropWanted = false;
    ++_keptDrops;
}

static const VkDeviceSize SCRATCH_BYTES = 32 * 1024 * 1024;
static const VkDeviceSize ZEROS_BYTES = 64 * 1024;
// (the first-contents zero source is a buffer of its own, VKWritten.h's ZERO_SOURCE_BYTES: a copy's source only)

VKBackend::VKBackend(const vkutil::Context* context) : _context(context), _pipelines(new VKPipelineCache(*context)) {
    armFileRelease(this);   // VKFileRelease.h: the texture cache's open files are let go on its thread while this backend lives
    // Vulkan's clip depth runs 0..1: the engine's reversed depth then stores what OpenGL stores from -1..1 on the Mac
    depthClipZeroToOne = true;
    bool ok = vkutil::createBuffer(*context, SCRATCH_BYTES, ALL_BUFFER_USES, vkutil::BufferAccess::CPU_WRITES, _scratch)
        && vkutil::createBuffer(*context, ZEROS_BYTES, ALL_BUFFER_USES, vkutil::BufferAccess::CPU_WRITES, _zeros);
    if (ok && _zeros.mapped) {
        memset(_zeros.mapped, 0, ZEROS_BYTES);
        VkBufferViewCreateInfo view { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
        view.buffer = _zeros.buffer;
        view.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        view.range = VK_WHOLE_SIZE;
        ok = vkCreateBufferView(context->device, &view, nullptr, &_zerosView) == VK_SUCCESS;
    }
    const VkDescriptorPoolSize sizes[] {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 65536 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 131072 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 32768 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32768 },
    };
    VkDescriptorPoolCreateInfo pool { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pool.maxSets = SET_POOL_SETS;
    pool.poolSizeCount = 4;
    pool.pPoolSizes = sizes;
    ok = ok && vkCreateDescriptorPool(context->device, &pool, nullptr, &_descriptorPool) == VK_SUCCESS;
    if (keepSets()) {
        const VkDescriptorPoolSize keptSizes[] {
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 65536 },
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, SET_POOL_SETS },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 131072 },
            { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 32768 },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32768 },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, SET_POOL_SETS },
        };
        pool.poolSizeCount = 6;
        pool.pPoolSizes = keptSizes;
        ok = ok && vkCreateDescriptorPool(context->device, &pool, nullptr, &_keptPool) == VK_SUCCESS;
    }
    // The first-contents zero source (VKWritten.h): made once here, zero-filled once, never written again, a copy's
    // source and nothing else, freed at this backend's end (after the last frame, as the frame's own memory).
    if (vkutil::createBuffer(*context, ZERO_SOURCE_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vkutil::BufferAccess::CPU_WRITES, _zeroSource)
        && _zeroSource.mapped) {
        memset(_zeroSource.mapped, 0, ZERO_SOURCE_BYTES);
        setFirstContentsZeroSource(_zeroSource.buffer, ZERO_SOURCE_BYTES);
    } else {
        ok = false;   // without it every zeros copy is refused and counted (the stand-ins answer)
    }
    if (!ok) {
        qWarning() << "VK backend: its own buffers or descriptor pool could not be made";
    }
}

VKBackend::~VKBackend() {
    stopFileRelease(this);   // VKFileRelease.h: first of all, before anything of the device goes; it waits for the thread when this was the last armed backend
    if (!_context) {
        return;
    }
    setFirstContentsZeroSource(VK_NULL_HANDLE, 0);   // nothing records a copy from it after this
    if (deviceIsLost()) {
        return;   // a device seen lost is asked nothing, not even a destroy: what it held goes with the process
    }
    resetState();
    _seenTargets.clear();
    const VkDevice device = _context->device;
    for (VkBufferView view : _frameViews) {
        vkDestroyBufferView(device, view, nullptr);
    }
    for (auto& entry : _standIns) {
        vkDestroyImageView(device, entry.second.view, nullptr);
        vkutil::destroyImageCounted(_context->allocator, entry.second.image, entry.second.allocation);
    }
    for (auto& entry : _samplers) {
        vkDestroySampler(device, entry.second, nullptr);
    }
    if (_zerosView != VK_NULL_HANDLE) {
        vkDestroyBufferView(device, _zerosView, nullptr);
    }
    if (_descriptorPool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device, _descriptorPool, nullptr);
    }
    for (const auto& view : _keptViews) {
        vkDestroyBufferView(device, view.second, nullptr);
    }
    if (_keptPool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device, _keptPool, nullptr);
    }
    vkutil::destroyBuffer(*_context, _zeroSource);
    vkutil::destroyBuffer(*_context, _zeros);
    vkutil::destroyBuffer(*_context, _scratch);
}

// everything a batch may have set, back to nothing (a frame begins as the first one did)
void VKBackend::resetState() {
    _output.framebuffer.reset();
    _output.formatsKnown = false;
    _pipeline.pipeline.reset();
    _pipeline.stateId = 0;
    _pipeline.programSerial = 0;
    _pipeline.scissorEnable = false;
    {
        // the colour for unfed inputs: nothing is carried over, a frame begins white (as InputState() is)
        _input = InputState();
    }
    _transform = TransformState();
    _uniform = UniformState();
    _resource = ResourceState();
    _batch = BatchState();
    _sets = SetState();
    _scissorSet = { { 0, 0 }, { 0, 0 } };
}

VkDeviceSize VKBackend::scratchWrite(const void* data, VkDeviceSize size, VkDeviceSize alignment) {
    StageClock stageClock(*this, STAGE_SCRATCH);
    alignment = std::max<VkDeviceSize>(alignment, 1);
    const VkDeviceSize offset = (_scratchUsed + alignment - 1) / alignment * alignment;
    if (!_scratch.mapped || offset + size > _scratch.size) {
        ++_drawStats.frameMemoryFull;
        return NO_OFFSET;
    }
    memcpy((uint8_t*)_scratch.mapped + offset, data, size);
    _scratchUsed = offset + size;
    return offset;
}

// A batch's own tables go into this frame's memory once, before its commands: the object transforms (read as a
// texture buffer of four floats a texel, eight texels an object) and the draw call infos (which object a draw reads).
void VKBackend::beginBatch(const Batch& batch) {
    _batch = BatchState();
    _transform.jitter = Vec2(0.0f, 0.0f);
    _sets.dirty[1] = _sets.dirty[2] = true;
    // one copy of the object table serves both dialects: a texture buffer's view for one, a storage buffer's range for the other
    const VkDeviceSize texelAlignment = std::max<VkDeviceSize>(std::max(_context->properties.limits.minTexelBufferOffsetAlignment,
                                                                          _context->properties.limits.minStorageBufferOffsetAlignment), 16);
    if (!batch._objects.empty()) {
        const VkDeviceSize bytes = batch._objects.size() * sizeof(Batch::TransformObject);
        const VkDeviceSize offset = scratchWrite(batch._objects.data(), bytes, texelAlignment);
        if (offset != NO_OFFSET) {
            _batch.objectsOffset = offset;
            _batch.objectsBytes = bytes;
            VkBufferViewCreateInfo info { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
            info.buffer = _scratch.buffer;
            info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
            info.offset = offset;
            info.range = bytes;
            VkBufferView view = VK_NULL_HANDLE;
            if (keepSets()) {
                // the same place in the per-frame memory as a frame before: the same view, so a set that names it is found again
                VkBufferView& kept = _keptViews[std::make_pair(offset, bytes)];
                if (kept == VK_NULL_HANDLE) {
                    vkCreateBufferView(_context->device, &info, nullptr, &kept);
                }
                _batch.objects = kept;
            } else if (vkCreateBufferView(_context->device, &info, nullptr, &view) == VK_SUCCESS) {
                _frameViews.push_back(view);
                _batch.objects = view;
            }
        }
    }
    if (!batch._drawCallInfos.empty()) {
        _batch.drawCallInfos = scratchWrite(batch._drawCallInfos.data(), batch._drawCallInfos.size() * sizeof(Batch::DrawCallInfo), 4);
    }
    if (!batch._instanceDrawCallInfos.empty()) {
        // GPU instancing's inline lists. scratchWrite tests the write against the frame memory's room: with no room
        // the offset stays NO_OFFSET and every drawIndexedInstances of this batch is left out (issueDraw), counted.
        _batch.instanceDrawCallInfos = scratchWrite(batch._instanceDrawCallInfos.data(),
                                                    batch._instanceDrawCallInfos.size() * sizeof(Batch::DrawCallInfo), 4);
    }
    for (const auto& named : batch._namedData) {
        if (!named.second.drawCallInfos.empty()) {
            _batch.namedDrawCallInfos[named.first] = scratchWrite(named.second.drawCallInfos.data(),
                                                                  named.second.drawCallInfos.size() * sizeof(Batch::DrawCallInfo), 4);
        }
    }
}

bool VKBackend::do_setInputBuffer(const Batch& batch, size_t paramOffset) {
    const uint32_t channel = batch._params[paramOffset + 3]._uint;
    if (!_commands || channel >= MAX_CHANNELS) {
        return false;
    }
    InputState::Channel& state = _input.channels[channel];
    state.stride = batch._params[paramOffset + 0]._uint;
    state.offset = batch._params[paramOffset + 1]._uint;
    state.buffer = batch._buffers.get(batch._params[paramOffset + 2]._uint);
    return true;
}

bool VKBackend::do_setIndexBuffer(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    _input.indexType = (Type)batch._params[paramOffset + 2]._uint;
    _input.indexOffset = batch._params[paramOffset + 0]._uint;
    _input.indexBuffer = batch._buffers.get(batch._params[paramOffset + 1]._uint);
    return true;
}

// the model transform is in the batch's object table already (beginBatch); the command itself asks nothing more
bool VKBackend::do_setModelTransform(const Batch& batch, size_t paramOffset) {
    return _commands != VK_NULL_HANDLE;
}

bool VKBackend::do_setViewTransform(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    _transform.view = batch._transforms.get(batch._params[paramOffset]._uint);
    _transform.viewIsCamera = batch._params[paramOffset + 1]._uint != 0;
    _transform.invalid = true;
    return true;
}

bool VKBackend::do_setProjectionTransform(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    memcpy(&_transform.projection, batch.readData(batch._params[paramOffset]._uint), sizeof(Mat4));
    _transform.invalid = true;
    return true;
}

bool VKBackend::do_setProjectionJitter(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    _transform.jitter.x = batch._params[paramOffset]._float;
    _transform.jitter.y = batch._params[paramOffset + 1]._float;
    _transform.invalid = true;
    return true;
}

bool VKBackend::do_setUniformBuffer(const Batch& batch, size_t paramOffset) {
    const uint32_t slot = batch._params[paramOffset + 3]._uint;
    if (!_commands || slot >= MAX_UNIFORM_SLOTS) {
        return false;
    }
    UniformState::Slot& state = _uniform.entries[slot];
    const BufferPointer buffer = batch._buffers.get(batch._params[paramOffset + 2]._uint);
    const uint32_t offset = batch._params[paramOffset + 1]._uint, size = batch._params[paramOffset + 0]._uint;
    if (state.buffer != buffer || state.offset != offset || state.size != size) {
        state.buffer = buffer;
        state.offset = offset;
        state.size = size;
        _sets.dirty[0] = true;
    }
    return true;
}

bool VKBackend::do_setResourceBuffer(const Batch& batch, size_t paramOffset) {
    const uint32_t slot = batch._params[paramOffset + 1]._uint;
    if (!_commands || slot >= MAX_RESOURCE_BUFFERS) {
        return false;
    }
    const BufferPointer buffer = batch._buffers.get(batch._params[paramOffset + 0]._uint);
    if (_resource.buffers[slot] != buffer) {
        _resource.buffers[slot] = buffer;
        _sets.dirty[1] = _sets.dirty[2] = true;
    }
    return true;
}

// Textures made at their bind rather than at a draw (below), counted for the log: a line at 1, 2, 4, 8, ... of them,
// numbers only (performance's row for #376: made at a bind against made at all, the diagnostics' 'made'). Recording
// thread only.
static uint32_t madeAtBind = 0;

bool VKBackend::do_setResourceTexture(const Batch& batch, size_t paramOffset) {
    const uint32_t slot = batch._params[paramOffset + 1]._uint;
    if (!_commands || slot >= MAX_TEXTURE_SLOTS) {
        return false;
    }
    const TexturePointer texture = batch._textures.get(batch._params[paramOffset + 0]._uint);
    if (_resource.textures[slot] != texture) {
        _resource.textures[slot] = texture;
        _sets.dirty[1] = true;
        // BINDING A STORED TEXTURE MAKES IT, as on OpenGL: a texture with stored texels (a file's) that has no
        // object yet, or whose object wants another look (its texels had not arrived, or a larger mip may have:
        // wantsSync), goes through the draw's own make (VKTexture::sync) here, so a texture that is bound and not
        // drawn is made too. A terrain binds its layers' textures with no draw so that the backend makes them, then
        // copies each into its layer arrays once its residency stamp says it is on the GPU (#376: with Vulkan they
        // were never made, and every textured terrain showed its layers' plain colours). The draw's bind then finds
        // it made and asks nothing more (:723), and stays the backstop for a texture left bound across frames. Only
        // when the slot's texture changes, cheapest test first (performance, 11-29): a rebind of the same texture,
        // and panels', targets' and render buffers' textures, cost one compare. The make's copy goes in the frame's
        // set-up buffer (VKTexture::syncStored), as from a draw.
        if (texture && (texture->getUsageType() == TextureUsageType::RESOURCE
                        || texture->getUsageType() == TextureUsageType::STRICT_RESOURCE)) {
            VKTexture* image = Backend::getGPUObject<VKTexture>(*texture);
            if (!image || image->wantsSync(frameNumber())) {
                const bool hadImage = image && image->hasImage();
                VKTexture* made = VKTexture::sync(*_context, *texture);
                if (!hadImage && made && made->hasImage()) {
                    ++madeAtBind;
                    if ((madeAtBind & (madeAtBind - 1)) == 0) {
                        qDebug() << "VK backend: stored textures made at their bind:" << madeAtBind;
                    }
                }
            }
        }
    }
    return true;
}

bool VKBackend::do_setResourceTextureTable(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const TextureTablePointer table = batch._textureTables.get(batch._params[paramOffset]._uint);
    if (!table) {
        return true;
    }
    const auto& textures = table->getTextures();
    for (uint32_t slot = 0; slot < textures.size() && slot < MAX_TEXTURE_SLOTS; ++slot) {
        if (_resource.textures[slot] != textures[slot]) {
            _resource.textures[slot] = textures[slot];
            _sets.dirty[1] = true;
        }
    }
    return true;
}

bool VKBackend::do_resetStages(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    // as OpenGL's: the input, pipeline, uniform and resource stages forget what was set; the target and transforms stay
    _pipeline.pipeline.reset();
    _pipeline.stateId = 0;
    _pipeline.programSerial = 0;
    _pipeline.scissorEnable = false;
    // the callers' colour rule: the stages forget the format, and with it the colour set for it (white). The
    // constants written in this frame are read again only if the colour was white already.
    const bool wasWhite = _input.colour == Vec4(1.0f);
    const VkDeviceSize defaults = _input.defaultsOffset;
    _input = InputState();
    _input.defaultsOffset = wasWhite ? defaults : NO_OFFSET;
    _uniform = UniformState();
    _resource = ResourceState();
    _sets.dirty[0] = _sets.dirty[1] = _sets.dirty[2] = true;
    return true;
}

bool VKBackend::do_startNamedCall(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    batch._currentNamedCall = batch._names.get(batch._params[paramOffset]._uint);
    _batch.currentDraw = -1;
    return true;
}

bool VKBackend::do_stopNamedCall(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    batch._currentNamedCall.clear();
    return true;
}

bool VKBackend::do_glColor4f(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const Vec4 colour(batch._params[paramOffset + 3]._float, batch._params[paramOffset + 2]._float,
                      batch._params[paramOffset + 1]._float, batch._params[paramOffset + 0]._float);
    if (colour != _input.colour) {
        _input.colour = colour;
        _input.defaultsOffset = NO_OFFSET;   // written again at the next draw that reads it
    }
    return true;
}

VkSampler VKBackend::samplerFor(const Sampler::Desc& desc, bool forceComparison) {
    const uint8_t comparison = (forceComparison && desc._comparisonFunc == ALWAYS) ? (uint8_t)LESS_EQUAL : desc._comparisonFunc;
    std::array<uint32_t, 10> key {};
    memcpy(&key[0], &desc._borderColor, 4 * sizeof(float));
    key[4] = desc._maxAnisotropy;
    key[5] = desc._filter | ((uint32_t)comparison << 8);
    key[6] = desc._wrapModeU | ((uint32_t)desc._wrapModeV << 8) | ((uint32_t)desc._wrapModeW << 16);
    key[7] = desc._mipOffset | ((uint32_t)desc._minMip << 8) | ((uint32_t)desc._maxMip << 16);
    const auto found = _samplers.find(key);
    if (found != _samplers.end()) {
        return found->second;
    }
    // each filter: magnify, minify, between mips (a "top mip only" filter never leaves mip 0)
    struct FilterSet { VkFilter mag, min; VkSamplerMipmapMode mip; bool mips; };
    static const VkFilter N = VK_FILTER_NEAREST, L = VK_FILTER_LINEAR;
    static const VkSamplerMipmapMode MN = VK_SAMPLER_MIPMAP_MODE_NEAREST, ML = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    static const FilterSet FILTERS[Sampler::NUM_FILTERS] {
        { N, N, MN, false }, { L, N, MN, false }, { N, L, MN, false }, { L, L, MN, false },
        { N, N, MN, true }, { N, N, ML, true }, { L, N, MN, true }, { L, N, ML, true },
        { N, L, MN, true }, { N, L, ML, true }, { L, L, MN, true }, { L, L, ML, true },
        { L, L, ML, true },
    };
    static const VkSamplerAddressMode WRAPS[Sampler::NUM_WRAP_MODES] {
        VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,   // mirror-once: an extension; the edge for now
    };
    const FilterSet& filter = FILTERS[std::min<uint32_t>(desc._filter, Sampler::NUM_FILTERS - 1)];
    VkSamplerCreateInfo info { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    info.magFilter = filter.mag;
    info.minFilter = filter.min;
    info.mipmapMode = filter.mip;
    info.addressModeU = WRAPS[std::min<uint32_t>(desc._wrapModeU, Sampler::NUM_WRAP_MODES - 1)];
    info.addressModeV = WRAPS[std::min<uint32_t>(desc._wrapModeV, Sampler::NUM_WRAP_MODES - 1)];
    info.addressModeW = WRAPS[std::min<uint32_t>(desc._wrapModeW, Sampler::NUM_WRAP_MODES - 1)];
    info.anisotropyEnable = desc._filter == Sampler::FILTER_ANISOTROPIC && _context->features.samplerAnisotropy;
    info.maxAnisotropy = std::min((float)desc._maxAnisotropy, _context->properties.limits.maxSamplerAnisotropy);
    info.compareEnable = comparison != ALWAYS;
    info.compareOp = (VkCompareOp)comparison;   // the same order
    info.minLod = filter.mips ? (float)desc._minMip : 0.0f;
    info.maxLod = !filter.mips ? 0.25f : desc._maxMip == Sampler::MAX_MIP_LEVEL ? VK_LOD_CLAMP_NONE : (float)desc._maxMip;
    // Vulkan has three border colours: the nearest
    const glm::vec4& border = desc._borderColor;
    info.borderColor = border.a < 0.5f ? VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK
        : (border.r + border.g + border.b) < 1.5f ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    VkSampler sampler = VK_NULL_HANDLE;
    if (vkCreateSampler(_context->device, &info, nullptr, &sampler) != VK_SUCCESS) {
        qWarning() << "VK sampler not made, filter" << desc._filter;
    }
    return _samplers[key] = sampler;
}

static VkImageViewType viewTypeOf(const TextureBinding& binding) {
    switch (binding.dim) {
        case TextureBinding::DIM_1D: return binding.arrayed ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D;
        case TextureBinding::DIM_3D: return VK_IMAGE_VIEW_TYPE_3D;
        case TextureBinding::DIM_CUBE: return binding.arrayed ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
        default: return binding.arrayed ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    }
}

// One texel (black with full alpha; depth 1; zero for integer kinds) in the shape and kind of number the shader reads,
// made the first time a binding of that shape has nothing to feed it. zeros = the texel 0, 0, 0, 0 instead: what a
// texture with no stored texels reads as until it is first drawn into (VKTexture::readsZeros).
VkImageView VKBackend::standInView(const TextureBinding& binding, bool zeros) {
    const uint32_t key = binding.dim | (binding.arrayed ? 0x10 : 0) | (binding.multisampled ? 0x20 : 0) | (binding.depth ? 0x40 : 0)
        | (zeros ? 0x80 : 0) | ((uint32_t)binding.kind << 8);
    const auto found = _standIns.find(key);
    if (found != _standIns.end()) {
        return found->second.view;
    }
    StandIn made;
    const bool cube = binding.dim == TextureBinding::DIM_CUBE;
    const bool isFloat = binding.kind == NumberKind::FLOAT || binding.kind == NumberKind::NONE;
    const VkFormat format = binding.depth ? VK_FORMAT_D32_SFLOAT
        : isFloat ? VK_FORMAT_R8G8B8A8_UNORM : binding.kind == NumberKind::SIGNED ? VK_FORMAT_R8G8B8A8_SINT : VK_FORMAT_R8G8B8A8_UINT;
    const VkImageAspectFlags aspect = binding.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    info.imageType = binding.dim == TextureBinding::DIM_1D ? VK_IMAGE_TYPE_1D : binding.dim == TextureBinding::DIM_3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { 1, 1, 1 };
    info.mipLevels = 1;
    info.arrayLayers = cube ? 6 : 1;
    info.samples = binding.multisampled ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (standInAttachmentUse(binding.depth, binding.multisampled)) {
        // an image of several samples, or of depth, must be one that can be drawn into
        info.usage |= binding.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo {};
    allocationInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    if (vkutil::createImageCounted(_context->allocator, &info, &allocationInfo, &made.image, &made.allocation, nullptr) != VK_SUCCESS) {
        qWarning() << "VK stand-in texture not made, shape" << key;
        return VK_NULL_HANDLE;
    }
    const VkImageSubresourceRange whole { aspect, 0, 1, 0, info.arrayLayers };
    // First contents (VKWritten.h): by a pass's clear on load where the image can be drawn into (depth, several
    // samples), else by one buffer copy; never a clear command. Recorded into the frame's set-up commands when there
    // are some (no submit is waited for inside a frame).
    FirstFill fill;
    if (binding.depth) {
        fill.clear.depthStencil = { 1.0f, 0 };
    } else if (isFloat && !zeros) {
        // black with full alpha: what the Mac's OpenGL reads from a unit nothing is bound to
        fill.clear.color.float32[3] = 1.0f;
        fill.texel[3] = 255;
        fill.zeros = false;
    }
    const SetupWork work = beginSetup(*_context);
    std::function<void()> after;
    const bool recorded = recordFirstContents(*_context, work.commands, made.image, info, aspect, fill, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, after);
    const bool ran = endSetup(*_context, work, WaitedFor::StandIn);
    if (after) {
        if (work.waited) {
            after();
        } else {
            destroyLater(after);   // read when the frame runs: it goes with the trash once that frame is done
        }
    }
    if (!recorded || !ran) {
        // an unwritten image is never read: no stand-in of this shape, and the draw that asked is left out (counted)
        vkutil::destroyImageCounted(_context->allocator, made.image, made.allocation);
        ++_firstContents.standInsNotMade;
        qWarning() << "VK stand-in texture not filled, shape" << key;
        return VK_NULL_HANDLE;
    }

    VkImageViewCreateInfo view { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    view.image = made.image;
    view.viewType = viewTypeOf(binding);
    view.format = format;
    view.subresourceRange = whole;
    if (vkCreateImageView(_context->device, &view, nullptr, &made.view) != VK_SUCCESS) {
        qWarning() << "VK stand-in texture view not made, shape" << key;
    }
    _standIns[key] = made;
    return made.view;
}

// The descriptor sets for the bound program: set 0 its uniform buffers (the camera block from this frame's memory),
// set 1 its textures and texture buffers, set 2 its storage buffers (the 4.5 dialect reads the object transforms and
// the resource buffers that way; the shader modules are marked as only reading them, VKShader.cpp). Made again only
// when something they name changed. Images a draw reads are
// moved to the read layout first, which can't happen while a target is being drawn to: drawing stops and begins again.
bool VKBackend::bindDescriptorSets(const ProgramLayout& layout) {
    // A binding of a kind this backend feeds nothing to, or a storage buffer at a number it has no source for, must
    // never reach the device half-fed (that is how the laptop's device was lost, 11-13): the draw is left out and the
    // reason kept, and the caller refuses the whole replay (getRefusal).
    const auto refuse = [this](const char* what, uint32_t number) {
        if (_refusal.empty()) {
            const auto& shaders = _pipeline.pipeline->getProgram()->getShaders();
            _refusal = std::string(what) + " at binding " + std::to_string(number) + " in program "
                + (shaders.size() > 0 && shaders[0] ? shaders[0]->getSource().name : std::string("?")) + " + "
                + (shaders.size() > 1 && shaders[1] ? shaders[1]->getSource().name : std::string("?"));
        }
        return false;
    };
    if (!layout.unsupported.empty()) {
        return refuse("a binding of a kind the backend does not feed", layout.unsupported.front());
    }
    for (uint32_t number : layout.storageBuffers) {
        if (number != slot::storage::ObjectTransforms && number >= MAX_RESOURCE_BUFFERS) {
            return refuse("a storage buffer the backend has no source for", number);
        }
    }
    const bool hasStorage = !layout.storageBuffers.empty();
    const uint32_t setCount = hasStorage ? 3 : 2;
    const bool newLayout = _sets.layoutSerial != layout.serial;
    const bool make[3] { newLayout || _sets.dirty[0] || _sets.sets[0] == VK_NULL_HANDLE,
                         newLayout || _sets.dirty[1] || _sets.sets[1] == VK_NULL_HANDLE,
                         hasStorage && (newLayout || _sets.dirty[2] || _sets.sets[2] == VK_NULL_HANDLE) };
    if (!make[0] && !make[1] && !make[2]) {
        return true;   // bound already, and the pipeline layout is the same one
    }
    StageClock contentsClock(*this, STAGE_SET_CONTENTS);
    static const uint32_t MAX_BINDINGS = 64;
    if (layout.uniformBuffers.size() > MAX_BINDINGS || layout.textures.size() > MAX_BINDINGS || layout.storageBuffers.size() > MAX_BINDINGS) {
        return false;
    }
    VkDescriptorBufferInfo bufferInfos[MAX_BINDINGS];
    VkDescriptorBufferInfo storageInfos[MAX_BINDINGS];
    VkDescriptorImageInfo imageInfos[MAX_BINDINGS];
    VkBufferView bufferViews[MAX_BINDINGS];
    VkWriteDescriptorSet writes[3 * MAX_BINDINGS];
    uint32_t writeCount = 0;
    VkDescriptorSet sets[3] { _sets.sets[0], _sets.sets[1], hasStorage ? _sets.sets[2] : VK_NULL_HANDLE };
    // the sets themselves are found or made after what they name is known (below)
    uint32_t writesOfSet0 = 0;
    if (make[0]) {
        for (size_t i = 0; i < layout.uniformBuffers.size(); ++i) {
            const uint32_t number = layout.uniformBuffers[i];
            VkDescriptorBufferInfo& info = bufferInfos[i];
            info = { _zeros.buffer, 0, VK_WHOLE_SIZE };
            if (number == slot::buffer::CameraTransform) {
                if (layout.cameraDynamic) {
                    // kept sets: where the block is in this frame's memory goes in at the bind, not into the set
                    info = { _transform.cameraOffset != NO_OFFSET ? _scratch.buffer : _zeros.buffer, 0, sizeof(TransformCamera) };
                } else if (_transform.cameraOffset != NO_OFFSET) {
                    info = { _scratch.buffer, _transform.cameraOffset, sizeof(TransformCamera) };
                }
            } else {
                const UniformState::Slot* slot = number < MAX_UNIFORM_SLOTS ? &_uniform.entries[number] : nullptr;
                VKBuffer* buffer = (slot && slot->buffer) ? VKBuffer::sync(*_context, *slot->buffer) : nullptr;
                if (buffer && slot->offset < buffer->buffer.size) {
                    const VkDeviceSize left = buffer->buffer.size - slot->offset;
                    info = { buffer->buffer.buffer, slot->offset, (slot->size > 0 && slot->size <= left) ? slot->size : left };
                } else {
                    ++_drawStats.standInBuffers;
                }
            }
            VkWriteDescriptorSet& write = writes[writeCount++];
            write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            write.dstSet = sets[0];
            write.dstBinding = number;
            write.descriptorCount = 1;
            write.descriptorType = (layout.cameraDynamic && number == slot::buffer::CameraTransform)
                ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write.pBufferInfo = &info;
        }
    }
    writesOfSet0 = writeCount;
    const bool logThis = _logTargets && _output.framebuffer && _output.framebuffer->getName() == _logDrawsTo;
    std::string logLine;
    if (make[1]) {
        const FramebufferPointer& output = _output.framebuffer;
        VKTexture* toRead[MAX_BINDINGS];
        const Texture* toReadTextures[MAX_BINDINGS];   // the same places: for a pass split's line
        uint32_t toReadCount = 0;
        for (size_t i = 0; i < layout.textures.size(); ++i) {
            const TextureBinding& binding = layout.textures[i];
            VkWriteDescriptorSet& write = writes[writeCount++];
            write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            write.dstSet = sets[1];
            write.dstBinding = binding.binding;
            write.descriptorCount = 1;
            if (binding.dim == TextureBinding::DIM_BUFFER) {
                VkBufferView& view = bufferViews[i];
                view = _zerosView;
                if (binding.binding == slot::texture::ObjectTransforms) {
                    if (_batch.objects != VK_NULL_HANDLE) {
                        view = _batch.objects;
                    }
                } else {
                    const uint32_t slot = binding.binding - GPU_RESOURCE_BUFFER_SLOT0_TEXTURE;
                    const BufferPointer& source = (binding.binding >= GPU_RESOURCE_BUFFER_SLOT0_TEXTURE && slot < MAX_RESOURCE_BUFFERS)
                        ? _resource.buffers[slot] : BufferPointer();
                    VKBuffer* buffer = source ? VKBuffer::sync(*_context, *source) : nullptr;
                    if (buffer && buffer->texelView() != VK_NULL_HANDLE) {
                        view = buffer->texelView();
                    } else {
                        ++_drawStats.standInBuffers;
                    }
                }
                write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
                write.pTexelBufferView = &view;
                continue;
            }
            VkDescriptorImageInfo& info = imageInfos[i];
            info = {};
            info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            const TexturePointer& texture = binding.binding < MAX_TEXTURE_SLOTS ? _resource.textures[binding.binding] : TexturePointer();
            VKTexture* image = texture ? Backend::getGPUObject<VKTexture>(*texture) : nullptr;
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
            // a panel's texture with no picture of the source it names at this moment: the SEE-THROUGH stand-in
            bool panelWithoutPicture = false;
            if (texture && texture->getUsageType() == TextureUsageType::EXTERNAL) {
                // A panel (the Mac with Qt 6): asked at EVERY bind, never kept from an earlier one. Null = no whole
                // picture yet, or the texture's source was cleared or changed since the picture was taken
                // (VKExternalTexture.cpp): nothing of the object is read then.
                image = VKTexture::bindPanel(*_context, *texture, image);
                panelWithoutPicture = !image;
            } else
#endif
            if (texture && texture->getUsageType() != TextureUsageType::RENDERBUFFER
                && (!image || image->wantsSync(frameNumber()))) {
                // A texture with stored texels (a file's): made and filled the first time a draw reads it. Asked
                // again (wantsSync) when its texels had not arrived at an earlier frame's ask, or when its image was
                // made from a smaller mip and a larger one may have arrived. What sync hands back is used from here
                // on: null (no image: the stand-in), or an image that may be another one than before.
                image = VKTexture::sync(*_context, *texture);
            }
            const bool isFloat = binding.kind == NumberKind::FLOAT || binding.kind == NumberKind::NONE;
            // (VKWritten.h) a view is read only when every layer it covers was written whole
            bool unwrittenLayer = image && image->layout != VK_IMAGE_LAYOUT_UNDEFINED && !image->readableAs(viewTypeOf(binding));
            const bool fits = image && image->layout != VK_IMAGE_LAYOUT_UNDEFINED && isFloat
                && (image->samples != VK_SAMPLE_COUNT_1_BIT) == binding.multisampled
                && (!binding.depth || (image->aspect & VK_IMAGE_ASPECT_DEPTH_BIT));
            bool drawnTo = false;
            if (fits && output) {
                drawnTo = output->getDepthStencilBuffer() == texture;
                for (uint32_t slot = 0; slot < Framebuffer::MAX_NUM_RENDER_BUFFERS && !drawnTo; ++slot) {
                    drawnTo = output->getRenderBuffer(slot) == texture;
                }
            }
            if (unwrittenLayer && fits && !drawnTo) {
                // An array or cube drawn a layer at a time, sampled while a layer of it was never drawn (an unused
                // cookie slot, an inactive cascade): those layers get their pass clear now, once, and the view is
                // read for real; not a stand-in for the whole array for good (performance, 11-21). Only an image
                // that can be drawn into ever has an unwritten layer here (every other is written whole when made).
                unwrittenLayer = !clearUnwrittenLayers(*image, image->layersOf(viewTypeOf(binding)), texture.get());
            }
            if (fits && !unwrittenLayer) {
                if (drawnTo) {
                    ++_drawStats.feedbackTextures;
                } else {
                    info.imageView = image->sampleView(viewTypeOf(binding));
                }
            }
            if (logThis) {
                char note[160];
                snprintf(note, sizeof(note), " t%u:%s", binding.binding, info.imageView != VK_NULL_HANDLE ? "target"
                         : !texture ? "unset" : !image ? "file" : image->layout == VK_IMAGE_LAYOUT_UNDEFINED ? "never-drawn"
                         : unwrittenLayer ? "unwritten-layer" : "mismatch");
                logLine += note;
                if (texture && info.imageView == VK_NULL_HANDLE) {
                    logLine += "(" + fileNameOnly(texture->source()) + ")";
                }
            }
            if (info.imageView != VK_NULL_HANDLE) {
                info.sampler = samplerFor(texture->getSampler().getDesc(), binding.depth);
                toReadTextures[toReadCount] = texture.get();
                toRead[toReadCount++] = image;
                ++_drawStats.realTextures;
            } else {
                // (a texture with no stored texels that nothing has drawn into yet reads as zeros; so does one that
                // was to be given zeros and has no image: refused, or waiting for a later frame)
                const VKTexture* const object = image ? image : (texture ? Backend::getGPUObject<VKTexture>(*texture) : nullptr);
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
                if (panelWithoutPicture) {
                    info.imageView = standInView(binding, true);   // 0, 0, 0, 0: nothing of the panel is seen
                } else
#endif
                info.imageView = standInView(binding, object && object->readsZeros
                                             && (object->layout == VK_IMAGE_LAYOUT_UNDEFINED || unwrittenLayer));
                info.sampler = samplerFor(Sampler::Desc(), binding.depth);
                ++_drawStats.standInTextures;
                ++(!texture ? _drawStats.standInUnset : !image ? _drawStats.standInNoImage
                   : (image->layout == VK_IMAGE_LAYOUT_UNDEFINED || unwrittenLayer) ? _drawStats.standInNeverDrawn : _drawStats.standInMismatch);
                if (image && image->layout == VK_IMAGE_LAYOUT_UNDEFINED) {
                    ++_firstContents.standInsByLayout;
                } else if (unwrittenLayer) {
                    ++_firstContents.standInsByLayer;
                    if (!image->standInNamed) {
                        // once a texture's object (one bool at every later bind): no string is built after it
                        image->standInNamed = true;
                        if (_firstContents.standInNames.size() < 8) {
                            const std::string name = fileNameOnly(texture->source());
                            if (std::find(_firstContents.standInNames.begin(), _firstContents.standInNames.end(), name) == _firstContents.standInNames.end()) {
                                _firstContents.standInNames.push_back(name);
                            }
                        }
                    }
                }
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
                if (panelWithoutPicture) {
                    // (a panel before its picture is not a texture "with no image" for the report's name list)
                } else
#endif
                if (texture && !image && _noImageSeen.insert(texture.get()).second) {
                    static const char* const USAGES[] { "a target", "a file's or made in memory", "the same, strict", "another context's picture" };
                    const int usage = (int)texture->getUsageType();
                    _noImageNames.push_back("\"" + fileNameOnly(texture->source()) + "\" (" + (usage >= 0 && usage < 4 ? USAGES[usage] : "?")
                                            + ", type " + std::to_string((int)texture->getType()) + ")");
                }
                if (info.imageView == VK_NULL_HANDLE) {
                    return false;
                }
            }
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &info;
        }
        for (uint32_t i = 0; i < toReadCount; ++i) {
            if (toRead[i]->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
                if (_output.rendering) {
                    sayPassSplit(toReadTextures[i], *toRead[i], "it was not in the read layout");
                    endRendering();
                    ++_drawStats.restartsForTextures;
                    ++_firstContents.passesRestartedForTextures;
                }
                toRead[i]->toLayout(_commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        }
    }
    const uint32_t writesOfSet1 = writeCount;
    if (make[2]) {
        for (size_t i = 0; i < layout.storageBuffers.size(); ++i) {
            const uint32_t number = layout.storageBuffers[i];
            VkDescriptorBufferInfo& info = storageInfos[i];
            info = { _zeros.buffer, 0, VK_WHOLE_SIZE };
            if (number == slot::storage::ObjectTransforms) {
                if (layout.objectsDynamic) {
                    if (_batch.objectsOffset != NO_OFFSET) {
                        info = { _scratch.buffer, 0, _batch.objectsBytes };   // its offset goes in at the bind
                    }
                } else if (_batch.objectsOffset != NO_OFFSET) {
                    info = { _scratch.buffer, _batch.objectsOffset, _batch.objectsBytes };
                }
            } else {
                const BufferPointer& source = _resource.buffers[number];
                VKBuffer* buffer = source ? VKBuffer::sync(*_context, *source) : nullptr;
                if (buffer) {
                    info = { buffer->buffer.buffer, 0, VK_WHOLE_SIZE };
                } else {
                    ++_drawStats.standInBuffers;
                }
            }
            VkWriteDescriptorSet& write = writes[writeCount++];
            write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            write.dstSet = sets[2];
            write.dstBinding = number;
            write.descriptorCount = 1;
            write.descriptorType = (layout.objectsDynamic && number == slot::storage::ObjectTransforms)
                ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &info;
        }
    }
    if (logThis && _pipeline.pipeline && _pipeline.pipeline->getProgram()) {
        const auto& shaders = _pipeline.pipeline->getProgram()->getShaders();
        vkutil::logLine("VKDRAW to \"%.96s\": %.96s + %.96s:%.600s", _logDrawsTo.c_str(), shaders[0]->getSource().name.c_str(),
                        shaders[1]->getSource().name.c_str(), logLine.c_str());
    }
    // A set that names exactly what an earlier set of this frame named (same program layout, same buffers, offsets,
    // views and samplers) is that set again: found by its contents, not written twice. Sets live until the next frame
    // begins (the pool is reset there), and so does this table.
    contentsClock.stop();
    const bool noSetCache = false;
    // sets kept across frames (keepSets): the same lookup in the table that lives from frame to frame, and sets from its own pool
    auto& setCache = keepSets() ? _keptSets : _setCache;
    const VkDescriptorPool setPool = keepSets() ? _keptPool : _descriptorPool;
    static const bool hashedKey = keepSetsLevel() >= 2;
    uint32_t keptWrites = 0;
    for (uint32_t set = 0; set < setCount; ++set) {
        if (!make[set]) {
            continue;
        }
        const uint32_t firstWrite = set == 0 ? 0 : set == 1 ? writesOfSet0 : writesOfSet1;
        const uint32_t endWrite = set == 0 ? writesOfSet0 : set == 1 ? writesOfSet1 : writeCount;
        if (hashedKey) {
            // keepSetsLevel() 2: what the set names as 64-bit words on the stack, hashed a word at a time; the entry keeps
            // the words and a find compares them. Nothing is built on the heap unless a set is new.
            uint64_t words[2 + 4 * MAX_BINDINGS];
            uint32_t wordCount = 0;
            uint64_t hash = 0x9E3779B97F4A7C15ull;
            const auto add = [&](uint64_t word) {
                words[wordCount++] = word;
                hash = (hash ^ word) * 0xFF51AFD7ED558CCDull;
                hash ^= hash >> 32;
            };
            KeptSet* entry = nullptr;
            bool foundIt = false;
            {
                StageClock hashedKeyClock(*this, STAGE_SET_KEY_LOOKUP);
                add(layout.serial);
                add(set);
                for (uint32_t i = firstWrite; i < endWrite; ++i) {
                    const VkWriteDescriptorSet& write = writes[i];
                    if (write.pBufferInfo) {
                        add(((uint64_t)write.dstBinding << 8) | 1);
                        add((uint64_t)write.pBufferInfo->buffer);
                        add(write.pBufferInfo->offset);
                        add(write.pBufferInfo->range);
                    } else if (write.pTexelBufferView) {
                        add(((uint64_t)write.dstBinding << 8) | 2);
                        add((uint64_t)*write.pTexelBufferView);
                    } else if (write.pImageInfo) {
                        add(((uint64_t)write.dstBinding << 8) | 3 | ((uint64_t)write.pImageInfo->imageLayout << 32));
                        add((uint64_t)write.pImageInfo->sampler);
                        add((uint64_t)write.pImageInfo->imageView);
                    }
                }
                entry = &_keptSetsByHash[hash];
                foundIt = entry->set != VK_NULL_HANDLE && entry->words.size() == wordCount
                    && memcmp(entry->words.data(), words, wordCount * sizeof(uint64_t)) == 0;
            }
            if (foundIt) {
                sets[set] = entry->set;
                ++_drawStats.descriptorSetsReused;
                continue;   // its writes are left out
            }
            if (entry->set != VK_NULL_HANDLE) {
                ++_keptKeyClashes;   // another set had this hash: this one takes the entry, the other stays in the pool unused
            }
            VkDescriptorSetAllocateInfo allocate { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            allocate.descriptorPool = setPool;
            allocate.descriptorSetCount = 1;
            allocate.pSetLayouts = &layout.sets[set];
            {
                StageClock allocateClock(*this, STAGE_SET_ALLOCATE);
                if (vkAllocateDescriptorSets(_context->device, &allocate, &sets[set]) != VK_SUCCESS) {
                    entry->set = VK_NULL_HANDLE;
                    _keptDropWanted = true;   // the pool is emptied when the next frame begins
                    return false;
                }
            }
            ++_drawStats.descriptorSets;
            entry->words.assign(words, words + wordCount);
            entry->set = sets[set];
            for (uint32_t i = firstWrite; i < endWrite; ++i) {
                writes[keptWrites] = writes[i];
                writes[keptWrites].dstSet = sets[set];
                ++keptWrites;
            }
            continue;
        }
        StageClock keyClock(*this, STAGE_SET_KEY_LOOKUP);
        std::string key;
        const auto append = [&key](const void* bytes, size_t size) { key.append((const char*)bytes, size); };
        append(&layout.serial, sizeof(layout.serial));
        append(&set, sizeof(set));
        for (uint32_t i = firstWrite; i < endWrite; ++i) {
            const VkWriteDescriptorSet& write = writes[i];
            append(&write.dstBinding, sizeof(write.dstBinding));
            if (write.pBufferInfo) {
                append(&write.pBufferInfo->buffer, sizeof(VkBuffer));
                append(&write.pBufferInfo->offset, sizeof(VkDeviceSize));
                append(&write.pBufferInfo->range, sizeof(VkDeviceSize));
            } else if (write.pTexelBufferView) {
                append(write.pTexelBufferView, sizeof(VkBufferView));
            } else if (write.pImageInfo) {
                append(&write.pImageInfo->sampler, sizeof(VkSampler));
                append(&write.pImageInfo->imageView, sizeof(VkImageView));
                append(&write.pImageInfo->imageLayout, sizeof(VkImageLayout));
            }
        }
        const auto found = noSetCache ? setCache.end() : setCache.find(key);
        keyClock.stop();
        if (found != setCache.end()) {
            sets[set] = found->second;
            ++_drawStats.descriptorSetsReused;
            continue;   // its writes are left out
        }
        VkDescriptorSetAllocateInfo allocate { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        allocate.descriptorPool = setPool;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &layout.sets[set];
        {
            StageClock allocateClock(*this, STAGE_SET_ALLOCATE);
            if (vkAllocateDescriptorSets(_context->device, &allocate, &sets[set]) != VK_SUCCESS) {
                _keptDropWanted = true;   // (kept sets: the pool is emptied when the next frame begins)
                return false;
            }
        }
        ++_drawStats.descriptorSets;
        if (!noSetCache) {
            StageClock keepClock(*this, STAGE_SET_KEY_LOOKUP);
            setCache.emplace(std::move(key), sets[set]);
        }
        for (uint32_t i = firstWrite; i < endWrite; ++i) {
            writes[keptWrites] = writes[i];
            writes[keptWrites].dstSet = sets[set];
            ++keptWrites;
        }
    }
    if (keptWrites > 0) {
        StageClock writeClock(*this, STAGE_SET_WRITE);
        vkUpdateDescriptorSets(_context->device, keptWrites, writes, 0, nullptr);
    }
    _sets.layoutSerial = layout.serial;
    _sets.sets[0] = sets[0];
    _sets.sets[1] = sets[1];
    _sets.sets[2] = sets[2];
    _sets.dirty[0] = _sets.dirty[1] = _sets.dirty[2] = false;
    StageClock commandsClock(*this, STAGE_COMMANDS);
    // kept sets: where this draw's camera block and object transforms are in the per-frame memory (set 0's, then set 2's)
    uint32_t dynamicOffsets[2];
    uint32_t dynamicCount = 0;
    if (layout.cameraDynamic) {
        dynamicOffsets[dynamicCount++] = _transform.cameraOffset != NO_OFFSET ? (uint32_t)_transform.cameraOffset : 0;
    }
    if (hasStorage && layout.objectsDynamic) {
        dynamicOffsets[dynamicCount++] = _batch.objectsOffset != NO_OFFSET ? (uint32_t)_batch.objectsOffset : 0;
    }
    vkCmdBindDescriptorSets(_commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout.layout, 0, setCount, sets, dynamicCount,
                            dynamicCount > 0 ? dynamicOffsets : nullptr);
    return true;
}

// The key of a pipeline, from what a draw has set or a build-ahead ask carries (VKBackend.h). The fields and where a
// DRAW's are last written are listed in issueDraw, above its call. Inlined into both callers: the draw's stride
// answer reads its own input state in place, nothing is copied for it.
template <typename StrideOf>
PipelineKey VKBackend::keyFor(const Pipeline* pipeline, uint32_t stateId, uint64_t programSerial, const Stream::Format* format,
                              Primitive primitive, StrideOf&& strideOf) {
    PipelineKey key;
    key.pipeline = pipeline;
    key.format = format;
    key.formatId = key.format ? _pipelines->formatContentId(*key.format) : 0;
    key.stateId = stateId;
    key.programSerial = programSerial;
    key.primitive = primitive;
    memcpy(key.colours, _output.colours, sizeof(key.colours));
    key.colourCount = _output.colourCount;
    key.depth = _output.depth;
    key.samples = _output.samples;
    if (key.format) {
        // the channels the format feeds, kept with its number: no walk of the format's map at a draw
        uint32_t channels = _pipelines->formatChannels(key.formatId, *key.format);
        for (uint32_t channel = 0; channels != 0 && channel < MAX_CHANNELS; ++channel, channels >>= 1) {
            if (channels & 1u) {
                key.strides[channel] = strideOf(channel);
            }
        }
    }
    return key;
}

// A build-ahead ask (Batch::buildPipelineAhead, entry 57): the pipeline a draw of this combination to the
// framebuffer set NOW would need is found or made, and nothing else happens: no pass is begun, no set bound, nothing
// issued, and the pipeline, input format and buffers the batch has SET are not touched. The draw's own checks, in
// the draw's order (issueDraw): a pipeline with a program, a framebuffer that is not the window's, the target's
// formats, then the cache (which refuses a key with a number of 0). What it shares with a later draw: the one
// reading of the target's formats (targetFormats: the answer a draw to this framebuffer would read itself) and the
// shaders' modules. NO CALLER YET (entry 57 commit 3): nothing records this command.
// The Pipeline is held by the batch for the batch's life, so the key's raw pointer is good for this call, and the
// cache keeps no key's pointer for reading (VKPipeline.h, PipelineKey). The two numbers are taken on this, the
// drawing thread (security's MUST A).
// THE ANSWER: a command with a ticket is answered ONCE to the build-ahead list (gpu/BuildAhead.h), on every path out
// of this function: built, found kept, refused (nothing can be built for it: it is not asked again), or held (it
// waits and comes again: the budget was spent, or no frame was being recorded). This handler is the answer's only caller. The list's lock is
// taken for the answer alone, after the build: never across it.
bool VKBackend::do_buildPipelineAhead(const Batch& batch, size_t paramOffset) {
    static_assert(MAX_CHANNELS == Batch::BUILD_AHEAD_CHANNELS, "the command carries a stride for each channel of the backend");
    Batch::BuildAheadData data;
    memcpy(&data, batch.readData(batch._params[paramOffset + 3]._uint), sizeof(data));
    const uint16_t* const strides = data.strides;
    const auto answer = [&data](buildahead::Result result) {
        if (data.ticket != 0) {
            if (buildahead::List* const list = buildahead::list()) {
                list->answer(data.ticket, result);
            }
        }
    };
    if (!_commands) {
        // no frame is being recorded for the device (nothing can be built now): the pair waits and comes again at
        // once, not at the list's no-answer backstop
        answer(buildahead::Result::HeldNoFrame);
        return false;
    }
    const PipelinePointer pipeline = batch._pipelines.get(batch._params[paramOffset + 0]._uint);
    const Stream::FormatPointer format = batch._streamFormats.get(batch._params[paramOffset + 1]._uint);
    const Primitive primitive = (Primitive)batch._params[paramOffset + 2]._uint;
    if (!pipeline || !pipeline->getProgram() || !_output.framebuffer || _output.framebuffer->isSwapchain()
        || (!_output.formatsKnown && !targetFormats())) {
        ++_buildAheadNotAsked;
        answer(buildahead::Result::Refused);
        return true;   // handled: there is nothing to build for it (counted)
    }
    Stamp stampSeen = 0;
    const uint32_t stateId = VKPipelineCache::stateNumber(*pipeline, stampSeen);
    const uint64_t programSerial = VKPipelineCache::programNumber(*pipeline->getProgram());
    // the program's modules, as do_setPipeline makes them where a pipeline is set
    const Shader::Shaders& shaders = pipeline->getProgram()->getShaders();
    const VKShader* vertexModule = nullptr;
    for (size_t stage = 0; stage < shaders.size(); ++stage) {
        if (shaders[stage]) {
            bool madeNow = false;
            const VKShader* module = VKShader::sync(*_context, *shaders[stage], madeNow);
            if (madeNow) {
                ++(module ? _shadersMade : _shadersFailed);
            }
            if (stage == Shader::VERTEX) {
                vertexModule = module;
            }
        }
    }
    // a program that takes no vertex input is keyed without the ask's format, as its draws are (issueDraw)
    const bool noVertexInput = VKPipelineCache::programTakesNoVertexInput(*pipeline->getProgram(), vertexModule);
    const PipelineKey key = keyFor(pipeline.get(), stateId, programSerial, keyFormatFor(noVertexInput, format.get()), primitive,
                                   [strides](uint32_t channel) { return strides[channel]; });
    buildahead::Result result = buildahead::Result::Refused;
    (void)_pipelines->forBuildAhead(key, result);   // found, made and kept, refused or held; neither pointer is kept here
    (void)_pipelines->takeFormatRefusal();          // (a refusal at make is this ask's alone, as a draw's is)
    answer(result);
    return true;
}

bool VKBackend::issueDraw(const Batch& batch, const DrawCall& draw) {
    ++_batch.currentDraw;
    const PipelinePointer& pipeline = _pipeline.pipeline;
    if (!_commands || !pipeline || !pipeline->getProgram() || !_output.framebuffer || _output.framebuffer->isSwapchain()) {
        ++_drawsNotPrepared;
        ++_drawStats.notIssued;
        return false;
    }
    // The layout and the pipeline are asked for together (VKPipelineCache::forDraw): one find for a draw, and a layout
    // and a pipeline that belong to each other. So the key is built HERE, above bindDescriptorSets and
    // beginRendering. Every field of it, and where it is last written before this point (nothing below this block
    // writes any of them before the draw goes out):
    //   pipeline      _pipeline.pipeline: do_setPipeline; emptied by do_resetStages / resetState (batch commands)
    //   stateId, programSerial
    //                 _pipeline.stateId / programSerial: do_setPipeline, with the pipeline (the two resets clear them)
    //   formatId      asked HERE from the format itself (the format keeps its content number and its setters mark
    //                 it changed: Stream.h), so it is this draw's format's content whatever happened since it was set
    //   format        _input.format: do_setInputFormat
    //                 (NOT read for a program that takes no vertex input: _pipeline.noVertexInput, do_setPipeline)
    //   primitive     the draw command's own
    //   strides       _input.channels[].stride: do_setInputBuffer
    //   colours, colourCount, depth, samples
    //                 targetFormats(), the one reading of the target; beginRendering takes the same answer and
    //                 never writes them. (Read from what beginRendering then still wrote, the first draw to a new
    //                 target took the target before's formats: the 11-18 lesson.)
    // forDraw is handed the key alone and reads nothing else of the backend's state. What it hands back (a layout and
    // a pipeline object in the cache's tables) is used below, after bindDescriptorSets and beginRendering: neither
    // calls into the cache, and the cache's tables change only at a frame's start or inside forDraw.
    if (!_output.formatsKnown && !targetFormats()) {
        ++_drawsNotPrepared;
        ++_drawStats.notIssued;
        return false;
    }
    if (draw.ownList && (_batch.instanceDrawCallInfos == NO_OFFSET
                         || (size_t)draw.listStart + draw.instances > batch._instanceDrawCallInfos.size())) {
        // an instanced group whose list is not in this frame's memory (no room), or names entries past the batch's
        // list: left out whole, never drawn with another list or with zeros in its place
        ++_drawStats.instanceListsNotWritten;
        ++_drawsNotPrepared;
        ++_drawStats.notIssued;
        return false;
    }
    StageClock layoutClock(*this, STAGE_PIPELINE_LOOKUP);
    const PipelineKey key = keyFor(pipeline.get(), _pipeline.stateId, _pipeline.programSerial,
                                   keyFormatFor(_pipeline.noVertexInput, _input.format.get()), draw.primitive,
                                   [this](uint32_t channel) { return (uint16_t)_input.channels[channel].stride; });
    const VKPipelineCache::Drawn drawn = _pipelines->forDraw(key);
    const ProgramLayout* layout = drawn.layout;
    // A key refused at make (its format's content was no longer the one the key named when make read it) is not
    // kept, and this draw is left out (its pipeline is null). The flag is taken so it is this draw's alone; the next
    // draw asks the format again by itself.
    (void)_pipelines->takeFormatRefusal();
    layoutClock.stop();
    if (layout->layout == VK_NULL_HANDLE) {
        ++_drawsNotPrepared;
        ++_drawStats.notIssued;
        return false;
    }

    // the camera block: written again when the view, the projection, its jitter or the viewport changed
    if (_transform.invalid || _transform.cameraOffset == NO_OFFSET) {
        _transform.camera._viewport = Vec4(_transform.viewport);
        _transform.camera._projection = _transform.projection;
        _transform.view.getInverseMatrix(_transform.camera._view);
        const Vec2 jitter = _transform.jitter / Vec2((float)_output.framebuffer->getWidth(), (float)_output.framebuffer->getHeight());
        const TransformCamera camera = _transform.camera.getMonoCamera(_transform.view, jitter);
        _transform.cameraOffset = scratchWrite(&camera, sizeof(camera), _context->properties.limits.minUniformBufferOffsetAlignment);
        _transform.invalid = false;
        _sets.dirty[0] = true;
    }

    // the descriptor sets come before the target is begun: making an image readable can't happen inside it. They are
    // bound to the program's layout, which every pipeline of the program shares.
    const bool setsOk = bindDescriptorSets(*layout);
    const bool begunHere = !_output.rendering;   // (bindDescriptorSets may have ended the target to make a picture readable)
    if (!setsOk || !beginRendering(Clear())) {
        ++_drawsNotPrepared;
        ++_drawStats.notIssued;
        return false;
    }

    // Every key field that comes from the target, against the target as begun. They can differ only when the formats
    // were read again between the key and the begin and came out different: then the pipeline found for the key is not
    // the target's. The draw is left out. Never expected: every log reads 0 of these lines.
    if (begunHere && (memcmp(key.colours, _output.colours, sizeof(key.colours)) != 0 || key.colourCount != _output.colourCount
                      || key.depth != _output.depth || key.samples != _output.samples)) {
        ++_keyFormatsDifferedDraws;
        if (_keyFormatsDiffered.size() < 64 && _keyFormatsDiffered.insert(key.programSerial).second) {
            vkutil::logLine("pipeline key formats differ from the target begun: \"%.96s\", program %llu, state content %u: the draw is left out",
                            _output.framebuffer->getName().c_str(), (unsigned long long)key.programSerial, key.stateId);
        }
        ++_drawsNotPrepared;
        ++_drawStats.notIssued;
        return false;
    }

    const VKPipelineObject& object = *drawn.object;
    if (object.pipeline == VK_NULL_HANDLE) {
        ++_drawsNotPrepared;
        ++_drawStats.notIssued;
        return false;
    }
    ++_drawsPrepared;
    if (_logTargets && _output.framebuffer->getName() == _logDrawsTo) {
        // what feeds each vertex input of this draw: slot:type/count@channel+offset/stride; then whether any input reads the constants
        std::string line;
        if (key.format) {
            for (const auto& attribute : key.format->getAttributes()) {
                char note[96];
                const uint32_t channel = attribute.second._channel;
                snprintf(note, sizeof(note), " %d:t%d/%d/s%d@%u+%u/%u%s", (int)attribute.first, (int)attribute.second._element.getType(),
                         (int)attribute.second._element.getScalarCount(), (int)attribute.second._element.getSemantic(), channel,
                         (unsigned)attribute.second._offset, channel < MAX_CHANNELS ? (unsigned)_input.channels[channel].stride : 0u,
                         (channel < MAX_CHANNELS && _input.channels[channel].buffer) ? "" : "(no buffer)");
                line += note;
            }
        }
        vkutil::logLine("VKINPUT%.600s; constants %s; colour %.2f %.2f %.2f %.2f; count %u indexed %d", line.c_str(),
                        object.defaultsBinding >= 0 ? "read" : "not read", _input.colour.r, _input.colour.g, _input.colour.b, _input.colour.a,
                        draw.count, (int)draw.indexed);
    }
    StageClock commandsClock(*this, STAGE_COMMANDS);
    if (object.pipeline != _pipeline.bound) {
        vkCmdBindPipeline(_commands, VK_PIPELINE_BIND_POINT_GRAPHICS, object.pipeline);
        _pipeline.bound = object.pipeline;
    }

    // viewport and scissor rectangle (rows as OpenGL keeps them; see do_setViewportTransform)
    if (_transform.viewportDirty) {
        const Vec4i& vp = _transform.viewport;
        const VkViewport viewport { (float)vp.x, (float)vp.y, (float)vp.z, (float)vp.w, 0.0f, 1.0f };
        vkCmdSetViewport(_commands, 0, 1, &viewport);
        _transform.viewportDirty = false;
    }
    VkRect2D scissor { { 0, 0 }, _output.extent };
    if (_pipeline.scissorEnable) {
        const int32_t x0 = std::max(_pipeline.scissor.x, 0), y0 = std::max(_pipeline.scissor.y, 0);
        const int32_t x1 = std::min(_pipeline.scissor.x + _pipeline.scissor.z, (int32_t)_output.extent.width);
        const int32_t y1 = std::min(_pipeline.scissor.y + _pipeline.scissor.w, (int32_t)_output.extent.height);
        scissor = { { x0, y0 }, { (uint32_t)std::max(x1 - x0, 0), (uint32_t)std::max(y1 - y0, 0) } };
    }
    if (memcmp(&scissor, &_scissorSet, sizeof(scissor)) != 0) {
        vkCmdSetScissor(_commands, 0, 1, &scissor);
        _scissorSet = scissor;
    }

    // vertex buffers, at the binding numbers this pipeline handed out
    for (uint32_t channel = 0; channel < MAX_CHANNELS; ++channel) {
        if (object.channelBinding[channel] < 0) {
            continue;
        }
        const InputState::Channel& state = _input.channels[channel];
        VKBuffer* buffer = state.buffer ? VKBuffer::sync(*_context, *state.buffer) : nullptr;
        VkBuffer handle = _zeros.buffer;
        VkDeviceSize offset = 0;
        if (buffer && state.offset < buffer->buffer.size) {
            handle = buffer->buffer.buffer;
            offset = state.offset;
        } else {
            ++_drawStats.standInBuffers;
        }
        vkCmdBindVertexBuffers(_commands, (uint32_t)object.channelBinding[channel], 1, &handle, &offset);
    }
    if (object.defaultsBinding >= 0) {
        if (_input.defaultsOffset == NO_OFFSET && _defaultsWritten.offset != NO_OFFSET && _defaultsWritten.colour == _input.colour) {
            // the block written last in this frame holds this colour (the colour is all that differs between
            // blocks): read it again. A block is written when the colour CHANGES between draws that read one.
            _input.defaultsOffset = _defaultsWritten.offset;
            ++_drawStats.constantsReused;
        }
        if (_input.defaultsOffset == NO_OFFSET) {
            // OpenGL's values for inputs no buffer feeds: (0, 0, 0, 1), and the batch's colour; then the integer ones
            float values[2 * MAX_INPUT_LOCATIONS][4] {};
            for (uint32_t location = 0; location < MAX_INPUT_LOCATIONS; ++location) {
                values[location][3] = 1.0f;
            }
            memcpy(values[Stream::COLOR], &_input.colour, sizeof(Vec4));
            _input.defaultsOffset = scratchWrite(values, sizeof(values), 16);
            if (_input.defaultsOffset != NO_OFFSET) {
                _defaultsWritten.colour = _input.colour;
                _defaultsWritten.offset = _input.defaultsOffset;
                ++_drawStats.constantsWritten;
            }
        }
        if (_input.defaultsOffset == NO_OFFSET) {
            // no room in the frame's memory for the block: the draw is left out, never sent reading zeros in the
            // constants' place (a wrong colour), as a group whose instance list has no room is left out
            ++_drawStats.constantsNotWritten;
            ++_drawStats.notIssued;
            return false;
        }
        const VkDeviceSize offset = _input.defaultsOffset;
        const VkBuffer handle = _scratch.buffer;
        vkCmdBindVertexBuffers(_commands, (uint32_t)object.defaultsBinding, 1, &handle, &offset);
    }
    if (object.drawCallInfoBinding >= 0) {
        // which object's transform each instance reads: a named call's own list, else this draw's one entry (given
        // to every instance of the draw, as OpenGL's constant attribute does)
        VkDeviceSize offset = NO_OFFSET;
        if (draw.ownList) {
            // an instance list of the draw's own: each instance reads its own object's transform (the list's place
            // and its length were tested above, before the key)
            offset = _batch.instanceDrawCallInfos + draw.listStart * sizeof(Batch::DrawCallInfo);
        } else if (!batch._currentNamedCall.empty()) {
            const auto named = _batch.namedDrawCallInfos.find(batch._currentNamedCall);
            if (named != _batch.namedDrawCallInfos.end()) {
                offset = named->second;
            }
        } else if (_batch.currentDraw >= 0 && (size_t)_batch.currentDraw < batch._drawCallInfos.size()) {
            if (draw.instances <= 1) {
                offset = _batch.drawCallInfos == NO_OFFSET ? NO_OFFSET : _batch.drawCallInfos + _batch.currentDraw * sizeof(Batch::DrawCallInfo);
            } else {
                const std::vector<Batch::DrawCallInfo> copies(draw.instances, batch._drawCallInfos[_batch.currentDraw]);
                offset = scratchWrite(copies.data(), copies.size() * sizeof(Batch::DrawCallInfo), 4);
            }
        }
        const VkBuffer handle = offset == NO_OFFSET ? _zeros.buffer : _scratch.buffer;
        if (offset == NO_OFFSET) {
            offset = 0;
            ++_drawStats.standInBuffers;
        }
        vkCmdBindVertexBuffers(_commands, (uint32_t)object.drawCallInfoBinding, 1, &handle, &offset);
    }

    if (draw.indexed) {
        VKBuffer* indices = _input.indexBuffer ? VKBuffer::sync(*_context, *_input.indexBuffer) : nullptr;
        const bool is16 = _input.indexType == UINT16 || _input.indexType == INT16;
        const bool is32 = _input.indexType == UINT32 || _input.indexType == INT32;
        if (!indices || (!is16 && !is32) || _input.indexOffset >= indices->buffer.size) {
            ++_drawStats.notIssued;
            return false;
        }
        vkCmdBindIndexBuffer(_commands, indices->buffer.buffer, _input.indexOffset, is16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(_commands, draw.count, draw.instances, draw.first, 0, 0);
    } else {
        vkCmdDraw(_commands, draw.count, draw.instances, draw.first, 0);
    }
    ++_drawStats.issued;
    return true;
}

bool VKBackend::do_draw(const Batch& batch, size_t paramOffset) {
    DrawCall draw;
    draw.primitive = (Primitive)batch._params[paramOffset + 2]._uint;
    draw.count = batch._params[paramOffset + 1]._uint;
    draw.first = batch._params[paramOffset + 0]._uint;
    return issueDraw(batch, draw);
}

bool VKBackend::do_drawIndexed(const Batch& batch, size_t paramOffset) {
    DrawCall draw;
    draw.indexed = true;
    draw.primitive = (Primitive)batch._params[paramOffset + 2]._uint;
    draw.count = batch._params[paramOffset + 1]._uint;
    draw.first = batch._params[paramOffset + 0]._uint;
    return issueDraw(batch, draw);
}

// the first instance asked is not honoured, as on the Mac's OpenGL (4.1 has no base instance)
bool VKBackend::do_drawInstanced(const Batch& batch, size_t paramOffset) {
    DrawCall draw;
    draw.instances = batch._params[paramOffset + 4]._uint;
    draw.primitive = (Primitive)batch._params[paramOffset + 3]._uint;
    draw.count = batch._params[paramOffset + 2]._uint;
    draw.first = batch._params[paramOffset + 1]._uint;
    return issueDraw(batch, draw);
}

bool VKBackend::do_drawIndexedInstanced(const Batch& batch, size_t paramOffset) {
    DrawCall draw;
    draw.indexed = true;
    draw.instances = batch._params[paramOffset + 4]._uint;
    draw.primitive = (Primitive)batch._params[paramOffset + 3]._uint;
    draw.count = batch._params[paramOffset + 2]._uint;
    draw.first = batch._params[paramOffset + 1]._uint;
    return issueDraw(batch, draw);
}

// One mesh part at many places (GPU instancing, INSTANCING.md): the batch carries the draw's list of per-instance draw
// call infos; the draw call info input reads it an entry an instance, as it reads a named call's list. One eye only
// (stereo is the headset step's).
bool VKBackend::do_drawIndexedInstances(const Batch& batch, size_t paramOffset) {
    DrawCall draw;
    draw.indexed = true;
    draw.ownList = true;
    draw.instances = batch._params[paramOffset + 4]._uint;
    draw.primitive = (Primitive)batch._params[paramOffset + 3]._uint;
    draw.count = batch._params[paramOffset + 2]._uint;
    draw.first = batch._params[paramOffset + 1]._uint;
    draw.listStart = batch._params[paramOffset + 0]._uint;
    return issueDraw(batch, draw);
}

// A write into an image that is ALREADY in the transfer-destination layout: toLayout records nothing then, and the
// write would have no barrier between it and the transfer write before it: two unordered writes (the writers list,
// rows 7 and 8; the laptop's ORDER sitting, 11-22: wrong pictures 47 of 47 without one, clean 46 of 46 with one). So a
// barrier of the same layout, ONLY in that case (toLayout records the barrier in every other), with narrow masks: a
// transfer write before, a transfer write after. NOT YET SHOWN ON THE 780M with these masks (the sitting's barrier
// was the lab tool's wide one): a lab pair is owed before the Windows checkbox ships. One compare when the layout is
// another; nothing allocated, nothing looked up. The colour blit and resolve call it, and the depth copy.
static bool sameLayoutBarrierBeforeWrite(VkCommandBuffer commands, const VKTexture& destination) {
    if (destination.layout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        return false;
    }
    VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = destination.image;
    barrier.subresourceRange = { destination.aspect, 0, destination.mips, 0, destination.layers };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    return true;
}

// A framebuffer's colour copied into another's: a resolve when the source has several samples a texel, else a
// scaled copy. Depth between two depth-only framebuffers: a resolve from several samples, an exact copy of the
// rectangle from one (depthBlitWay, VKWritten.h).
bool VKBackend::do_blit(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const FramebufferPointer source = batch._framebuffers.get(batch._params[paramOffset]._uint);
    const FramebufferPointer destination = batch._framebuffers.get(batch._params[paramOffset + 5]._uint);
    Vec4i fromRect, toRect;
    for (int i = 0; i < 4; ++i) {
        fromRect[i] = batch._params[paramOffset + 1 + i]._int;
        toRect[i] = batch._params[paramOffset + 6 + i]._int;
    }
    // A depth resolve (the forward frame's copy of its many-sample depth into a one-sample one): Vulkan's resolve
    // command takes no depth, so it is a pass over the source that draws nothing and names the destination as its
    // resolve image (sample 0, as OpenGL's blit of depth takes one sample). Always on: the forward frame's later
    // passes read the resolved depth.
    // A depth COPY (#262: a light's shadow tile is redrawn starting from a copy of its static tile,
    // RenderLocalShadowTask's copyStaticMap; one sample each side): vkCmdCopyImage over the rectangle, further down.
    const bool depthResolve = true;
    if (depthResolve && source && destination && !source->isSwapchain() && !destination->isSwapchain() && !source->getRenderBuffer(0)
        && !destination->getRenderBuffer(0) && source->getDepthStencilBuffer() && destination->getDepthStencilBuffer()) {
        VKTexture* from = VKTexture::imageOf(*source->getDepthStencilBuffer());
        VKTexture* into = VKTexture::sync(*_context, *destination->getDepthStencilBuffer());
        if (from && from->layout != VK_IMAGE_LAYOUT_UNDEFINED && !from->written.written(source->getDepthStencilBufferSubresource())) {
            ++_firstContents.readsRefused;
            from = nullptr;   // its layer was never written whole: not a source
        }
        // which way, from plain values (VKWritten.h, unit rows in tests/gpu-vk): every condition the resolve had,
        // and the copy's own (the same rectangle size, inside both images, no stencil aspect)
        DepthBlitWay way = DepthBlitWay::Refused;
        if (from && into && from != into && from->layout != VK_IMAGE_LAYOUT_UNDEFINED) {
            DepthBlitSide sourceSide, destinationSide;
            sourceSide.samples = (uint32_t)from->samples;
            sourceSide.width = from->extent.width;
            sourceSide.height = from->extent.height;
            sourceSide.x0 = fromRect.x; sourceSide.y0 = fromRect.y; sourceSide.x1 = fromRect.z; sourceSide.y1 = fromRect.w;
            destinationSide.samples = (uint32_t)into->samples;
            destinationSide.width = into->extent.width;
            destinationSide.height = into->extent.height;
            destinationSide.x0 = toRect.x; destinationSide.y0 = toRect.y; destinationSide.x1 = toRect.z; destinationSide.y1 = toRect.w;
            way = depthBlitWay(sourceSide, destinationSide, from->format == into->format, (from->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0,
                               (from->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0);
        }
        if (way == DepthBlitWay::Refused) {
            ++_firstContents.blitsRefused;
            if (_blitRefusalsSaid.again(BLIT_REFUSAL_LINES)) {
                qWarning() << "VK depth resolve or copy not done: from" << source->getName().c_str() << "to" << destination->getName().c_str();
            }
            return false;
        }
        if (way == DepthBlitWay::Copy) {
            // The colour blit's rules, line for line (below), for the depth aspect of one layer.
            const uint32_t fromLayer = source->getDepthStencilBufferSubresource(), intoLayer = destination->getDepthStencilBufferSubresource();
            if (fromLayer >= from->layers || intoLayer >= into->layers) {
                ++_firstContents.blitsRefused;
                if (_blitRefusalsSaid.again(BLIT_REFUSAL_LINES)) {
                    qWarning() << "VK depth copy not done (no such layer): from" << source->getName().c_str() << "to" << destination->getName().c_str();
                }
                return false;
            }
            endRendering();
            // (VKWritten.h) a copy into part of a layer never written whole: the layer's first contents come first
            const bool wholeLayer = regionCoversLayer(toRect.x, toRect.y, toRect.z, toRect.w, into->extent.width, into->extent.height);
            if (copyNeedsClearFirst(into->written.written(intoLayer), wholeLayer)) {
                into->toLayout(_commands, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
                clearWholeLayer(*into, intoLayer);
                ++_firstContents.clearsBeforeCopy;
            }
            // The source STAYS in the transfer-source layout after the copy (performance, 11-22: several tiles are
            // copied from one static atlas in a row, and no shader reads it; its next draw moves it to the attachment
            // layout as any target's begin does). The destination goes to the read layout at once, below, as a colour
            // blit's does: so two copies in a row into one atlas each get toLayout's own barrier, and a tile that is
            // copied and then not drawn into is readable by the lighting pass.
            from->toLayout(_commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            if (sameLayoutBarrierBeforeWrite(_commands, *into)) {
                ++_firstContents.sameLayoutBarriersAdded;   // not expected from this path (see above); the rule is the colour blit's
            }
            into->toLayout(_commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            _sets.dirty[1] = true;
            VkImageCopy region {};
            region.srcSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, fromLayer, 1 };
            region.dstSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, intoLayer, 1 };
            region.srcOffset = { fromRect.x, fromRect.y, 0 };
            region.dstOffset = { toRect.x, toRect.y, 0 };
            region.extent = { (uint32_t)(fromRect.z - fromRect.x), (uint32_t)(fromRect.w - fromRect.y), 1 };
            vkCmdCopyImage(_commands, from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, into->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            ++_firstContents.depthCopies;
            if (atlasOf(destination) == ShadowAtlas::Working) {
                _firstContents.layeredTilesRedrawn.add();   // a light's tile starts again from its static tile
            }
            _firstContents.depthCopyTexels += (uint64_t)region.extent.width * region.extent.height;
            if (wholeLayer) {
                into->written.mark(intoLayer);
            }
            into->toLayout(_commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);   // readable at once (see endRendering)
            if (_logTargets) {
                vkutil::logLine("VKBLIT depth copy \"%.96s\" layer %u %d %d %d %d -> \"%.96s\" layer %u %d %d (format %d)", source->getName().c_str(),
                                fromLayer, fromRect.x, fromRect.y, fromRect.z, fromRect.w, destination->getName().c_str(), intoLayer, toRect.x, toRect.y,
                                (int)from->format);
            }
            return true;
        }
        // both views BEFORE anything is recorded: with either one null the pass would resolve nothing (Vulkan skips
        // a null attachment), so there is no pass and no mark
        const VkImageView fromView = from->layerView(source->getDepthStencilBufferSubresource());
        const VkImageView intoView = into->layerView(destination->getDepthStencilBufferSubresource());
        if (fromView == VK_NULL_HANDLE || intoView == VK_NULL_HANDLE) {
            ++_firstContents.marksWithheldNoView;
            ++_firstContents.blitsRefused;
            if (_blitRefusalsSaid.again(BLIT_REFUSAL_LINES)) {
                qWarning() << "VK depth resolve not done (a view could not be made): from" << source->getName().c_str() << "to" << destination->getName().c_str();
            }
            return false;
        }
        endRendering();
        from->toLayout(_commands, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        into->toLayout(_commands, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        _sets.dirty[1] = true;
        VkRenderingAttachmentInfo depth { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        depth.imageView = fromView;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        depth.resolveImageView = intoView;
        depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        const bool hasStencil = (from->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0;
        VkRenderingInfo info { VK_STRUCTURE_TYPE_RENDERING_INFO };
        info.renderArea = { { 0, 0 }, from->extent };
        info.layerCount = 1;
        info.pDepthAttachment = &depth;
        info.pStencilAttachment = hasStencil ? &depth : nullptr;
        _context->beginRendering(_commands, &info);
        _context->endRendering(_commands);
        // the resolve wrote the pass's whole area, which is the whole layer (the two extents are equal, above), in
        // every aspect the pass names (both views were made: tested before the pass)
        markWhenViewed(into->written, destination->getDepthStencilBufferSubresource(), true);
        // readable at once (see endRendering): the outline's draw reads it while another target is open
        into->toLayout(_commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (_logTargets) {
            vkutil::logLine("VKBLIT depth resolve \"%.96s\" (format %d, %d samples) -> \"%.96s\"", source->getName().c_str(), (int)from->format,
                            (int)from->samples, destination->getName().c_str());
        }
        return true;
    }
    if (!source || !destination || source->isSwapchain() || destination->isSwapchain() || !source->getRenderBuffer(0)
        || !destination->getRenderBuffer(0)) {
        ++_firstContents.blitsRefused;
        if (_blitRefusalsSaid.again(BLIT_REFUSAL_LINES)) {
            qWarning() << "VK blit not done: from" << (source ? source->getName().c_str() : "(none)") << "to"
                << (destination ? destination->getName().c_str() : "(none)") << ": a window's own image, or no colour on one side";
        }
        return false;
    }
    VKTexture* sourceImage = VKTexture::imageOf(*source->getRenderBuffer(0));
    VKTexture* destinationImage = VKTexture::sync(*_context, *destination->getRenderBuffer(0));
    if (sourceImage && sourceImage->layout != VK_IMAGE_LAYOUT_UNDEFINED && !sourceImage->written.written(0)) {
        ++_firstContents.readsRefused;
        sourceImage = nullptr;   // its layer was never written whole: not a source
    }
    if (!sourceImage || !destinationImage || sourceImage == destinationImage || sourceImage->layout == VK_IMAGE_LAYOUT_UNDEFINED) {
        ++_firstContents.blitsRefused;
        if (_blitRefusalsSaid.again(BLIT_REFUSAL_LINES)) {
            qWarning() << "VK blit not done: from" << source->getName().c_str() << "to" << destination->getName().c_str()
                << ": the source was never drawn to, or both sides are one image";
        }
        return false;
    }
    endRendering();
    _seenTargets[destination->getName()] = destination->getRenderBuffer(0);
    if (_logTargets) {
        vkutil::logLine("VKBLIT \"%.96s\" (format %d, %d samples) %d %d %d %d -> \"%.96s\" (format %d, %d samples) %d %d %d %d", source->getName().c_str(),
                        (int)sourceImage->format, (int)sourceImage->samples, fromRect.x, fromRect.y, fromRect.z, fromRect.w, destination->getName().c_str(),
                        (int)destinationImage->format, (int)destinationImage->samples, toRect.x, toRect.y, toRect.z, toRect.w);
    }
    // (VKWritten.h) a copy into part of a layer never written whole: the layer's first contents come first
    const bool wholeLayer = regionCoversLayer(toRect.x, toRect.y, toRect.z, toRect.w, destinationImage->extent.width, destinationImage->extent.height);
    if (copyNeedsClearFirst(destinationImage->written.written(0), wholeLayer)) {
        destinationImage->toLayout(_commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        clearWholeLayer(*destinationImage, 0);
        ++_firstContents.clearsBeforeCopy;
    }
    sourceImage->toLayout(_commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (sameLayoutBarrierBeforeWrite(_commands, *destinationImage)) {
        ++_firstContents.sameLayoutBarriersAdded;   // (the writers list, rows 7 and 8: the function's own text)
    }
    destinationImage->toLayout(_commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    _sets.dirty[1] = true;
    const VkImageSubresourceLayers layer { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    if (sourceImage->samples != VK_SAMPLE_COUNT_1_BIT) {
        const bool sameSize = (fromRect.z - fromRect.x) == (toRect.z - toRect.x) && (fromRect.w - fromRect.y) == (toRect.w - toRect.y);
        if (!sameSize || sourceImage->format != destinationImage->format || destinationImage->samples != VK_SAMPLE_COUNT_1_BIT) {
            ++_firstContents.blitsRefused;
            if (_blitRefusalsSaid.again(BLIT_REFUSAL_LINES)) {
                qWarning() << "VK blit not done: a resolve between formats" << (int)sourceImage->format << (int)destinationImage->format
                    << "or sizes" << (fromRect.z - fromRect.x) << (toRect.z - toRect.x);
            }
            return false;
        }
        VkImageResolve region {};
        region.srcSubresource = region.dstSubresource = layer;
        region.srcOffset = { fromRect.x, fromRect.y, 0 };
        region.dstOffset = { toRect.x, toRect.y, 0 };
        region.extent = { (uint32_t)(fromRect.z - fromRect.x), (uint32_t)(fromRect.w - fromRect.y), 1 };
        vkCmdResolveImage(_commands, sourceImage->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destinationImage->image,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        ++_firstContents.resolves;
        if (wholeLayer) {
            destinationImage->written.mark(0);
        }
        destinationImage->toLayout(_commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);   // readable at once (see endRendering)
        return true;
    }
    VkImageBlit region {};
    region.srcSubresource = region.dstSubresource = layer;
    region.srcOffsets[0] = { fromRect.x, fromRect.y, 0 };
    region.srcOffsets[1] = { fromRect.z, fromRect.w, 1 };
    region.dstOffsets[0] = { toRect.x, toRect.y, 0 };
    region.dstOffsets[1] = { toRect.z, toRect.w, 1 };
    vkCmdBlitImage(_commands, sourceImage->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destinationImage->image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
    ++_firstContents.blits;
    if (destinationImage->samples != VK_SAMPLE_COUNT_1_BIT) {
        ++_firstContents.blitsIntoSeveralSamples;
    }
    if (wholeLayer) {
        destinationImage->written.mark(0);
    }
    if (destinationImage->samples == VK_SAMPLE_COUNT_1_BIT) {
        destinationImage->toLayout(_commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);   // readable at once (see endRendering)
    }
    return true;
}

// A drawn-into texture's smaller levels made from what was just drawn (the terrain's layer arrays after a layer's
// maps are drawn; a light's cookie array). OpenGL: glGenerateMipmap. Here: a chain of filtered copies, level by level.
bool VKBackend::do_generateTextureMips(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const TexturePointer texture = batch._textures.get(batch._params[paramOffset]._uint);
    VKTexture* image = texture ? VKTexture::imageOf(*texture) : nullptr;
    if (!image) {
        return false;   // never drawn into or bound: nothing to copy from
    }
    if (!image->written.all()) {
        // A layer nothing has drawn yet (an unused cookie slot, a terrain layer not painted): it gets its pass clear
        // now, so the levels of the layers that WERE drawn can be filled; refused only when that could not be done
        // (a pass's clear on load a layer, once a layer: the clear sets its mark; never a clear command)
        const uint64_t atSampleBefore = _firstContents.firstClearsAtSample;
        const bool cleared = image->layout != VK_IMAGE_LAYOUT_UNDEFINED && clearUnwrittenLayers(*image, image->layers, texture.get());
        _firstContents.firstClearsForMips += _firstContents.firstClearsAtSample - atSampleBefore;
        _firstContents.firstClearsAtSample = atSampleBefore;
        if (!cleared) {
            ++_firstContents.readsRefused;
            return false;   // a layer's level 0 is not written whole: nothing to fill the levels from
        }
    }
    endRendering();
    if (!image->generateMips(_commands)) {
        return false;
    }
    ++_firstContents.mipGenerations;
    _firstContents.mipLevels += image->mips - 1;
    _sets.dirty[1] = true;   // a set that names the image holds its old view (and its layout moved)
    return true;
}
