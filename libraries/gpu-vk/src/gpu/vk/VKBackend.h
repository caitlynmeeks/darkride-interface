//
//  VKBackend.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  Darkride's own Vulkan backend for the gpu library (LAB: team/rendering/VULKAN-BENCH-M1.md). First cut: the walk
//  over a batch's commands and the count of which are handled, so the bench can say what share of a saved frame the
//  backend covers as it grows. A command counts as handled only when the backend really does its work.
//
#pragma once

#include <set>
#include <string>
#include <unordered_map>
#include <gpu/Batch.h>
#include <gpu/Context.h>
#include <gpu/Framebuffer.h>
#include <vk/Context.h>

#include "VKPipeline.h"
#include "VKReadBack.h"
#include "VKWritten.h"

#include <map>
#include <memory>

#include <array>
#include <string>

namespace gpu { namespace vk {

class VKTexture;

// The colour a draw's unfed vertex inputs read (OpenGL's current attribute value) follows ONE fixed rule, the callers'
// own: every caller of Batch::_glColor4f sets its format, then its colour, then draws. So each format command puts
// the colour back to white, and a colour set after it holds until the next format command: a draw reads its own
// item's colour or white, whatever was drawn before it (VKBackend::do_setInputFormat). No variable chooses another.

class VKBackend : public Backend {
public:
    // without a device: only the walk and the count (nothing that needs a device is handled)
    VKBackend();
    // with a device: commands are recorded into the command buffer given to beginFrame
    explicit VKBackend(const vkutil::Context* context);
    ~VKBackend() override;

    // THE CLIENT'S ONE BACKEND (gpu::Context::init<VKBackend>() names createBackend, and every gpu::Context made
    // afterwards asks it). setStartedDevice is THE ONE PLACE the started device is named: the start-up code that
    // made the device (the BackendChoice record's startBackend function) calls it once, with the device, as its
    // last step before gpu::Context::init<VKBackend>(), on the main thread, before any gpu::Context exists. It
    // also turns the live rules on (VKLive.h). A start that fails before that step never calls it; a start that
    // has called it does not fail afterwards (gpu::Context::init runs once in a process: another backend's init
    // would then do nothing). The device must outlive every backend made on it. One device a process.
    // createBackend with no device named: one log line, and a backend without a device (it walks and counts the
    // batches and draws nothing); never a null backend, which gpu::Context's users would read through.
    static void setStartedDevice(const vkutil::Context* context);
    static void init() {}
    static BackendPointer createBackend();
    // whether this backend was made on a device (false: the walk-and-count backend of the default constructor)
    bool hasDevice() const { return _context != nullptr; }

    const std::string& getVersion() const override;
    void render(const Batch& batch) override;
    void syncCache() override {}
    void syncProgram(const gpu::ShaderPointer& program) override {}
    // every round of the display path: what died in a frame known finished is destroyed (VKLive.h); waits for nothing
    void recycle() const override;
    // A FRAMEBUFFER'S COLOUR PICTURE READ BACK TO MEMORY (VKReadBack.h has the rule: every byte of the region, or
    // false and no picture). Paid only when asked: nothing is made, kept or recorded for it until a call, and
    // nothing stays behind after one. true = every texel of the region was written to the destination's first
    // region.z texels of its first region.w rows, in ARGB32's memory order, rows in the image's own order.
    // WHERE IT MAY BE CALLED: on the thread that executes frames, BETWEEN frames (after endFrame, and after the
    // frame's commands were handed to the device: the copy goes through a command buffer of its own that is
    // submitted behind them and WAITED for, at most READ_BACK_WAIT_NS: the caller pays that frame's remaining GPU
    // time or the bound, and a copy not finished inside it is a false answer), with whatever lock the display path
    // holds round its own use of the device's queue. Inside a frame's recording it is refused, and so is every ask
    // while an earlier read-back's copy is not yet seen finished: one wait of the bound, never one a present.
    // It reads the image the framebuffer's first colour picture HAS (it never makes one), one sample a texel,
    // 8 bits a channel RGBA or BGRA, and only a layer that was written over its whole extent: a picture never
    // drawn is refused, never read. The image's layout is put back as it was within the same commands, so the
    // backend's record of it is the same after a call as before, done or failed.
    // It never notes the device lost and never notes a frame finished (both are the display path's: VKLive.h); a
    // false answer after a failed wait is the caller's to act on.
    bool readFramebuffer(const FramebufferPointer& framebuffer, const Vec4i& region, QImage& destination);
    // gpu::Backend's call: readFramebuffer, and on false the destination is made a NULL picture (the base call
    // has no answer to give: a caller must find no picture rather than one that was not read)
    void downloadFramebuffer(const FramebufferPointer& srcFramebuffer, const Vec4i& region, QImage& destImage) override;
    const ReadBackCounts& getReadBackCounts() const { return _readBacks; }
    bool supportedTextureFormat(const gpu::Element& format) override { return true; }
    bool isTextureManagementSparseEnabled() const override { return false; }

