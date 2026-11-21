//
//  VKPipeline.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  Vulkan pipelines for the gpu library's (LAB: team/rendering/VULKAN-BENCH-M1.md). OpenGL sets program, state, vertex
//  layout and target one by one; Vulkan wants them together in one object, so a pipeline is made the first time a draw
//  meets a new combination and kept.
//
#pragma once

#include <gpu/Framebuffer.h>
#include <gpu/Pipeline.h>
#include <gpu/Stream.h>
#include <vk/Context.h>

#include "VKShader.h"

#include <atomic>
#include <memory>
#include <mutex>

#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace gpu { namespace vk {

// LAB (11-14, the first tuning step): keepSetsLevel() 1 keeps descriptor sets across frames (the camera block and the
// object transforms are then bound with dynamic offsets into the per-frame memory, so a set's contents no longer name
// where in that memory they are). Not set: sets are made again every frame, as before. Read once (VKBackendDraw.cpp).
bool keepSets();
// keepSetsLevel() 2: kept sets found by a binary key hashed where it stands (no text key built on the heap); 1: kept
// sets with the text key; 0: neither
int keepSetsLevel();
// a texture's or a buffer's device objects were destroyed: kept sets may name them, so they are all dropped when the
// next frame begins (coarse: one death drops every set; per-object retiring is for the client stage)
void noteDeviceObjectDied();
uint64_t deviceObjectDeaths();

// A made pipeline, and where its vertex buffers go. Binding numbers are handed out from 0 for each pipeline (a layer
// over Metal has few buffer slots a stage, shared with uniform buffers, and counts up to the highest number used):
// a format's channel, the constants for inputs the format doesn't feed (as OpenGL's current attribute values, in two
// kinds: floats and integers) and the per-instance draw call info each get the next free one, -1 when not used.
struct VKPipelineObject {
    static const uint32_t MAX_CHANNELS = 16;
    VkPipeline pipeline { VK_NULL_HANDLE };
    VkPipelineLayout layout { VK_NULL_HANDLE };
    int8_t channelBinding[MAX_CHANNELS];
    int8_t defaultsBinding { -1 };
    int8_t drawCallInfoBinding { -1 };
    // which pair of shader names it was made from, as a number of the cache's list (VKPipelineCache::namesNumber;
    // 0 = none), for the line of kept pipelines
    uint32_t namesNumber { 0 };
    VKPipelineObject() { memset(channelBinding, -1, sizeof(channelBinding)); }
};

