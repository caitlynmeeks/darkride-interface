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

#include <atomic>
#include <chrono>

#include <QtGui/QImage>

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
    &VKBackend::do_drawIndexedInstances,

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
    &VKBackend::do_generateTextureMips,
    &VKBackend::do_unhandled,   // generateTextureMipsWithPipeline

    &VKBackend::do_unhandled,   // advance

    // The engine's range timers. No timer is taken: a query keeps its 0 (the per-job GPU times read 0 with Vulkan, as
    // they do on the Mac's OpenGL); counted as handled, so the unhandled count names only what changes a picture
    &VKBackend::do_nothing,     // beginQuery
    &VKBackend::do_nothing,     // endQuery
    &VKBackend::do_nothing,     // getQuery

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

    &VKBackend::do_buildPipelineAhead,
};

VKBackend::VKBackend() {
}

// the device the client's one backend is made on (VKBackend.h, setStartedDevice): written once at start-up on the
// main thread before any gpu::Context exists, read by createBackend
static const vkutil::Context* startedDevice { nullptr };

void VKBackend::setStartedDevice(const vkutil::Context* context) {
    startedDevice = context;
    setLive(context != nullptr);
}

BackendPointer VKBackend::createBackend() {
    if (!startedDevice) {
        vkutil::logLine("the Vulkan backend was asked for before its device was named: this backend draws nothing");
        return std::make_shared<VKBackend>();
    }
    return std::make_shared<VKBackend>(startedDevice);
}

void VKBackend::recycle() const {
    recycleFinished();
}