    // how many of each command the batches rendered so far held, and how many of those this backend handled
    struct Coverage {
        std::array<uint64_t, Batch::NUM_COMMANDS> seen {};
        std::array<uint64_t, Batch::NUM_COMMANDS> handled {};
        uint64_t batches { 0 };
    };
    const Coverage& getCoverage() const { return _coverage; }
    void resetCoverage() { _coverage = Coverage(); }

    // One frame's batches are rendered between these two: commands go into this command buffer, which the caller
    // begins, ends and submits. endFrame closes whatever target is still being drawn to.
    // newFrame false: a present that shows the frame drawn last again and only composites; the pipeline cache's
    // frame start (its destroys of retired pipelines) is then not run. The display path says which it is.
    void beginFrame(VkCommandBuffer commands, bool newFrame = true);
    void endFrame();
    // LAB (performance's item 2, 11-14): the frame's recording goes on in another command buffer (already begun), so
    // the caller can hand the first one to the GPU while the rest is still being recorded. Between batches only.
    // Returns whether drawing to a target was open and had to be ended for it (it begins again, loading, at the next draw)
    bool continueIn(VkCommandBuffer commands);
    // how many times drawing to a target began this frame, and how many of those began with a clear (the cheap
    // start on a tile-based GPU)
    uint32_t getRenderingStarts() const { return _output.starts; }
    uint32_t getRenderingStartsCleared() const { return _output.startsCleared; }
    // prints one "VKTARGET" line each time drawing to a target begins (for one replay's reading)
    void setLogTargets(bool log) { _logTargets = log; }
    // shader modules made so far, and how many shaders had none to make (no SPIR-V, or the device refused it)
    uint32_t getShaderModulesMade() const { return _shadersMade; }
    uint32_t getShaderModulesFailed() const { return _shadersFailed; }
    // Vulkan pipelines made so far, and this frame's draws that found one / found none
    const VKPipelineCache* getPipelineCache() const { return _pipelines.get(); }
    // the display path's word that the loading screen has gone (true) or is back (false), on the thread that
    // executes frames; handed to the pipeline cache (VKPipeline.h, setAfterLoading)
    void setAfterLoading(bool after) {
        if (_pipelines) {
            _pipelines->setAfterLoading(after);
        }
    }
    uint32_t getDrawsPrepared() const { return _drawsPrepared; }
    uint32_t getDrawsNotPrepared() const { return _drawsNotPrepared; }
    uint32_t getBuildAheadNotAsked() const { return _buildAheadNotAsked; }
    // this frame's draws issued to the device, and what they were given
    struct DrawStats {
        uint32_t issued { 0 };
        uint32_t notIssued { 0 };
        uint32_t realTextures { 0 };       // texture bindings fed from an image this backend holds (a target drawn earlier)
        uint32_t standInTextures { 0 };    // texture bindings fed a one-texel stand-in (textures from files: not yet)
        // the stand-ins by kind (performance, 11-14): no texture bound at all; a texture with no image (a file's that
        // could not be made, another context's); an image never drawn or filled; an image of the wrong kind for the binding
        uint32_t standInUnset { 0 }, standInNoImage { 0 }, standInNeverDrawn { 0 }, standInMismatch { 0 };
        uint32_t feedbackTextures { 0 };   // of the stand-ins: the texture was the target being drawn to
        uint32_t standInBuffers { 0 };     // uniform or resource buffer bindings the batch left unset
        uint32_t restartsForTextures { 0 };// drawing to a target stopped and began again so an image could be read
        uint32_t descriptorSets { 0 };     // descriptor sets written
        uint32_t descriptorSetsReused { 0 };   // sets found again by their contents instead of written
        uint64_t scratchBytes { 0 };       // per-frame memory used (cameras, object transforms, draw call infos)
        // the constants a draw's unfed vertex inputs read (OpenGL's current attribute values; issueDraw): blocks
        // written to this frame's memory, and draws that found the block written last holding their colour
        uint32_t constantsWritten { 0 }, constantsReused { 0 };
        // drawIndexedInstances left out because the batch's instance lists did not fit this frame's memory
        uint32_t instanceListsNotWritten { 0 };
        // Never expected (pass line 0 in every log). Writes the frame's memory had no room for (every scratchWrite
        // that handed back no offset), and draws left out because their constants block was one of them
        uint32_t frameMemoryFull { 0 };
        uint32_t constantsNotWritten { 0 };
    };
    const DrawStats& getDrawStats() const { return _drawStats; }
    // First contents (VKWritten.h has the rule), since the start. Plain counters of the recording thread.
    struct FirstContents {
        uint64_t firstClears { 0 };           // attachment layers given their first clear by the backend
        uint64_t firstClearsByOwnPass { 0 };  // of those: by a pass of their own (the begin's area was not the whole layer)
        uint64_t clearsBeforeCopy { 0 };      // passes with a clear on load before a copy or resolve into part of a layer
        uint64_t clearsInsidePass { 0 };      // clears recorded inside an open pass
        uint64_t clearsInsidePassScissored { 0 };   // of those: cut by the scissor rectangle
        uint64_t standInsByLayout { 0 };      // bindings fed the stand-in: the image was never drawn or copied into
        uint64_t standInsByLayer { 0 };       // bindings fed the stand-in: a layer the view covers is unwritten
        uint64_t readsRefused { 0 };          // copies, resolves and mip fills not done: their source is unwritten
        uint64_t areasNotOfOneSize { 0 };     // begins whose attachments were not all of one size
        uint64_t standInsNotMade { 0 };       // stand-ins whose first contents could not be recorded (never expected)
        // writes outside a pass, by kind (the writers list), and the two never-expected cases beside them
        uint64_t blits { 0 }, resolves { 0 }, mipGenerations { 0 }, mipLevels { 0 };
        uint64_t blitsRefused { 0 };          // batch.blit calls not carried out
        uint64_t blitsIntoSeveralSamples { 0 };   // blits whose destination has several samples a texel
        // a blit or resolve whose destination was already in the transfer layout (toLayout then records nothing):
        // a barrier of the same layout was recorded between the write before it and this one (the writers list,
        // rows 7 and 8). Never more than blits + resolves.
        uint64_t sameLayoutBarriersAdded { 0 };
        // one-sample depth copies carried out (a light's shadow tile from its static tile, #262), and their texels
        uint64_t depthCopies { 0 }, depthCopyTexels { 0 };
        // layers of an array or cube given their pass clear when a view covering them was first sampled (a layer
        // nothing had drawn yet: an unused cookie slot, an inactive cascade), so the rest of the array is read for real
        uint64_t firstClearsAtSample { 0 };
        // the same clear, given before a mip fill of an array with a layer nothing had drawn (once a layer)
        uint64_t firstClearsForMips { 0 };
        // never expected: a layer NOT marked written because its attachment view could not be made (the pass wrote
        // nothing to it)
        uint64_t marksWithheldNoView { 0 };
        // passes ended and begun again so a texture could be read (a bound image moved to the read layout, or a
        // layer given its clear at its first sample, while a pass was open): each one splits a pass in two. Since the
        // start; DrawStats::restartsForTextures is the same count for one frame.
        uint64_t passesRestartedForTextures { 0 };
        // passes begun on the lights' two shadow atlases (ShadowAtlas, VKWritten.h): the working one and its static
        // twin. A pass ended and begun again (the count above) is two. Not the once-ever first-contents clear of a layer.
        uint64_t shadowAtlasPasses { 0 }, shadowStaticAtlasPasses { 0 };
        // depth copies whose destination is the working shadow atlas = light tiles redrawn starting from their
        // static tile ("layered"), and the most in one frame
        CountWithMostAFrame layeredTilesRedrawn;
        // notes made by atlasOf (a copy of its table's count): one small allocation for each framebuffer OBJECT first
        // met at a pass begin or a depth copy. A steady view makes none (performance, 11-22: a count that rises in every 10 s line means some
        // code makes framebuffer objects anew every frame, and then the note must live in storage the object has).
        uint64_t framebufferNotesMade { 0 };
        uint64_t framebufferNotesNotKept { 0 };   // never expected: over MAX_FRAMEBUFFER_NOTES framebuffers alive at once
        std::vector<std::string> standInNames;   // the first 8 textures fed a stand-in by their layers, file name alone
    };
    const FirstContents& getFirstContents() const { return _firstContents; }
    // for looking into a frame: the first colour texture of a framebuffer of this name that was drawn or copied to
    TexturePointer getSeenTarget(const std::string& name) const {
        const auto found = _seenTargets.find(name);
        return found == _seenTargets.end() ? TexturePointer() : found->second;
    }
    // with setLogTargets: one "VKDRAW" line for each draw to the framebuffer of this name (what each texture binding got)
    void setLogDrawsTo(const std::string& name) { _logDrawsTo = name; }
    // LAB (performance, 11-14): the textures a binding named that have no image (each once: its name and what kind of texture it is)
    const std::vector<std::string>& getNoImageTextures() const { return _noImageNames; }
    // Not empty once a program asked for something the backend cannot feed at all (a kind of binding it doesn't
    // know): what it was. Such a frame must not be handed to the device; the caller refuses the whole replay.
    const std::string& getRefusal() const { return _refusal; }