// Everything a Vulkan pipeline is fixed for. The cache's tables are keyed on what the gpu objects ARE, never on where
// they are (a dead object's address can be the next one's, and a pipeline found for it would fetch vertices at
// another format's offsets or draw with another program's modules):
//   pipelineSerial  the gpu::Pipeline's own number (VKPipelineCache::pipelineNumber): given once on first sight, kept in an
//                   object the Pipeline owns, so it dies with the Pipeline and is never given again. 0 = not known:
//                   no draw goes out for such a key.
//   formatId        the vertex format's CONTENT (every attribute's slot, channel, element, offset and frequency), as
//                   a number from VKPipelineCache::formatContentId; two formats with the same content share it,
//                   0 = no format.
// `pipeline` and `format` are the draw's own live objects, for make() to read while that draw is being prepared.
// They are NOT compared, and a key kept in a table is never read through them. programSerial is the number of the
// Pipeline's program (VKPipelineCache::programNumber), taken with pipelineSerial where the pipeline is set: not
// compared either (a Pipeline's program is fixed), it is what the program's layout is found by; 0 = not known.
struct PipelineKey {
    const Pipeline* pipeline { nullptr };
    const Stream::Format* format { nullptr };
    uint64_t pipelineSerial { 0 };
    uint64_t programSerial { 0 };
    uint32_t formatId { 0 };
    Primitive primitive { TRIANGLES };
    VkFormat colours[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
    uint32_t colourCount { 0 };
    VkFormat depth { VK_FORMAT_UNDEFINED };
    VkSampleCountFlagBits samples { VK_SAMPLE_COUNT_1_BIT };
    // each vertex buffer's stride as the batch set it (zero for the channels the format doesn't use)
    uint16_t strides[16] {};

    bool operator<(const PipelineKey& other) const;
};

// What says a layout is still named by a pipeline's creation: the layout keeps one count, and every PipelineJob
// filled with the layout's handle keeps one more until the job is destroyed. Jobs are filled and destroyed on the
// drawing thread only (PipelineJob below), so the count is changed and read on that one thread. It owns nothing: the
// cache destroys the layout's device objects. With every job run in line a job is gone before make() returns, so
// "held by a job" is expected to read 0 in every log; the hold stays so the rules a retired layout is destroyed by
// are the reviewed ones, word for word, when pipelines are one day made off the drawing thread.
struct LayoutHold {};

// a program's descriptor set layouts and pipeline layout (shared by every pipeline made from the program)
struct ProgramLayout {
    VkDescriptorSetLayout sets[3] { VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkPipelineLayout layout { VK_NULL_HANDLE };
    // Which layout this is, for whoever keeps something made for it (the backend's bound and kept descriptor sets):
    // a number given once when the layout is built and never given again, copied with the layout. NOT the layout's
    // address: the cache's tables erase and insert entries, so an address can come back for another program's
    // layout. 0 = no layout was built (nothing is ever bound for it).
    uint64_t serial { 0 };
    // what each set holds, from the shaders' SPIR-V (both stages together)
    std::vector<uint32_t> uniformBuffers;
    std::vector<TextureBinding> textures;
    std::vector<uint32_t> storageBuffers;
    std::vector<uint32_t> unsupported;   // bindings of a kind the backend feeds nothing to: no draw of this program goes out
    // with kept sets: the camera block (set 0) and the object transforms read as a storage buffer (set 2) take a
    // dynamic offset each at the bind, in that order
    bool cameraDynamic { false };
    bool objectsDynamic { false };
    // made with the layout (buildLayout); copies of the layout share it, a job naming the layout holds one more
    std::shared_ptr<LayoutHold> hold;
};

// Whether a program's layout declares everything a shader module of it names (uniform buffers, textures of the same
// kind of descriptor and the same type: dimension, arrayed, multisampled, shadow; storage buffers), and the module
// names no (set, binding) twice. False with the missing bindings listed in `lacking` ("set 0 binding 15, ...").
// A pipeline whose modules name more than its layout declares is never made: a draw with it would read descriptors
// that were never bound.
bool layoutCovers(const ProgramLayout& layout, const ShaderBindings& module, std::string& lacking);

// ---- What feeds a vertex shader's input, and when a pipeline is refused for it ----
// The Vulkan formats the vertex tables can give (evalVertexFormat, VKPipeline.cpp), and which of them the device
// takes as a vertex buffer's format. Vulkan requires only some of them of a device (not the three-component 8- and
// 16-bit ones, not A2B10G10R10_SNORM); a pipeline naming one the device does not take is undefined behaviour.
// The bits are indexed by a format's place in LIST: an answer is found by looking the format up in LIST, never by
// using a format's number as an index.
struct VertexFormatsTaken {
    static const uint32_t COUNT = 51;
    static const VkFormat LIST[COUNT];
    uint64_t bits { 0 };
    bool takes(VkFormat format) const;
    // from the answers the context took at device creation (vkutil::Context::formatAnswers): no device query here
    static VertexFormatsTaken ofDevice(const vkutil::Context& context);
};
enum class VertexFeed : uint8_t {
    FORMAT,             // read from the mesh's buffer, as `format`
    CONSTANTS,          // the vertex format has no attribute at this input: the constants (OpenGL's current values)
    REFUSED_ELEMENT,    // fed with an element the tables have no Vulkan format for
    REFUSED_BY_DEVICE,  // fed with a format the device does not take for vertex input
    REFUSED_KIND,       // fed with data of another kind than the shader's input reads (float, signed, unsigned)
};
struct VertexFeedAnswer {
    VertexFeed feed { VertexFeed::CONSTANTS };
    VkFormat format { VK_FORMAT_UNDEFINED };
    bool refused() const { return feed != VertexFeed::FORMAT && feed != VertexFeed::CONSTANTS; }
};
// The decision for ONE input of a vertex shader, from plain values (no device, no cache: a test can call it with a
// table it built). `fed`: the draw's vertex format has an attribute at the input's location, whose element is
// `element`; `kind`: what the shader module reads there (NONE = the module does not read it: any data will do).
// Not fed = the constants, as OpenGL. Fed with something that cannot be named exactly = REFUSED: the pipeline is not
// made (never a conversion, never the constants in its place).
VertexFeedAnswer vertexFeedFor(bool fed, const Element& element, NumberKind kind, const VertexFormatsTaken& taken);

// May a pipeline or a layout retired in frame `frameThen` (frameNumber() at its retiring) be destroyed, when the
// newest frame KNOWN finished is `finishedFrame` (VKLive.h, lastFinishedFrame)? Only once that frame itself is
// finished: a frame up to the one it was retired in may name it, none after it can (it left every table at the
// retiring). A plain function so the rule has unit rows (tests/gpu-vk); the cache's destroyRetired is its one caller.
inline bool retiredReady(uint64_t frameThen, uint64_t finishedFrame) {
    return finishedFrame >= frameThen;
}

// One pipeline's creation: everything vkCreateGraphicsPipelines reads, in arrays and structures the job itself owns,
// plus a count on the two shader modules it names and on its layout. Filled on the drawing thread from the gpu
// library's objects; run() then touches nothing but this object and the device. It is run IN LINE, on the drawing
// thread (there is no worker pool). Never copied or moved: its structures point at its own members. Destroyed on the
// drawing thread only, and a pipeline it made that nobody took is destroyed with it.
struct PipelineJob {
    PipelineJob() = default;
    ~PipelineJob();
    PipelineJob(const PipelineJob&) = delete;
    PipelineJob& operator=(const PipelineJob&) = delete;

