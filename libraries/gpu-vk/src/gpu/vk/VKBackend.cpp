//
//  VKBackend.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKBackend.h"
#include "VKCompiledIn.h"

#include "VKShader.h"
#include "VKTexture.h"
#include "VKLive.h"

#include <gpu/Pipeline.h>

#include <chrono>

using namespace gpu;
using namespace gpu::vk;

// One entry per command, in Batch::Command's order. Everything starts unhandled; an entry changes when its work
// exists. The profiling markers ask nothing of a backend.
const VKBackend::CommandCall VKBackend::_commandCalls[Batch::NUM_COMMANDS] = {
    &VKBackend::do_draw,
    &VKBackend::do_drawIndexed,
    &VKBackend::do_drawInstanced,
    &VKBackend::do_drawIndexedInstanced,
    &VKBackend::do_unhandled,   // multiDrawIndirect
    &VKBackend::do_unhandled,   // multiDrawIndexedIndirect
    &VKBackend::do_unhandled,   // drawIndexedInstances

    &VKBackend::do_setInputFormat,
    &VKBackend::do_setInputBuffer,
    &VKBackend::do_setIndexBuffer,
    &VKBackend::do_unhandled,   // setIndirectBuffer

    &VKBackend::do_setModelTransform,
    &VKBackend::do_setViewTransform,
    &VKBackend::do_setProjectionTransform,
    &VKBackend::do_setProjectionJitter,
    &VKBackend::do_setViewportTransform,
    &VKBackend::do_unhandled,   // setDepthRangeTransform

    &VKBackend::do_setPipeline,
    &VKBackend::do_unhandled,   // setStateBlendFactor
    &VKBackend::do_setStateScissorRect,

    &VKBackend::do_setUniformBuffer,
    &VKBackend::do_setResourceBuffer,
    &VKBackend::do_setResourceTexture,
    &VKBackend::do_setResourceTextureTable,
    &VKBackend::do_unhandled,   // setResourceFramebufferSwapChainTexture

    &VKBackend::do_setFramebuffer,
    &VKBackend::do_unhandled,   // setFramebufferSwapChain
    &VKBackend::do_clearFramebuffer,
    &VKBackend::do_blit,
    &VKBackend::do_unhandled,   // generateTextureMips
    &VKBackend::do_unhandled,   // generateTextureMipsWithPipeline

    &VKBackend::do_unhandled,   // advance

    &VKBackend::do_unhandled,   // beginQuery
    &VKBackend::do_unhandled,   // endQuery
    &VKBackend::do_unhandled,   // getQuery

    &VKBackend::do_resetStages,

    &VKBackend::do_nothing,     // disableContextViewCorrection (one eye, and no late view correction, in this backend yet)
    &VKBackend::do_nothing,     // restoreContextViewCorrection (one eye, and no late view correction, in this backend yet)

    &VKBackend::do_nothing,     // disableContextStereo (one eye, and no late view correction, in this backend yet)
    &VKBackend::do_nothing,     // restoreContextStereo (one eye, and no late view correction, in this backend yet)

    &VKBackend::do_unhandled,   // runLambda

    &VKBackend::do_startNamedCall,
    &VKBackend::do_stopNamedCall,

    &VKBackend::do_unhandled,   // glUniform1i
    &VKBackend::do_unhandled,   // glUniform1f
    &VKBackend::do_unhandled,   // glUniform2f
    &VKBackend::do_unhandled,   // glUniform3f
    &VKBackend::do_unhandled,   // glUniform4f
    &VKBackend::do_unhandled,   // glUniform3fv
    &VKBackend::do_unhandled,   // glUniform4fv
    &VKBackend::do_unhandled,   // glUniform4iv
    &VKBackend::do_unhandled,   // glUniformMatrix3fv
    &VKBackend::do_unhandled,   // glUniformMatrix4fv

    &VKBackend::do_glColor4f,

    &VKBackend::do_nothing,     // pushProfileRange
    &VKBackend::do_nothing,     // popProfileRange
};

VKBackend::VKBackend() {
}