    // LAB (performance, 11-14): a clock in each stage of a draw's work, for passes run AFTER the timed ones and never
    // timed as a whole (the clocks cost time themselves: the numbers say which stage is large, not how long a pass is).
    // Off, a stage costs one untaken branch. A stage's time leaves out the stages inside it.
    enum Stage {
        STAGE_SET_CONTENTS,      // what a draw's descriptor sets name, gathered (buffers and textures looked up)
        STAGE_SET_KEY_LOOKUP,    // a set's key built from that and looked up among the sets made
        STAGE_SET_ALLOCATE,      // vkAllocateDescriptorSets
        STAGE_SET_WRITE,         // vkUpdateDescriptorSets
        STAGE_PIPELINE_LOOKUP,   // the program's layout and the draw's pipeline found
        STAGE_SCRATCH,           // copies into the per-frame memory
        STAGE_COMMANDS,          // the draw's vkCmd calls (with the vertex and index buffers looked up between them)
        NUM_STAGES
    };
    struct StageTimes {
        uint64_t ns[NUM_STAGES] {};
        uint32_t calls[NUM_STAGES] {};
        // the walk itself, by batch command: each command's whole time (the stages run inside it are part of it) and count
        uint64_t commandNs[Batch::NUM_COMMANDS] {};
        uint32_t commandCalls[Batch::NUM_COMMANDS] {};
        uint64_t beginBatchNs { 0 };
    };
    // LAB (11-14): descriptor sets alive now, the pool's size in sets, and how many times the kept sets were all dropped
    uint32_t getSetsAlive() const {
        return (uint32_t)(keepSetsLevel() >= 2 ? _keptSetsByHash.size() : keepSets() ? _keptSets.size() : _setCache.size());
    }
    uint32_t getKeptKeyClashes() const { return _keptKeyClashes; }
    static uint32_t getSetPoolSize() { return SET_POOL_SETS; }
    uint32_t getKeptSetDrops() const { return _keptDrops; }
    void setStageClocks(bool on) { _stageClocksOn = on; }
    void resetStageTimes() { _stageTimes = StageTimes(); }
    const StageTimes& getStageTimes() const { return _stageTimes; }

private:
    // a command's work; returns whether the backend handled it
    using CommandCall = bool (VKBackend::*)(const Batch& batch, size_t paramOffset);
    static const CommandCall _commandCalls[Batch::NUM_COMMANDS];