    VkPipelineShaderStageCreateInfo stages[2] {};
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkPipelineVertexInputStateCreateInfo vertexInput { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo assembly { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    VkPipelineViewportStateCreateInfo viewport { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    VkPipelineRasterizationStateCreateInfo raster { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    uint32_t sampleMask { 0xFFFFFFFF };
    VkPipelineMultisampleStateCreateInfo multisample { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    VkPipelineDepthStencilStateCreateInfo depthStencil { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    std::vector<VkPipelineColorBlendAttachmentState> blendAttachments;
    VkPipelineColorBlendStateCreateInfo colourBlend { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    VkDynamicState dynamics[3] { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS };
    VkPipelineDynamicStateCreateInfo dynamic { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    VkFormat colours[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
    VkPipelineRenderingCreateInfo rendering { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    VkGraphicsPipelineCreateInfo info { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };

    // the counts that keep the two modules alive over the call (vertex, fragment)
    std::shared_ptr<ModuleHold> modules[2];
    // the count that keeps info.layout from being destroyed while this job lives (LayoutHold)
    std::shared_ptr<LayoutHold> layoutHold;
    // for the lines: the shaders' names (copies)
    std::string vertexName, pixelName;
    std::string label;
    // nothing sets it while jobs run in line; run() still looks (one load), so a job let go later makes nothing
    std::atomic<bool> cancelled { false };

    // Points the structures at this object's own arrays and at each other. Called once, when every member is filled.
    void link();
    // The one device call. Reads only this object; writes the members below.
    void run();
    // the made pipeline, handed over once: after this the job destroys nothing
    VkPipeline take();
    VkDevice device { VK_NULL_HANDLE };
    VkResult result { VK_NOT_READY };
    VkPipeline pipeline { VK_NULL_HANDLE };
    double ms { 0.0 };
};

class VKPipelineCache {
public:
    explicit VKPipelineCache(const vkutil::Context& context);
    ~VKPipelineCache();
    // A gpu::Pipeline's or a program's number died with its object. Any thread: it only writes the number down for
    // every living cache; the cache's own entries for it go at the next frame's start (sweepDead), on the drawing
    // thread.
    static void objectDied(uint64_t serial, bool program);

    // The pipeline for a key, made on first ask; its pipeline is VK_NULL_HANDLE when it can't be made (said) or when
    // the key is not known (a number of 0: nothing is looked up, made or kept for it; counted).
    const VKPipelineObject& get(const PipelineKey& key);
    // A program's layout by the program's number (programNumber), made on first ask; its layout is VK_NULL_HANDLE
    // when it can't be made, and for number 0 (nothing looked up, made or kept).
    const ProgramLayout* layoutFor(const Shader& program, uint64_t programNumber);
    // What ONE draw is issued with: a layout and a pipeline that belong together (layoutFor, then get). A draw keeps
    // neither pointer past its own end.
    struct Drawn {
        const ProgramLayout* layout { nullptr };
        const VKPipelineObject* object { nullptr };
    };
    Drawn forDraw(const PipelineKey& key);

    // Drawing thread, once at each NEW frame's start, before the backend resets its per-frame state: the two checks
    // that run once a start, then the entries of gpu objects that died are taken out (sweepDead) and retired
    // pipelines and layouts whose time has come are destroyed (destroyRetired), in that order.
    void frameStart();

    // A gpu::Pipeline's own number, for PipelineKey::pipelineSerial, and its program's, for programSerial. Asked
    // where a pipeline is SET (do_setPipeline), never at a draw, and with a CHECKED cast: 0 when the object's
    // gpuObject place holds something that is not a number of ours (and, for programNumber, when the shader is not
    // a program); no draw goes out for a key with a 0.
    static uint64_t pipelineNumber(const Pipeline& pipeline);
    static uint64_t programNumber(const Shader& program);
    // A format's content as a number: the same number for the same content, whichever object holds it. The format
    // keeps its own (Stream.h: a generation its setters bump, and the generation + number it was numbered at): an
    // ask of an unchanged format is two loads and a compare; a new or changed format is walked once and the
    // process's table asked once. Nothing is in the format's gpuObject place. Drawing thread.
    // 0 for a format the process's table has no room for (MAX_FORMAT_CONTENTS): its draws are left out, counted.
    uint32_t formatContentId(const Stream::Format& format);
    // The channels the format with this number feeds, as bits, for the key's stride loop (kept at the one walk)
    uint32_t formatChannels(uint32_t id, const Stream::Format& format);
    // The process's table of format contents has a ceiling: a number is never given twice and never reused, and a
    // content met after the table is full gets none (0). The engine's own meshes give some tens of contents; a
    // script reaches the table through the Graphics mesh calls (each new attribute layout is a new content).
    static const uint32_t MAX_FORMAT_CONTENTS = 4096;
    // A key refused at make because its format's content is not the one the key names is NOT kept: its draw is left
    // out once, and the next draw's key names what the format holds now. True once after such a refusal.
    bool takeFormatRefusal() { const bool refused = _formatRefusedNow; _formatRefusedNow = false; return refused; }

    // The display path says when the loading screen has gone (and when it is back): pipelines made in a frame while
    // it is gone are counted with the longest one's time (a first-ever pipeline can hold a frame).
    void setAfterLoading(bool after) { _afterLoading = after; }

    // Every count the cache keeps, for the diagnostics line and the tests. Integers and two times; nothing here is
    // read by a script, QML or a Stats property. "Never expected" ones read 0 in every log: non-zero is a finding.
    struct Counts {
        uint32_t made { 0 };
        uint32_t failed { 0 };                // asked once each, kept as failed
        uint32_t refusedByLayout { 0 };       // of the failed: a module named a binding its layout lacks
        uint32_t refusedByVertexFormat { 0 }; // of the failed: a fed input with no exact, taken format (never expected)
        uint32_t refusedByModuleInput { 0 };  // of the failed: the module reads an input its reflection lacks (never expected)
        uint32_t refusedAtMake { 0 };         // not kept: the format's content was not the key's (never expected)
        uint32_t keysNotKnown { 0 };          // draws left out: a number of 0 in the key (never expected)
        uint32_t formatsPastTable { 0 };      // asks answered 0 at the table's ceiling (never expected)
        double makingMs { 0.0 };
        double slowestMs { 0.0 };
        uint32_t madeAfterLoading { 0 };
        double slowestAfterLoadingMs { 0.0 };
        // when the NEWEST of those was made (std::chrono::steady_clock, nanoseconds; 0: none yet). Written only
        // where such a pipeline is made. A ride's report reads "none since the measured lap began" from it.
        int64_t newestAfterLoadingNs { 0 };
        uint32_t formatWalks { 0 };
        uint32_t formatContentsKnown { 0 };
        uint32_t formatLookupsLastFrame { 0 };
        uint32_t pipelineNumbersLastFrame { 0 };
        uint64_t deadPipelinesSwept { 0 }, deadProgramsSwept { 0 };
        uint32_t deadEntriesRetired { 0 }, deadLayoutsRetired { 0 };
        uint64_t deadNotWritten { 0 };        // deaths past the lists' ceiling (never expected)
        uint64_t retiredEver { 0 }, retiredDestroyed { 0 }, layoutsDestroyed { 0 };
        size_t retiredWaiting { 0 }, retiredMostWaiting { 0 }, layoutsWaiting { 0 }, layoutsMostWaiting { 0 };
        double longestDestroyMs { 0.0 }, longestLayoutMs { 0.0 }, longestSweepMs { 0.0 };
        uint32_t mostDestroyedARun { 0 }, mostLayoutsARun { 0 };
        uint32_t destroyHeldFrames { 0 }, destroyStoppedByTime { 0 }, destroyStoppedByCount { 0 };
        uint32_t layoutFramesHeldByJob { 0 };        // never expected (jobs run in line)
        uint32_t layoutFramesHeldByUnwritten { 0 };
        size_t keptPipelines { 0 }, keptLayouts { 0 };
    };
    Counts counts() const;
    // The kept pipelines by the pair of shader names each was made from, a pair a line, then one line of totals:
    // through vkutil::logLine. For the diagnostics switch's quit line; nothing calls it otherwise.
    void sayKept() const;

private:
    VKPipelineObject make(const PipelineKey& key);
    bool keyKnown(const PipelineKey& key);
    const VKPipelineObject& kept(const PipelineKey& key);
    // the name line of a pipeline made after loading (performance's rule: each one named and ruled, or none)
    void sayLate(const PipelineKey& key, const VKPipelineObject& pipeline, double ms);
    static const uint32_t LATE_LINES = 32;
    uint32_t _lateLinesSaid { 0 };

    const vkutil::Context& _context;
    const VertexFormatsTaken _vertexFormats;
    std::map<PipelineKey, VKPipelineObject> _pipelines;
    // by the program's own number (programNumber)
    std::map<uint64_t, ProgramLayout> _layouts;
    bool buildLayout(const Shader& program, ProgramLayout& layout);
    Counts _counts;
    bool _formatRefusedNow { false };
    bool _afterLoading { false };
    bool _checkedOnce { false };
    // lines a world must not be able to fill a log with: each kind is said at most this many times in a process's
    // life (members of the one cache: nothing a world does starts a count again)
    static const uint32_t LINES_A_KIND = 8;
    // formatContentId's walk (a format never asked, or changed since): the attributes into words, the process's
    // table, the format's numbered word written
    uint32_t numberFormat(const Stream::Format& format, uint32_t generation);
    // by a content's number: the channels its attributes use (bits 0-15) with FORMAT_CHANNELS_HELD set once filled.
    // It grows with the process's distinct contents (at most MAX_FORMAT_CONTENTS), never with draws.
    static const uint32_t FORMAT_CHANNEL_BITS = 16;            // the backend's MAX_CHANNELS
    static const uint32_t FORMAT_CHANNELS_HELD = 0x80000000u;
    std::vector<uint32_t> _formatChannels;
    // once, at the first frame's start: formats of 16 and of 17 attributes, two that differ only in the last
    // attribute, a 16 that is a 17's start, an unchanged format asked again (not walked), and a format changed in
    // place and back; one line, PASS or FAIL
    void formatContentCheck();
    // Retired pipelines (their gpu::Pipeline died): a frame being recorded or still on the GPU may name one, so it
    // is not destroyed at once (deferred destruction). Live (VKLive.h), it is stamped with the number of the frame
    // it was retired in (frameNumber()) and destroyed at a later frame's start once that frame is KNOWN finished
    // (lastFinishedFrame() has reached the stamp: retiredReady): every frame that could name it has then run to
    // its end on the GPU. Not live (the tools), kept until the cache's end.
    struct Retired {
        VkPipeline pipeline { VK_NULL_HANDLE };
        uint64_t frameThen { 0 };
    };
    std::vector<Retired> _retiredPipelines;
    // a budget BY TIME at one frame's start (a world left at once retires many pipelines together): a run stops once
    // DESTROY_BUDGET_MS is spent, looked at after each destroy (so a run with one ready always destroys one), and at
    // MAX_DESTROYED_A_FRAME whatever the clock says; the rest wait for the next frame, counted by which of the two
    // stopped the run
    static constexpr uint32_t MAX_DESTROYED_A_FRAME = 8;
    static constexpr double DESTROY_BUDGET_MS = 0.2;
    void destroyRetired();
    // A DEAD PROGRAM's LAYOUT (its pipeline layout and three set layouts) is destroyed in destroyRetired too.
    // Only when ALL FIVE hold (the reasons are at destroyRetired):
    //   1. the frame it was retired in is known finished (retiredReady), and it was retired in an earlier frame;
    //   2. no PipelineJob holds it (LayoutHold: this entry's count is the only one);
    //   3. no retired pipeline waits: layouts go only in a run that left _retiredPipelines empty;
    //   4. no death went unwritten at the lists' ceiling (_deadNotWritten is 0);
    //   5. no descriptor set made for it is left: its retiring asked for the kept sets' drop (noteDeviceObjectDied),
    //      carried out later in that same frame's start, and the per-frame sets go at every frame's start.
    // They share the pipelines' run: the same clock, the same DESTROY_BUDGET_MS and MAX_DESTROYED_A_FRAME (a layout
    // counts as one). Not live (the tools): kept until the cache's end.
    struct RetiredLayout {
        ProgramLayout layout;
        uint64_t frameThen { 0 };
    };
    std::vector<RetiredLayout> _retiredLayouts;
    // every retirement goes through here
    void retire(const VKPipelineObject& object);
    // The numbers of gpu::Pipelines and programs that died (objectDied), under the caches' one mutex; the flag is
    // what a frame reads. sweepDead (a frame's start) retires the kept pipelines of a dead Pipeline and moves a dead
    // program's layout to the retired layouts.
    std::vector<uint64_t> _deadPipelines;
    std::vector<uint64_t> _deadPrograms;
    std::atomic<bool> _deadWaiting { false };
    // the ceiling on numbers waiting in either list (8 bytes each; past it a death is only counted)
    static constexpr size_t MAX_DEAD_WAITING = 65536;
    std::atomic<uint64_t> _deadNotWritten { 0 };
    void sweepDead();
    // the kept pipelines by the pair of shader names each was made from: a number for each pair (namesNumber, asked
    // at make), and how many kept pipelines carry it (sayKept)
    uint32_t namesNumber(const std::string& vertexName, const std::string& pixelName);
    void countKept(const VKPipelineObject& object, int by);
    std::map<std::string, uint32_t> _namesNumbers;
    std::vector<std::string> _names;              // by number - 1
    std::vector<uint32_t> _keptByNames;           // by number - 1: kept pipelines now
    std::vector<uint32_t> _madeByNames;           // by number - 1: made so far
};

} }