void VKBackend::beginFrame(VkCommandBuffer commands) {
    noteFrameBegun();   // the frame count the textures' once-a-frame asks and the remake allowance go by (VKLive.h)
    // The pipeline cache's frame start, BEFORE the per-frame state below is reset: dead gpu objects' entries go, and
    // retired pipelines and layouts whose time has come are destroyed. Every destroy here and below rests on the
    // caller's wait for the frame before's commands. (A present that only composites the last frame again must not
    // come through here: the display path's commit gives this function its "new frame" answer.)
    _pipelines->frameStart();
    _commands = commands;
    _output = Output();
    _pipeline.bound = VK_NULL_HANDLE;
    _drawsPrepared = _drawsNotPrepared = 0;
    _drawStats = DrawStats();
    // last frame's commands have run (the caller waits for them): its memory, views and descriptor sets are free again
    _scratchUsed = 0;
    for (VkBufferView view : _frameViews) {
        vkDestroyBufferView(_context->device, view, nullptr);
    }
    _frameViews.clear();
    if (keepSets()) {
        // kept sets live on; all are dropped here, where no recorded command names them any more, when one may name
        // a device object that died, when the pool ran out last frame, or when there are too many
        const uint64_t deaths = deviceObjectDeaths();
        if (_keptDropWanted || deaths != _keptDeathsSeen || _keptSets.size() + _keptSetsByHash.size() > SET_POOL_SETS * 3 / 4 || _keptViews.size() > 4096) {
            dropKeptSets();
        }
        _keptDeathsSeen = deaths;
    } else {
        if (_descriptorPool != VK_NULL_HANDLE) {
            vkResetDescriptorPool(_context->device, _descriptorPool, 0);
        }
        _setCache.clear();   // the sets it named went with the pool
    }
    resetState();
    const float noBlendColour[4] { 0.0f, 0.0f, 0.0f, 0.0f };
    vkCmdSetBlendConstants(_commands, noBlendColour);
}

bool VKBackend::continueIn(VkCommandBuffer commands) {
    const bool wasRendering = _output.rendering;
    endRendering();
    _commands = commands;
    // what a command buffer remembers starts empty in the new one: everything is bound and set again at the next draw
    _pipeline.bound = VK_NULL_HANDLE;
    _transform.viewportDirty = true;
    _scissorSet = { { 0, 0 }, { 0, 0 } };
    _sets.dirty[0] = _sets.dirty[1] = _sets.dirty[2] = true;
    const float noBlendColour[4] { 0.0f, 0.0f, 0.0f, 0.0f };
    vkCmdSetBlendConstants(_commands, noBlendColour);
    return wasRendering;
}

void VKBackend::endFrame() {
    endRendering();
    _drawStats.scratchBytes = _scratchUsed;
    resetState();
    _commands = VK_NULL_HANDLE;
}

bool VKBackend::do_setFramebuffer(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const FramebufferPointer framebuffer = batch._framebuffers.get(batch._params[paramOffset]._uint);
    if (framebuffer != _output.framebuffer) {
        endRendering();
        _output.framebuffer = framebuffer;
        _sets.dirty[1] = true;   // what may be read depends on what is drawn to
    }
    return true;
}