    bool do_unhandled(const Batch& batch, size_t paramOffset) { return false; }
    // a command that asks nothing of this backend (a profiling marker)
    bool do_nothing(const Batch& batch, size_t paramOffset) { return true; }

    bool do_setFramebuffer(const Batch& batch, size_t paramOffset);
    bool do_clearFramebuffer(const Batch& batch, size_t paramOffset);
    bool do_setViewportTransform(const Batch& batch, size_t paramOffset);
    bool do_setStateScissorRect(const Batch& batch, size_t paramOffset);
    bool do_setPipeline(const Batch& batch, size_t paramOffset);
    bool do_setInputFormat(const Batch& batch, size_t paramOffset);
    bool do_draw(const Batch& batch, size_t paramOffset);
    bool do_drawIndexed(const Batch& batch, size_t paramOffset);
    bool do_drawInstanced(const Batch& batch, size_t paramOffset);
    bool do_drawIndexedInstanced(const Batch& batch, size_t paramOffset);
    bool do_drawIndexedInstances(const Batch& batch, size_t paramOffset);
    bool do_setInputBuffer(const Batch& batch, size_t paramOffset);
    bool do_setIndexBuffer(const Batch& batch, size_t paramOffset);
    bool do_setModelTransform(const Batch& batch, size_t paramOffset);
    bool do_setViewTransform(const Batch& batch, size_t paramOffset);
    bool do_setProjectionTransform(const Batch& batch, size_t paramOffset);
    bool do_setProjectionJitter(const Batch& batch, size_t paramOffset);
    bool do_setUniformBuffer(const Batch& batch, size_t paramOffset);
    bool do_setResourceBuffer(const Batch& batch, size_t paramOffset);
    bool do_setResourceTexture(const Batch& batch, size_t paramOffset);
    bool do_setResourceTextureTable(const Batch& batch, size_t paramOffset);
    bool do_blit(const Batch& batch, size_t paramOffset);
    bool do_generateTextureMips(const Batch& batch, size_t paramOffset);
    bool do_resetStages(const Batch& batch, size_t paramOffset);
    bool do_startNamedCall(const Batch& batch, size_t paramOffset);
    bool do_stopNamedCall(const Batch& batch, size_t paramOffset);
    bool do_glColor4f(const Batch& batch, size_t paramOffset);
    bool do_buildPipelineAhead(const Batch& batch, size_t paramOffset);
    // THE ONE BUILDER OF A PIPELINE KEY (entry 57): a draw's and a build-ahead ask's. strideOf(channel) answers a
    // vertex buffer's stride (a draw: the buffer set on that channel; a build-ahead: the command's own list); it is
    // asked only for the channels the format feeds. The target's formats are _output's, read by targetFormats()
    // before this is called. Defined in VKBackendDraw.cpp, where both callers are.
    template <typename StrideOf>
    PipelineKey keyFor(const Pipeline* pipeline, uint32_t stateId, uint64_t programSerial, const Stream::Format* format,
                       Primitive primitive, StrideOf&& strideOf);