void VKBackend::beginFrame(VkCommandBuffer commands, bool newFrame) {
    noteFrameBegun();   // the frame count the textures' once-a-frame asks and the remake allowance go by (VKLive.h)
    // The pipeline cache's frame start, BEFORE the per-frame state below is reset: dead gpu objects' entries go, and
    // retired pipelines and layouts whose time has come are destroyed. Every destroy here and below rests on the
    // caller's wait for the frame before's commands. Only at a NEW frame: a present that only composites the frame
    // drawn last again destroys nothing here (the display path says which it is).
    if (newFrame) {
        _pipelines->frameStart();
        _firstContents.layeredTilesRedrawn.newFrame();
    }
    _commands = commands;
    _output = Output();
    _pipeline.bound = VK_NULL_HANDLE;
    _drawsPrepared = _drawsNotPrepared = 0;
    _drawStats = DrawStats();
    // last frame's commands have run (the caller waits for them): its memory, views and descriptor sets are free again
    _scratchUsed = 0;
    _defaultsWritten = DefaultsWritten();   // (the constants block written last lay in that memory)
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
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    // the panels' new pictures (the Mac with Qt 6), copied in before any drawing; with no panel, one load
    if (isLive()) {
        VKTexture::pollPanels(*_context, commands, newFrame);
    }
#endif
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

// What a read-back that was not known finished leaves behind: its buffer, and (when the copy was handed over) the
// fence and the command buffer. A frame known finished is NOT enough to free them: the copy was handed over BEHIND
// the last frame, so that frame's end says nothing about it. Each time the trash is looked through the fence is asked
// once, without a wait: signalled = all three go; not yet = the entry goes back into the trash for a later look
// (only while the backend is live: otherwise it is left, and the handles go with the device). After a lost device
// the trash runs nothing, so nothing is asked.
// Two things a reader of the trash's figures should know: while such an entry waits, every look runs it and so
// counts it as one object destroyed (trashEmptied rises by one a look, though nothing was freed); and an entry
// left for good keeps its buffer's allocation to the device's end, as the entries of a frame never known finished
// do (a build with the allocator's assertions on will say so when the allocator is destroyed).
//
// NO SECOND WAIT BEHIND AN UNFINISHED COPY (physics, 2026-11-30): while a read-back's copy was handed over and is not
// yet seen finished, every later read-back is refused at once, before anything is asked of the device. Without
// this a caller that asks every present would wait the whole bound in each one, and the game loop's next update
// with it. The count falls when that copy's fence is seen signalled (at a look through the trash, so at the
// earliest in the present after); it never falls for an entry left for good, and after a lost device every ask is
// refused anyway. One device is live in the process (VKLive.h), so the count is the process's.
static std::atomic<uint32_t> readBacksNotSeenFinished { 0 };

static void letGoOfReadBack(const vkutil::Context* context, vkutil::Buffer buffer, vkutil::Context::OnceLeft left) {
    destroyLater([context, buffer, left]() mutable {
        if (!context->onceLeftFinished(left)) {
            if (isLive()) {
                letGoOfReadBack(context, buffer, left);
            }
            return;
        }
        const bool wasHandedOver = left.fence != VK_NULL_HANDLE;
        vkutil::destroyBuffer(*context, buffer);
        context->freeOnceLeft(left);
        if (wasHandedOver) {
            readBacksNotSeenFinished.fetch_sub(1, std::memory_order_relaxed);
        }
    });
}

// (the rules are at the declaration and in VKReadBack.h)
bool VKBackend::readFramebuffer(const FramebufferPointer& framebuffer, const Vec4i& region, QImage& destination) {
    // a refusal: before anything is asked of the device and before a byte of the destination is written. Its line
    // names a fixed reason only; the first few are logged, all are counted
    const auto refuse = [this](const char* why) {
        if (_readBacks.refused++ < 8) {
            vkutil::logLine("framebuffer read-back refused: %s", why);
        }
        return false;
    };
    if (!_context) {
        return refuse("this backend has no device");
    }
    if (deviceIsLost()) {
        return refuse("the graphics device was lost");
    }
    if (_context->dry) {
        return refuse("a dry context hands the device nothing");
    }
    if (_commands != VK_NULL_HANDLE) {
        return refuse("asked inside a frame's recording");
    }
    if (readBacksNotSeenFinished.load(std::memory_order_relaxed) != 0) {
        return refuse("an earlier read-back's copy is not yet seen finished (no second wait behind it)");
    }
    if (!framebuffer || framebuffer->isSwapchain()) {
        return refuse("no framebuffer of this backend's own pictures");
    }
    const char* const sizeProblem = readBackSizeProblem(framebuffer->getWidth(), framebuffer->getHeight(), region.x, region.y, region.z,
                                                        region.w, destination.width(), destination.height(),
                                                        destination.format() == QImage::Format_ARGB32);
    if (sizeProblem) {
        return refuse(sizeProblem);
    }
    const TexturePointer texture = framebuffer->getRenderBuffer(0);
    VKTexture* const image = texture ? VKTexture::imageOf(*texture) : nullptr;
    if (!image) {
        return refuse("the framebuffer's colour picture has no image");
    }
    const uint32_t layer = framebuffer->getRenderBufferSubresource(0);
    if (image->samples != VK_SAMPLE_COUNT_1_BIT) {
        return refuse("the picture has several samples a texel (its resolved picture is the one to read)");
    }
    if (image->volume || !(image->aspect & VK_IMAGE_ASPECT_COLOR_BIT) || layer >= image->layers) {
        return refuse("the picture is not a colour layer of a flat, array or cube image");
    }
    // (the image's own extent, not only the framebuffer's: the two are tested apart so neither is trusted for the other)
    if ((uint64_t)region.x + (uint64_t)region.z > image->extent.width || (uint64_t)region.y + (uint64_t)region.w > image->extent.height) {
        return refuse("the image is too small for the region");
    }
    bool swapRedBlue = false;
    if (!readBackFormat(image->format, swapRedBlue)) {
        return refuse("the picture's format is not 8 bits a channel RGBA or BGRA");
    }
    if (image->layout == VK_IMAGE_LAYOUT_UNDEFINED || !image->written.written(layer)) {
        return refuse("the picture was never drawn over its whole extent");
    }

    const auto started = std::chrono::steady_clock::now();
    const auto fail = [this](const char* why) {
        if (_readBacks.failed++ < 8) {
            vkutil::logLine("framebuffer read-back failed: %s (no picture)", why);
        }
        return false;
    };
    const uint64_t bytes = readBackBytes(region.z, region.w);
    vkutil::Buffer buffer;
    if (!vkutil::createBuffer(*_context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vkutil::BufferAccess::CPU_READS, buffer) || !buffer.mapped) {
        vkutil::destroyBuffer(*_context, buffer);   // (made but not mapped: nothing was recorded that names it)
        return fail("its memory could not be made");
    }
    const VkCommandBuffer once = _context->beginOnce();
    if (once == VK_NULL_HANDLE) {
        vkutil::destroyBuffer(*_context, buffer);
        return fail("its command buffer could not be made");
    }
    // the image to a copy's source and back to the layout it had, within these commands: the record of its layout
    // (VKTexture::layout, which the next frame's recording goes by) is the same after them as before
    const VkImageLayout layoutBefore = image->layout;
    image->toLayout(once, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy {};
    copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1 };
    copy.imageOffset = { region.x, region.y, 0 };
    copy.imageExtent = { (uint32_t)region.z, (uint32_t)region.w, 1 };
    vkCmdCopyImageToBuffer(once, image->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer.buffer, 1, &copy);
    // what the copy wrote is read by the CPU next
    VkBufferMemoryBarrier toHost { VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
    toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    toHost.srcQueueFamilyIndex = toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toHost.buffer = buffer.buffer;
    toHost.offset = 0;
    toHost.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(once, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &toHost, 0, nullptr);
    image->toLayout(once, layoutBefore);
    // submitted behind every frame handed over so far, with a fence of its own, and waited for at most
    // READ_BACK_WAIT_NS (the frame wait's own bound): then the bytes are there, or there is no picture
    vkutil::Context::OnceLeft left;
    const vkutil::Context::OnceEnd end = _context->endOnceWithin(once, READ_BACK_WAIT_NS, left);
    const bool ok = end == vkutil::Context::OnceEnd::DONE;
    if (ok) {
        // memory the CPU reads after the GPU wrote it (a no-op where such memory needs none; the tree's allocator,
        // version 2.3, answers nothing here, so there is nothing to test)
        vmaInvalidateAllocation(_context->allocator, buffer.allocation, 0, VK_WHOLE_SIZE);
    }
    if (!ok) {
        // the commands may or may not have run (after a time-out they are still to run), and the device may be
        // lost: nothing more is asked of it here and nothing is waited for again. The image's layout record needs
        // no mending: the commands themselves put the layout back, so once they run it is as the record says.
        // The buffer, the fence and the command buffer go together, later (letGoOfReadBack)
        if (left.fence != VK_NULL_HANDLE) {
            readBacksNotSeenFinished.fetch_add(1, std::memory_order_relaxed);   // before the entry can run
        }
        letGoOfReadBack(_context, buffer, left);
        if (end == vkutil::Context::OnceEnd::TIMED_OUT) {
            ++_readBacks.timedOut;
            return fail("the device did not finish the copy inside the wait's bound");
        }
        return fail("the device did not complete the copy");
    }
    // every byte of the region, in one step that cannot stop half way
    readBackRows((const uint8_t*)buffer.mapped, region.z, region.w, swapRedBlue, destination.bits(), (size_t)destination.bytesPerLine());
    vkutil::destroyBuffer(*_context, buffer);   // the wait is over: no command names it any more
    ++_readBacks.done;
    _readBacks.bytes += bytes;
    const uint64_t ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count();
    _readBacks.nsMax = std::max(_readBacks.nsMax, ns);
    _readBacks.nsTotal += ns;
    return true;
}

void VKBackend::downloadFramebuffer(const FramebufferPointer& srcFramebuffer, const Vec4i& region, QImage& destImage) {
    if (!readFramebuffer(srcFramebuffer, region, destImage)) {
        destImage = QImage();
    }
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
        _output.formatsKnown = false;
        _sets.dirty[1] = true;   // what may be read depends on what is drawn to
    }
    return true;
}

void VKBackend::endRendering() {
    if (_output.rendering) {
        _context->endRendering(_commands);
        _output.rendering = false;
        _output.formatsKnown = false;   // read again at the next draw or begin: the framebuffer's pictures may be others by then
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

bool VKBackend::targetFormats() {
    if (_output.formatsKnown) {
        return true;
    }
    const FramebufferPointer& framebuffer = _output.framebuffer;
    if (!framebuffer || framebuffer->isSwapchain()) {
        return false;   // the window's own images: not yet
    }
    VkFormat colours[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
    uint32_t colourCount = 0;
    VkFormat depth = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    for (uint32_t slot = 0; slot < Framebuffer::MAX_NUM_RENDER_BUFFERS; ++slot) {
        const TexturePointer& texture = framebuffer->getRenderBuffer(slot);
        if (!texture) {
            continue;   // an empty slot: no format
        }
        const VKTexture* target = VKTexture::sync(*_context, *texture);
        if (!target || !(target->aspect & VK_IMAGE_ASPECT_COLOR_BIT)) {
            return false;
        }
        colours[slot] = target->format;
        samples = target->samples;
        colourCount = slot + 1;
    }
    if (const TexturePointer& texture = framebuffer->getDepthStencilBuffer()) {
        const VKTexture* target = VKTexture::sync(*_context, *texture);
        if (!target || !(target->aspect & VK_IMAGE_ASPECT_DEPTH_BIT)) {
            return false;
        }
        depth = target->format;
        samples = target->samples;
    }
    if (colourCount == 0 && depth == VK_FORMAT_UNDEFINED) {
        return false;
    }
    memcpy(_output.colours, colours, sizeof(_output.colours));
    _output.colourCount = colourCount;
    _output.depth = depth;
    _output.samples = samples;
    _output.formatsKnown = true;
    return true;
}

void VKBackend::clearWholeLayer(VKTexture& target, uint32_t layer) {
    const bool colour = (target.aspect & VK_IMAGE_ASPECT_COLOR_BIT) != 0;
    VkRenderingAttachmentInfo attachment { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    attachment.imageView = target.layerView(layer);
    attachment.imageLayout = colour ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (attachment.imageView == VK_NULL_HANDLE) {
        ++_firstContents.marksWithheldNoView;
        return;   // no such layer, or its view could not be made: nothing is recorded and nothing is marked
    }
    VkRenderingInfo info { VK_STRUCTURE_TYPE_RENDERING_INFO };
    info.renderArea = { { 0, 0 }, target.extent };
    info.layerCount = 1;
    if (colour) {
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &attachment;
    } else {
        info.pDepthAttachment = (target.aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? &attachment : nullptr;
        info.pStencilAttachment = (target.aspect & VK_IMAGE_ASPECT_STENCIL_BIT) ? &attachment : nullptr;
    }
    _context->beginRendering(_commands, &info);
    _context->endRendering(_commands);
    target.written.mark(layer);
}

// The name is compared where the backend first meets the framebuffer OBJECT (a framebuffer is named when it is made,
// Framebuffer::create); every later ask is one find in the backend's own table. The framebuffer's backend place
// (gpuObject) is neither read nor written: the OpenGL backend keeps its own object there and reads it by a plain cast.
// The recording thread's only.
ShadowAtlas VKBackend::atlasOf(const FramebufferPointer& framebuffer) {
    const ShadowAtlas atlas = _atlasNotes.get(framebuffer, [](const Framebuffer& made) { return shadowAtlasOf(made.getName()); });
    _firstContents.framebufferNotesMade = _atlasNotes.made;
    _firstContents.framebufferNotesNotKept = _atlasNotes.notKept;
    return atlas;
}

void VKBackend::sayPassSplit(const Texture* texture, const VKTexture& image, const char* why) {
    if (!_passSplitsSaid.again(PASS_SPLIT_LINES)) {
        return;   // (one compare at every later split; no string is built)
    }
    std::string program = "no program set";
    if (_pipeline.pipeline && _pipeline.pipeline->getProgram()) {
        const auto& shaders = _pipeline.pipeline->getProgram()->getShaders();
        program = (shaders.size() > 0 && shaders[0] ? shaders[0]->getSource().name : std::string("?")) + " + "
            + (shaders.size() > 1 && shaders[1] ? shaders[1]->getSource().name : std::string("?"));
    }
    // the wall clock as the late-pipeline line's (VKPipeline.cpp, sayLate): milliseconds since 1970
    const long long wallMs = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    // (a target's texture has no file name: its size, layers and format say which it is; no address in the line)
    vkutil::logLine("pass split, line %u of at most %u, at wall clock %lld ms: a pass on \"%.96s\" was ended and begun again so that texture "
                    "\"%.60s\" (%u x %u, %u layers, format %d) could be read (%s); program %.200s",
                    _passSplitsSaid.said, PASS_SPLIT_LINES, wallMs, _output.framebuffer ? _output.framebuffer->getName().c_str() : "(none)",
                    texture ? fileNameOnly(texture->source()).c_str() : "(not named)", image.extent.width, image.extent.height, image.layers,
                    (int)image.format, why, program.c_str());
}

bool VKBackend::clearUnwrittenLayers(VKTexture& target, uint32_t count, const Texture* named) {
    if (count == 0 || count > target.layers) {
        return false;
    }
    // After a try in which a layer's view could not be made, the next try waits CLEAR_RETRY_FRAMES frames
    // (performance, 11-22): nothing is marked by such a try, and without the wait every later bind of the texture
    // would end the open pass and ask the driver for the view again, a pass split per draw. The stand-in answers
    // meanwhile. In a tool frameNumber() never moves, so there one failed try means never again in that run: the
    // stand-in answers to its end (it fails safe).
    // What the unwritten layers and their smaller levels hold meanwhile: whatever the image's memory held when it
    // was made, and nothing reads it: a view covering an unwritten layer is answered by the stand-in, and a mip fill
    // from one is refused and counted (do_generateTextureMips).
    static const uint64_t CLEAR_RETRY_FRAMES = 30;
    if (target.clearTriedAtFrame != UINT64_MAX && frameNumber() - target.clearTriedAtFrame < CLEAR_RETRY_FRAMES) {
        return false;
    }
    // The views first: the open pass is ended and the layout moved ONLY when a clear will be recorded. Each layer's
    // answer is kept for the loop below (layerView does not keep a view that could not be made, so asking twice
    // would ask the driver twice): a bit a layer for the first 64, and a layer past them is asked again there.
    bool anyView = false, everyView = true;
    uint64_t viewMade = 0;
    for (uint32_t layer = 0; layer < count; ++layer) {
        if (!target.written.written(layer)) {
            const bool made = target.layerView(layer) != VK_NULL_HANDLE;
            anyView = anyView || made;
            everyView = everyView && made;
            if (made && layer < 64) {
                viewMade |= uint64_t(1) << layer;
            }
        }
    }
    if (!everyView) {
        target.clearTriedAtFrame = frameNumber();
        ++_firstContents.marksWithheldNoView;
    }
    if (!anyView) {
        return false;
    }
    if (_output.rendering) {
        sayPassSplit(named, target, "a layer of it got its first clear");
        endRendering();
        ++_drawStats.restartsForTextures;
        ++_firstContents.passesRestartedForTextures;
    }
    target.toLayout(_commands, (target.aspect & VK_IMAGE_ASPECT_COLOR_BIT) ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                                                           : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    for (uint32_t layer = 0; layer < count; ++layer) {
        // 'written' first: a written layer past the 64 kept answers is not asked for its view again (performance, 11-22)
        if (target.written.written(layer)) {
            continue;
        }
        const bool made = layer < 64 ? (viewMade >> layer) & 1u : target.layerView(layer) != VK_NULL_HANDLE;
        if (made) {
            clearWholeLayer(target, layer);   // zeros in every aspect; marks the layer
            if (target.written.written(layer)) {
                ++_firstContents.firstClearsAtSample;   // counted only when the clear was recorded
            }
        }
    }
    return target.written.written(0, count);
}

// The target's formats are NOT read here: they are targetFormats()'s (the same answer a draw's pipeline key was built
// from). What this walk does check is that every picture it is about to begin with has exactly that format and sample
// count; if one does not, the target is not begun (a pipeline made for other formats would be sent against it).
bool VKBackend::beginRendering(const Clear& clear) {
    if (_output.rendering) {
        return true;
    }
    const FramebufferPointer& framebuffer = _output.framebuffer;
    if (!framebuffer || framebuffer->isSwapchain()) {
        return false;   // the window's own images: not yet
    }
    if (!targetFormats()) {
        return false;
    }
    VkRenderingAttachmentInfo colours[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
    VKTexture* colourTargets[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
    VKTexture* depthTarget = nullptr;
    bool asRead = true, oneSize = true;
    uint32_t colourCount = 0;
    VkExtent2D extent { 0, 0 };
    for (uint32_t slot = 0; slot < Framebuffer::MAX_NUM_RENDER_BUFFERS; ++slot) {
        VkRenderingAttachmentInfo& attachment = colours[slot];
        attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        const TexturePointer& texture = framebuffer->getRenderBuffer(slot);
        if (!texture) {
            asRead = asRead && _output.colours[slot] == VK_FORMAT_UNDEFINED;
            continue;   // an empty slot stays a null view, which a draw's output to it skips
        }
        VKTexture* target = VKTexture::sync(*_context, *texture);
        if (!target || !(target->aspect & VK_IMAGE_ASPECT_COLOR_BIT)) {
            return false;
        }
        asRead = asRead && target->format == _output.colours[slot] && target->samples == _output.samples;
        target->toLayout(_commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        attachment.imageView = target->layerView(framebuffer->getRenderBufferSubresource(slot));
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = (clear.masks & (1u << slot)) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment.clearValue.color = clear.colour;
        colourTargets[slot] = target;
        oneSize = oneSize && (colourCount == 0 || (extent.width == target->extent.width && extent.height == target->extent.height));
        colourCount = slot + 1;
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
        asRead = asRead && target->format == _output.depth && target->samples == _output.samples;
        if (target->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) {
            stencil = depth;
            stencil.loadOp = (clear.masks & Framebuffer::BUFFER_STENCIL) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            hasStencil = true;
        }
        depthTarget = target;
        oneSize = oneSize && (colourCount == 0 || (extent.width == target->extent.width && extent.height == target->extent.height));
        if (colourCount == 0 || target->extent.width < extent.width || target->extent.height < extent.height) {
            extent = target->extent;
        }
    }
    if (colourCount == 0 && !hasDepth) {
        return false;
    }
    if (!asRead || colourCount != _output.colourCount || (!hasDepth && _output.depth != VK_FORMAT_UNDEFINED)) {
        // never expected (every log reads 0 of these lines): the formats are read again at the next draw
        _output.formatsKnown = false;
        if (++_targetsNotBegun <= 8) {
            vkutil::logLine("target not begun: \"%.96s\": its pictures are not of the formats read for it", framebuffer->getName().c_str());
        }
        return false;
    }
    // First contents (VKWritten.h): a layer not yet written whole is never loaded. Where the pass's area is the whole
    // layer its load operation becomes a clear (the batch's value where the batch named one, else zeros); where it is
    // not, the layer first gets a pass of its own. After this block every attachment layer of the pass is written.
    if (!oneSize) {
        ++_firstContents.areasNotOfOneSize;
    }
    const auto covers = [&](const VKTexture& target) { return target.extent.width == extent.width && target.extent.height == extent.height; };
    for (uint32_t slot = 0; slot < colourCount; ++slot) {
        VKTexture* target = colourTargets[slot];
        const uint32_t layer = target ? framebuffer->getRenderBufferSubresource(slot) : 0;
        if (!target || target->written.written(layer)) {
            continue;
        }
        const BeginChoice choice = beginChoice(false, (clear.masks & (1u << slot)) != 0, covers(*target));
        ++_firstContents.firstClears;
        if (choice.ownPassFirst) {
            ++_firstContents.firstClearsByOwnPass;
            clearWholeLayer(*target, layer);
            continue;
        }
        if (choice.forced) {
            colours[slot].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colours[slot].clearValue.color = VkClearColorValue {};
        }
        // (a null view is skipped by the pass: nothing is written, so nothing is marked)
        if (!markWhenViewed(target->written, layer, colours[slot].imageView != VK_NULL_HANDLE)) {
            ++_firstContents.marksWithheldNoView;
        }
    }
    if (depthTarget) {
        const uint32_t layer = framebuffer->getDepthStencilBufferSubresource();
        if (!depthTarget->written.written(layer)) {
            const bool depthNamed = (clear.masks & Framebuffer::BUFFER_DEPTH) != 0;
            const bool stencilNamed = (clear.masks & Framebuffer::BUFFER_STENCIL) != 0;
            ++_firstContents.firstClears;
            if (beginChoice(false, depthNamed, covers(*depthTarget)).ownPassFirst) {
                ++_firstContents.firstClearsByOwnPass;
                clearWholeLayer(*depthTarget, layer);
            } else {
                // every aspect the image has: one named alone must not leave the other loaded unwritten
                const VkClearDepthStencilValue value { depthNamed ? clear.depth : 0.0f, stencilNamed ? clear.stencil : 0u };
                depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                depth.clearValue.depthStencil = value;
                stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                stencil.clearValue.depthStencil = value;
                if (!markWhenViewed(depthTarget->written, layer, depth.imageView != VK_NULL_HANDLE)) {
                    ++_firstContents.marksWithheldNoView;
                }
            }
        }
    }
    VkRenderingInfo info { VK_STRUCTURE_TYPE_RENDERING_INFO };
    info.renderArea = { { 0, 0 }, extent };
    info.layerCount = 1;
    info.colorAttachmentCount = colourCount;
    info.pColorAttachments = colours;
    info.pDepthAttachment = hasDepth ? &depth : nullptr;
    info.pStencilAttachment = hasStencil ? &stencil : nullptr;
    _context->beginRendering(_commands, &info);
    // (one read of the framebuffer object's note a pass; the name is compared once an object: atlasOf)
    switch (atlasOf(framebuffer)) {
        case ShadowAtlas::Working: ++_firstContents.shadowAtlasPasses; break;
        case ShadowAtlas::Static: ++_firstContents.shadowStaticAtlasPasses; break;
        case ShadowAtlas::None: break;
    }
    if (_logTargets) {
        const TexturePointer& first = framebuffer->getRenderBuffer(0);
        const TexturePointer& depthTexture = framebuffer->getDepthStencilBuffer();
        const VKTexture* firstTarget = first ? VKTexture::imageOf(*first) : nullptr;
        const VKTexture* depthTarget = depthTexture ? VKTexture::imageOf(*depthTexture) : nullptr;
        // (no address in the line: security, 11-21)
        vkutil::logLine("VKTARGET %u \"%.96s\" %u x %u, %u colour (format %d, %d samples), depth format %d, clear mask 0x%08x "
                        "colour %.3f %.3f %.3f %.3f depth %.3f", _output.starts, framebuffer->getName().c_str(), extent.width, extent.height,
                        colourCount, firstTarget ? (int)firstTarget->format : 0, firstTarget ? (int)firstTarget->samples : 0,
                        depthTarget ? (int)depthTarget->format : 0, clear.masks, clear.colour.float32[0], clear.colour.float32[1],
                        clear.colour.float32[2], clear.colour.float32[3], clear.depth);
    }
    if (framebuffer->getRenderBuffer(0)) {
        _seenTargets[framebuffer->getName()] = framebuffer->getRenderBuffer(0);
    }
    _output.rendering = true;
    _output.extent = extent;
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
        // (every attachment here was written whole when its pass began: beginRendering)
        ++_firstContents.clearsInsidePass;
        if (scissored) {
            ++_firstContents.clearsInsidePassScissored;
        }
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
    // The key's two numbers are taken here, each with a checked cast, when ANOTHER object is set (the one in use is
    // held by _pipeline.pipeline, so its address is no other object's meanwhile); a draw copies them. The state's
    // content number is also taken again when the SAME object is set and its state's stamp is not the one the number
    // was taken at (a state changed in place: one integer compare a set; never expected, counted in the cache).
    const bool another = pipeline != _pipeline.pipeline || (pipeline && (_pipeline.stateId == 0 || _pipeline.programSerial == 0));
    if (another || (pipeline && pipeline->getState() && pipeline->getState()->getStamp() != _pipeline.stateStamp)) {
        _pipeline.stateStamp = 0;
        _pipeline.stateId = pipeline ? VKPipelineCache::stateNumber(*pipeline, _pipeline.stateStamp) : 0;
    }
    if (another) {
        _pipeline.programSerial = (pipeline && pipeline->getProgram()) ? VKPipelineCache::programNumber(*pipeline->getProgram()) : 0;
        _pipeline.noVertexInput = false;   // until the modules below are known to be there
    }
    _pipeline.pipeline = pipeline;
    _pipeline.scissorEnable = pipeline && pipeline->getState() && pipeline->getState()->isScissorEnable();
    if (!pipeline || !pipeline->getProgram()) {
        return true;   // no pipeline: the reset
    }
    bool ok = true;
    const Shader::Shaders& shaders = pipeline->getProgram()->getShaders();
    const VKShader* vertexModule = nullptr;
    for (size_t stage = 0; stage < shaders.size(); ++stage) {
        const ShaderPointer& shader = shaders[stage];
        if (!shader) {
            continue;
        }
        bool madeNow = false;
        const VKShader* module = VKShader::sync(*_context, *shader, madeNow);
        if (madeNow) {
            ++(module ? _shadersMade : _shadersFailed);
        }
        ok = ok && module;
        if (stage == Shader::VERTEX) {
            vertexModule = module;
        }
    }
    if (another && ok) {
        // once another pipeline is set, never at a draw: one atomic read after the program's first ask
        _pipeline.noVertexInput = VKPipelineCache::programTakesNoVertexInput(*pipeline->getProgram(), vertexModule);
    }
    return ok;
}

bool VKBackend::do_setInputFormat(const Batch& batch, size_t paramOffset) {
    if (!_commands) {
        return false;
    }
    const Stream::FormatPointer format = batch._streamFormats.get(batch._params[paramOffset]._uint);
    // The colour for unfed inputs, the callers' rule (VKBackend.h): every caller sets its format, then its colour,
    // then draws (GeometryCache::renderShape: "Color must be set after input format"; the mesh parts: bindMesh, then
    // the colour). So each format command puts the colour back to white and a colour set after it holds until the
    // next format command. Nothing is carried from an earlier draw or frame. (OpenGL settles the colour at the DRAW,
    // after the batch's colour command for it, so there the first draw after a changed format loses its colour to
    // white and a draw that sets none reads what the last one left: an outcome that depends on the draw order.)
    if (_input.colour != Vec4(1.0f)) {
        _input.colour = Vec4(1.0f);
        _input.defaultsOffset = NO_OFFSET;   // written again at the next draw that reads it
    }
    // The pipeline key names the format's CONTENT. Its number is asked at each draw from the format itself
    // (issueDraw; the format keeps it, so the ask walks nothing), never kept here: a format changed in place while
    // it is the one set has another number at its next draw.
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