void VKBackend::endRendering() {
    if (_output.rendering) {
        _context->endRendering(_commands);
        _output.rendering = false;
        // What was drawn is made readable at once, while no drawing is open: a later draw that reads it (the shadow
        // cascades, a resolved picture) then finds it readable and the target it draws to is not stopped and begun
        // again for it. Beginning a many-sample target a second time loads its depth, which is also what locks up
        // KosmicKrisp. One-sample images only: a many-sample one is read through a resolve.
        if (_output.framebuffer && !_output.framebuffer->isSwapchain()) {
            const auto makeReadable = [&](const TexturePointer& texture) {
                VKTexture* target = texture ? VKTexture::imageOf(*texture) : nullptr;
                if (target && target->samples == VK_SAMPLE_COUNT_1_BIT && target->layout != VK_IMAGE_LAYOUT_UNDEFINED) {
                    target->toLayout(_commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                }
            };
            for (uint32_t slot = 0; slot < Framebuffer::MAX_NUM_RENDER_BUFFERS; ++slot) {
                makeReadable(_output.framebuffer->getRenderBuffer(slot));
            }
            makeReadable(_output.framebuffer->getDepthStencilBuffer());
        }
    }
}

bool VKBackend::beginRendering(const Clear& clear) {
    if (_output.rendering) {
        return true;
    }
    const FramebufferPointer& framebuffer = _output.framebuffer;
    if (!framebuffer || framebuffer->isSwapchain()) {
        return false;   // the window's own images: not yet
    }
    VkRenderingAttachmentInfo colours[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
    memset(_output.colours, 0, sizeof(_output.colours));
    _output.depth = VK_FORMAT_UNDEFINED;
    _output.samples = VK_SAMPLE_COUNT_1_BIT;
    uint32_t colourCount = 0;
    VkExtent2D extent { 0, 0 };
    for (uint32_t slot = 0; slot < Framebuffer::MAX_NUM_RENDER_BUFFERS; ++slot) {
        VkRenderingAttachmentInfo& attachment = colours[slot];
        attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        const TexturePointer& texture = framebuffer->getRenderBuffer(slot);
        if (!texture) {
            continue;   // an empty slot stays a null view, which a draw's output to it skips
        }
        VKTexture* target = VKTexture::sync(*_context, *texture);
        if (!target || !(target->aspect & VK_IMAGE_ASPECT_COLOR_BIT)) {
            return false;
        }
        target->toLayout(_commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        attachment.imageView = target->layerView(framebuffer->getRenderBufferSubresource(slot));
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = (clear.masks & (1u << slot)) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment.clearValue.color = clear.colour;
        colourCount = slot + 1;
        _output.colours[slot] = target->format;
        _output.samples = target->samples;
        extent = target->extent;
    }
    VkRenderingAttachmentInfo depth { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingAttachmentInfo stencil { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    bool hasDepth = false, hasStencil = false;
    if (const TexturePointer& texture = framebuffer->getDepthStencilBuffer()) {
        VKTexture* target = VKTexture::sync(*_context, *texture);
        if (!target || !(target->aspect & VK_IMAGE_ASPECT_DEPTH_BIT)) {
            return false;
        }
        target->toLayout(_commands, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        depth.imageView = target->layerView(framebuffer->getDepthStencilBufferSubresource());
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = (clear.masks & Framebuffer::BUFFER_DEPTH) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = { clear.depth, clear.stencil };
        hasDepth = true;
        _output.depth = target->format;
        _output.samples = target->samples;
        if (target->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) {
            stencil = depth;
            stencil.loadOp = (clear.masks & Framebuffer::BUFFER_STENCIL) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            hasStencil = true;
        }
        extent = target->extent;
    }
    if (colourCount == 0 && !hasDepth) {
        return false;
    }
    VkRenderingInfo info { VK_STRUCTURE_TYPE_RENDERING_INFO };
    info.renderArea = { { 0, 0 }, extent };
    info.layerCount = 1;
    info.colorAttachmentCount = colourCount;
    info.pColorAttachments = colours;
    info.pDepthAttachment = hasDepth ? &depth : nullptr;
    info.pStencilAttachment = hasStencil ? &stencil : nullptr;
    _context->beginRendering(_commands, &info);
    if (_logTargets) {
        const TexturePointer& first = framebuffer->getRenderBuffer(0);
        const TexturePointer& depthTexture = framebuffer->getDepthStencilBuffer();
        const VKTexture* firstTarget = first ? VKTexture::imageOf(*first) : nullptr;
        const VKTexture* depthTarget = depthTexture ? VKTexture::imageOf(*depthTexture) : nullptr;
        printf("VKTARGET %u \"%s\" %u x %u, %u colour (format %d, %d samples, texture %p), depth format %d, clear mask 0x%08x "
               "colour %.3f %.3f %.3f %.3f depth %.3f\n", _output.starts, framebuffer->getName().c_str(), extent.width, extent.height,
               colourCount, firstTarget ? (int)firstTarget->format : 0, firstTarget ? (int)firstTarget->samples : 0, (void*)first.get(),
               depthTarget ? (int)depthTarget->format : 0, clear.masks, clear.colour.float32[0], clear.colour.float32[1],
               clear.colour.float32[2], clear.colour.float32[3], clear.depth);
    }
    if (framebuffer->getRenderBuffer(0)) {
        _seenTargets[framebuffer->getName()] = framebuffer->getRenderBuffer(0);
    }
    _output.rendering = true;
    _output.extent = extent;
    _output.colourCount = colourCount;
    ++_output.starts;
    if (clear.masks != 0) {
        ++_output.startsCleared;
    }
    return true;
}

bool VKBackend::do_clearFramebuffer(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    Clear clear;
    clear.masks = batch._params[paramOffset + 7]._uint;
    clear.colour.float32[0] = batch._params[paramOffset + 6]._float;
    clear.colour.float32[1] = batch._params[paramOffset + 5]._float;
    clear.colour.float32[2] = batch._params[paramOffset + 4]._float;
    clear.colour.float32[3] = batch._params[paramOffset + 3]._float;
    clear.depth = batch._params[paramOffset + 2]._float;
    clear.stencil = (uint32_t)batch._params[paramOffset + 1]._int;
    const bool useScissor = batch._params[paramOffset + 0]._int != 0;
    // As in OpenGL: a clear is cut by the scissor rectangle when the command asks for it or the pipeline's state has
    // it on; otherwise it covers the whole target, and then, when it comes before anything is drawn, it is the
    // target's load operation.
    bool scissored = useScissor || _pipeline.scissorEnable;
    if (scissored && _output.framebuffer && !_output.framebuffer->isSwapchain()) {
        // a rectangle that covers the whole target cuts nothing: the engine's own clears ask for the scissor as a
        // matter of course, and they should still be the target's load operation
        const Vec4i& rect = _pipeline.scissor;
        if (rect.x <= 0 && rect.y <= 0 && rect.x + rect.z >= (int)_output.framebuffer->getWidth()
            && rect.y + rect.w >= (int)_output.framebuffer->getHeight()) {
            scissored = false;
        }
    }
    if (!_output.rendering && !scissored) {
        return beginRendering(clear);
    }
    if (!beginRendering(Clear())) {
        return false;
    }
    const FramebufferPointer& framebuffer = _output.framebuffer;
    VkClearAttachment attachments[Framebuffer::MAX_NUM_RENDER_BUFFERS + 1] {};
    uint32_t count = 0;
    for (uint32_t slot = 0; slot < Framebuffer::MAX_NUM_RENDER_BUFFERS; ++slot) {
        if ((clear.masks & (1u << slot)) && framebuffer->getRenderBuffer(slot)) {
            attachments[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            attachments[count].colorAttachment = slot;
            attachments[count].clearValue.color = clear.colour;
            ++count;
        }
    }
    if ((clear.masks & Framebuffer::BUFFER_DEPTHSTENCIL) && framebuffer->getDepthStencilBuffer()) {
        const VKTexture* target = VKTexture::imageOf(*framebuffer->getDepthStencilBuffer());
        VkImageAspectFlags aspect = 0;
        if (clear.masks & Framebuffer::BUFFER_DEPTH) {
            aspect |= VK_IMAGE_ASPECT_DEPTH_BIT;
        }
        if (clear.masks & Framebuffer::BUFFER_STENCIL) {
            aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
        }
        aspect &= target ? target->aspect : 0;
        if (aspect) {
            attachments[count].aspectMask = aspect;
            attachments[count].clearValue.depthStencil = { clear.depth, clear.stencil };
            ++count;
        }
    }
    if (count > 0) {
        VkClearRect rect {};
        rect.rect = { { 0, 0 }, _output.extent };
        if (scissored) {
            // cut to the target: a rectangle reaching outside it is not allowed here
            const int32_t x0 = std::max(_pipeline.scissor.x, 0), y0 = std::max(_pipeline.scissor.y, 0);
            const int32_t x1 = std::min(_pipeline.scissor.x + _pipeline.scissor.z, (int32_t)_output.extent.width);
            const int32_t y1 = std::min(_pipeline.scissor.y + _pipeline.scissor.w, (int32_t)_output.extent.height);
            if (x1 <= x0 || y1 <= y0) {
                return true;   // nothing inside the target to clear
            }
            rect.rect = { { x0, y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
        }
        rect.layerCount = 1;
        vkCmdClearAttachments(_commands, count, attachments, 1, &rect);
    }
    return true;
}

// Rows are kept as OpenGL keeps them (row 0 is the bottom of the picture): the viewport goes in as given, so what a
// shader reads from an earlier target, and gl_FragCoord, mean what they meant. What that leaves for later steps: a
// pipeline's front face is the other winding, and the picture is turned over once, when it goes to the window.
bool VKBackend::do_setViewportTransform(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    memcpy(&_transform.viewport, batch.readData(batch._params[paramOffset]._uint), sizeof(Vec4i));
    _transform.viewportDirty = true;   // set at the next draw
    _transform.invalid = true;         // the camera block carries the viewport
    return true;
}

// The pipeline is noted, and its program's shaders get their modules; the Vulkan pipeline itself is made at a draw,
// when the input format, the primitive and the target's formats are all known.
bool VKBackend::do_setPipeline(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const PipelinePointer pipeline = batch._pipelines.get(batch._params[paramOffset]._uint);
    if (pipeline != _pipeline.pipeline || (pipeline && (_pipeline.serial == 0 || _pipeline.programSerial == 0))) {
        // the two numbers are taken here, each with a checked cast, when another object is set (the one in use is
        // held by _pipeline.pipeline, so its address is no other object's meanwhile); a draw copies them
        _pipeline.serial = pipeline ? VKPipelineCache::pipelineNumber(*pipeline) : 0;
        _pipeline.programSerial = (pipeline && pipeline->getProgram()) ? VKPipelineCache::programNumber(*pipeline->getProgram()) : 0;
    }
    _pipeline.pipeline = pipeline;
    _pipeline.scissorEnable = pipeline && pipeline->getState() && pipeline->getState()->isScissorEnable();
    if (!pipeline || !pipeline->getProgram()) {
        return true;   // no pipeline: the reset
    }
    bool ok = true;
    for (const ShaderPointer& shader : pipeline->getProgram()->getShaders()) {
        if (!shader) {
            continue;
        }
        bool madeNow = false;
        const VKShader* module = VKShader::sync(*_context, *shader, madeNow);
        if (madeNow) {
            ++(module ? _shadersMade : _shadersFailed);
        }
        ok = ok && module;
    }
    return ok;
}

bool VKBackend::do_setInputFormat(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const Stream::FormatPointer format = batch._streamFormats.get(batch._params[paramOffset]._uint);
    // The colour for unfed inputs follows Windows OpenGL's rule exactly (pm, 11-13; GLBackend::do_setInputFormat,
    // GLBackend::resetInputStage, GL45Backend::updateInput, GLBackend::do_glColor4f):
    //  - a format counts as changed only when its CONTENT (Stream::Format::getKey) differs from the one in use; that
    //    one lives across frames and is forgotten by resetStages, which also drops a change not yet drawn;
    //  - a batch colour sets the flag "had a colour" to (colour is not white), only when the colour value changes;
    //  - at a draw after a changed format: a format that feeds no colour, with the flag set, puts the colour back to
    //    white; the flag becomes "this format feeds a colour".
    // So a colour set for a mesh whose format has the same content as the one before it stays (the avatar's body in
    // the Port Amarelle frames), and the next changed colourless format gets white (its hair).
    // The lazy rule keeps Mac OpenGL's (4.1) outcome: there the rule runs at nearly every draw.
    if (lazyColourRule()) {
        if (format != _input.format) {
            _input.formatChanged = true;
        }
    } else if (format != _input.ruleFormat) {
        _input.ruleFormat = format;
        if (format) {
            if (_input.ruleKey != format->getKey()) {
                _input.ruleKey = format->getKey();
                _input.formatChanged = true;
            }
        } else {
            _input.ruleKey.clear();
            _input.formatChanged = true;
        }
    }
    _input.format = format;
    return true;
}

bool VKBackend::do_setStateScissorRect(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    memcpy(&_pipeline.scissor, batch.readData(batch._params[paramOffset]._uint), sizeof(Vec4i));
    return true;
}

const char* gpu::vk::compiledInName() {
    return "Vulkan (Darkride)";
}

const std::string& VKBackend::getVersion() const {
    static const std::string VERSION { compiledInName() };
    return VERSION;
}

void VKBackend::render(const Batch& batch) {
    const Batch::Commands& commands = batch.getCommands();
    const Batch::CommandOffsets& offsets = batch.getCommandOffsets();
    ++_coverage.batches;
    if (_stageClocksOn && _commands) {
        // LAB (performance's item 3, 11-14): the stage passes only: a clock around every command (sizes, not a timing)
        using Clock = std::chrono::steady_clock;
        Clock::time_point before = Clock::now();
        beginBatch(batch);
        Clock::time_point after = Clock::now();
        _stageTimes.beginBatchNs += std::chrono::duration_cast<std::chrono::nanoseconds>(after - before).count();
        for (size_t i = 0; i < commands.size(); ++i) {
            const Batch::Command command = commands[i];
            ++_coverage.seen[command];
            before = Clock::now();
            if ((this->*_commandCalls[command])(batch, offsets[i])) {
                ++_coverage.handled[command];
            }
            after = Clock::now();
            _stageTimes.commandNs[command] += std::chrono::duration_cast<std::chrono::nanoseconds>(after - before).count();
            ++_stageTimes.commandCalls[command];
        }
        return;
    }
    if (_commands) {
        beginBatch(batch);
    }
    for (size_t i = 0; i < commands.size(); ++i) {
        const Batch::Command command = commands[i];
        ++_coverage.seen[command];
        if ((this->*_commandCalls[command])(batch, offsets[i])) {
            ++_coverage.handled[command];
        }
    }
}