    // One draw, whole: the images it reads made readable, the target begun, the pipeline for this combination bound,
    // the camera written, descriptor sets and vertex buffers bound, and the draw issued.
    struct DrawCall {
        Primitive primitive { TRIANGLES };
        bool indexed { false };
        uint32_t count { 0 };
        uint32_t first { 0 };
        uint32_t instances { 1 };
        // drawIndexedInstances: where this draw's own list of per-instance draw call infos starts in the batch's
        // inline lists (Batch::_instanceDrawCallInfos), an entry an instance
        bool ownList { false };
        uint32_t listStart { 0 };
    };
    bool issueDraw(const Batch& batch, const DrawCall& draw);
    bool bindDescriptorSets(const ProgramLayout& layout);
    void beginBatch(const Batch& batch);
    void resetState();

    // memory for what changes every frame, written front to back and begun again at each frame
    static const VkDeviceSize NO_OFFSET = ~(VkDeviceSize)0;
    VkDeviceSize scratchWrite(const void* data, VkDeviceSize size, VkDeviceSize alignment);
    // one-texel stand-ins for what a binding names but nothing feeds, by the shape the shader reads
    VkImageView standInView(const TextureBinding& binding, bool zeros = false);
    VkSampler samplerFor(const Sampler::Desc& desc, bool forceComparison);

    // Drawing to the current framebuffer begins when the first clear or draw needs it, so a clear that comes first
    // becomes the target's load operation instead of a second pass over it.
    struct Clear {
        uint32_t masks { 0 };
        VkClearColorValue colour {};
        float depth { 0.0f };
        uint32_t stencil { 0 };
    };
    bool beginRendering(const Clear& clear);
    // one layer's first contents: a pass of its own over the layer's whole extent, clear on load of every aspect
    // (zeros; depth 0, stencil 0), nothing drawn. The image must be in its attachment layout and no pass open.
    void clearWholeLayer(VKTexture& target, uint32_t layer);
    // the unwritten ones of a target's first 'count' layers each get clearWholeLayer (outside any pass: an open one
    // is ended); true when all 'count' are written after it
    // 'named': the texture the image is of, for the pass split's line (may be null)
    bool clearUnwrittenLayers(VKTexture& target, uint32_t count, const Texture* named);
    // which shadow atlas a framebuffer is: its name is read once for a framebuffer object and the answer kept HERE, by
    // the object (KeptByObject, VKWritten.h); nothing is put on the framebuffer's backend place
    ShadowAtlas atlasOf(const FramebufferPointer& framebuffer);
    static const size_t MAX_FRAMEBUFFER_NOTES = 512;
    KeptByObject<Framebuffer, ShadowAtlas> _atlasNotes { MAX_FRAMEBUFFER_NOTES };
    // One line for each of the first PASS_SPLIT_LINES passes ended and begun again so a texture could be read
    // (passesRestartedForTextures counts them all): the texture, the target being drawn to, the program, the wall
    // clock. Called where the split is made, before the pass is ended.
    void sayPassSplit(const Texture* texture, const VKTexture& image, const char* why);
    static const uint32_t PASS_SPLIT_LINES = 8;
    SaidAtMost _passSplitsSaid;
    // the 'not done' warnings of do_blit: the first BLIT_REFUSAL_LINES in the process are said, every one is counted
    // (blitsRefused): a world that asks for a refused blit every frame cannot fill the log (security, 11-22)
    static const uint32_t BLIT_REFUSAL_LINES = 8;
    SaidAtMost _blitRefusalsSaid;
    void endRendering();
    // The ONE reading of the current target's picture formats (its colours, how many, its depth, its samples), kept
    // in _output while formatsKnown. A draw's pipeline key and beginRendering both take them from here and from
    // nowhere else. False = no target to draw to (none, the window's own images, or an attachment of the wrong kind).
    bool targetFormats();

    const vkutil::Context* _context { nullptr };
    bool _logTargets { false };
    uint32_t _shadersMade { 0 };
    uint32_t _shadersFailed { 0 };
    VkCommandBuffer _commands { VK_NULL_HANDLE };
    struct Output {
        FramebufferPointer framebuffer;
        bool rendering { false };
        VkExtent2D extent { 0, 0 };
        // written ONLY by targetFormats(); good while formatsKnown, which goes false wherever the target changes or
        // its drawing ends (do_setFramebuffer, endRendering, resetState, a frame's begin)
        bool formatsKnown { false };
        VkFormat colours[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
        uint32_t colourCount { 0 };
        VkFormat depth { VK_FORMAT_UNDEFINED };
        VkSampleCountFlagBits samples { VK_SAMPLE_COUNT_1_BIT };
        uint32_t starts { 0 };
        uint32_t startsCleared { 0 };
    } _output;
    struct TransformState {
        Vec4i viewport { 0, 0, 1, 1 };
        bool viewportDirty { true };
        Transform view;
        bool viewIsCamera { false };
        Mat4 projection;
        Vec2 jitter { 0.0f, 0.0f };
        bool invalid { true };          // the camera block must be written again before the next draw
        TransformCamera camera;
        VkDeviceSize cameraOffset { NO_OFFSET };
    } _transform;
    static const uint32_t MAX_CHANNELS = 16;
    struct InputState {
        Stream::FormatPointer format;
        struct Channel {
            BufferPointer buffer;
            uint32_t offset { 0 };
            uint32_t stride { 0 };
        } channels[MAX_CHANNELS];
        BufferPointer indexBuffer;
        uint32_t indexOffset { 0 };
        Type indexType { UINT32 };
        // the colour for a draw whose format has none: white at each format command, then what the batch sets
        Vec4 colour { 1.0f };
        VkDeviceSize defaultsOffset { NO_OFFSET };  // where this frame's constants for unfed inputs are
    } _input;
    // The constants block written last in this frame, and the colour in it (the block's only varying content). A draw
    // whose colour equals it reads that block again instead of writing its own (every format command drops the
    // offset, so a run of N items of one colour would write N blocks of 512 bytes). Kept apart from _input, which
    // the stages' resets clear; forgotten at each frame's start, when the frame's memory is used again.
    struct DefaultsWritten {
        Vec4 colour { 1.0f };
        VkDeviceSize offset { NO_OFFSET };
    } _defaultsWritten;
    static const uint32_t MAX_UNIFORM_SLOTS = 32;
    struct UniformState {
        struct Slot {
            BufferPointer buffer;
            uint32_t offset { 0 };
            uint32_t size { 0 };
        } entries[MAX_UNIFORM_SLOTS];
    } _uniform;
    static const uint32_t MAX_TEXTURE_SLOTS = 32;
    static const uint32_t MAX_RESOURCE_BUFFERS = 2;
    struct ResourceState {
        TexturePointer textures[MAX_TEXTURE_SLOTS];
        BufferPointer buffers[MAX_RESOURCE_BUFFERS];
    } _resource;
    // what the batch being rendered put in this frame's memory
    struct BatchState {
        VkBufferView objects { VK_NULL_HANDLE };
        VkDeviceSize objectsOffset { NO_OFFSET };   // the same table for a shader that reads it as a storage buffer
        VkDeviceSize objectsBytes { 0 };
        VkDeviceSize drawCallInfos { NO_OFFSET };
        std::map<std::string, VkDeviceSize> namedDrawCallInfos;
        VkDeviceSize instanceDrawCallInfos { NO_OFFSET };   // the inline instance lists (drawIndexedInstances)
        int currentDraw { -1 };
    } _batch;
    // the descriptor sets bound last, kept while nothing they name has changed
    struct SetState {
        uint64_t layoutSerial { 0 };   // ProgramLayout::serial of the layout they are bound to (never its address)
        // set 0 uniform buffers, set 1 textures and texture buffers, set 2 storage buffers (the 4.5 dialect's object
        // transforms and resource buffers; a program of the 4.1 dialect has none and its set 2 is never made)
        VkDescriptorSet sets[3] { VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE };
        bool dirty[3] { true, true, true };
    } _sets;
    std::unordered_map<std::string, VkDescriptorSet> _setCache;   // this frame's sets by what they name
    // keepSetsLevel() 1: sets by what they name, kept from frame to frame in a pool of their own; views of the object
    // table in the per-frame memory by where they are (the same place every frame while the frame is the same). All of
    // them are dropped at a frame's begin when a device object died, the pool ran out, or there are too many.
    static const uint32_t SET_POOL_SETS = 16384;
    std::unordered_map<std::string, VkDescriptorSet> _keptSets;
    // keepSetsLevel() 2: the same sets by a hash of what they name; the words hashed are kept and compared on a find, so
    // two contents with one hash are never taken for each other (the later one takes the entry: counted)
    struct KeptSet {
        std::vector<uint64_t> words;
        VkDescriptorSet set { VK_NULL_HANDLE };
    };
    std::unordered_map<uint64_t, KeptSet> _keptSetsByHash;
    uint32_t _keptKeyClashes { 0 };
    std::map<std::pair<VkDeviceSize, VkDeviceSize>, VkBufferView> _keptViews;
    VkDescriptorPool _keptPool { VK_NULL_HANDLE };
    bool _keptDropWanted { false };
    uint64_t _keptDeathsSeen { 0 };
    uint32_t _keptDrops { 0 };
    void dropKeptSets();
    VkRect2D _scissorSet { { 0, 0 }, { 0, 0 } };
    vkutil::Buffer _scratch;
    VkDeviceSize _scratchUsed { 0 };
    std::vector<VkBufferView> _frameViews;   // views into this frame's memory, given back when the next frame begins
    VkDescriptorPool _descriptorPool { VK_NULL_HANDLE };
    vkutil::Buffer _zeros;
    vkutil::Buffer _zeroSource;   // the first-contents zero source (VKWritten.h): a copy's source only, never written after its fill
    VkBufferView _zerosView { VK_NULL_HANDLE };
    struct StandIn {
        VkImage image { VK_NULL_HANDLE };
        VmaAllocation allocation { VK_NULL_HANDLE };
        VkImageView view { VK_NULL_HANDLE };
    };
    std::map<uint32_t, StandIn> _standIns;
    std::map<std::array<uint32_t, 10>, VkSampler> _samplers;
    DrawStats _drawStats;
    std::map<std::string, TexturePointer> _seenTargets;
    std::string _logDrawsTo;
    std::set<const Texture*> _noImageSeen;
    std::vector<std::string> _noImageNames;
    std::unique_ptr<VKPipelineCache> _pipelines;
    uint32_t _drawsPrepared { 0 };
    uint32_t _drawsNotPrepared { 0 };
    // Never expected (every log reads 0): draws left out because their pipeline key's target formats were not the
    // begun target's, one line for each program (by its number, not its address; 64 at most for the process);
    // targets not begun because an attachment was not what was read (8 lines at most for the process)
    std::set<uint64_t> _keyFormatsDiffered;
    uint32_t _keyFormatsDifferedDraws { 0 };
    uint32_t _targetsNotBegun { 0 };
    // build-ahead asks left without an ask of the cache: no pipeline or program, no framebuffer or the window's own,
    // or the target's formats could not be read
    uint32_t _buildAheadNotAsked { 0 };
    FirstContents _firstContents;
    struct PipelineState {
        PipelinePointer pipeline;
        // the content number of the pipeline's state and its program's number (VKPipelineCache::stateNumber,
        // programNumber), taken where the pipeline is set; a draw copies them into its key. 0 = not known: no draw
        // goes out. stateStamp: the state's change stamp the content number was taken at (do_setPipeline compares).
        uint32_t stateId { 0 };
        Stamp stateStamp { 0 };
        uint64_t programSerial { 0 };
        // the program takes no vertex input (VKPipelineCache::programTakesNoVertexInput), taken with the two
        // numbers where another pipeline is set: a draw then keys without the format last set (keyFormatFor)
        bool noVertexInput { false };
        VkPipeline bound { VK_NULL_HANDLE };
        Vec4i scissor { 0, 0, 1, 1 };
        bool scissorEnable { false };   // from the pipeline's state, when pipelines exist
    } _pipeline;

    Coverage _coverage;
    std::string _refusal;

    struct StageClock;
    bool _stageClocksOn { false };
    StageTimes _stageTimes;
    StageClock* _stageOpen { nullptr };
    // THE LAST DATA MEMBER, on purpose (performance, 2026-11-30): this header's inline getters are compiled into
    // the display path's files, so every member above keeps the offset it had before read-backs existed and those
    // files' object code is the same. A later member goes after this one for the same reason.
    ReadBackCounts _readBacks;
};

} }
