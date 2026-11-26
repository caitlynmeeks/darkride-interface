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

#include <gpu/BuildAhead.h>
#include <gpu/Framebuffer.h>
#include <gpu/Pipeline.h>
#include <gpu/State.h>
#include <gpu/Stream.h>
#include <vk/Context.h>

#include "VKShader.h"

#include <algorithm>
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

// ---- A render state's CONTENT, as words and as a number ----
// Every value of a gpu::State::Data, each in a 32-bit word of its own at a fixed place: the ONE list of the fields a
// state's content is. Two states have the same content exactly when their words are equal, and the words' order is
// the order the table of contents is kept in. Field by field, never the record's raw bytes (it has padding). The two
// floats (depth bias, its slope scale) go in BY THEIR BIT PATTERN: a NaN is equal to itself, the order is a strict
// one whatever the values, and -0.0 and 0.0 are two contents (harmless: at worst one pipeline more). The three flags
// make() does not read (scissor, multisample, antialiased line) are in too: at worst a few more pipelines than needed,
// never a wrong one.
struct StateWords {
    static const uint32_t COUNT = 37;
    uint32_t words[COUNT] {};
    bool operator<(const StateWords& other) const {
        return std::lexicographical_compare(words, words + COUNT, other.words, other.words + COUNT);
    }
    bool operator==(const StateWords& other) const { return std::equal(words, words + COUNT, other.words); }
};
StateWords stateWords(const State::Data& values);

// A table of distinct state contents and their numbers (1, 2, ...). A content's number is its PLACE in the table,
// never a hash: two different contents cannot get one number, so there is no collision case. A number is never reused
// and never given to two contents. BOUNDED: a content met when the table is full gets NO number (0); a key with 0 is
// not known and its draws are left out and counted, never drawn with another state's pipeline. The table keeps a COPY
// of each content's values, by number: a pipeline is made from that copy, never from a live gpu::State (which may be
// changed in place, on any thread, after its number was taken). Any thread (one mutex; asked once for each
// gpu::Pipeline object and once more for each change of its state, and once for each pipeline made: never at a draw
// that finds its pipeline). A class, so the unit rows fill one of their own; the process uses ONE
// (VKPipelineCache::stateNumber), with the ceiling MAX_STATE_CONTENTS.
class StateContentTable {
public:
    explicit StateContentTable(uint32_t ceiling) : _ceiling(ceiling) {}
    // the content's number, given now when the content is new; 0 when the table is full
    uint32_t numberOf(const State::Data& values);
    // the kept copy of the values with this number; false for 0 and for a number never given (`values` is not written)
    bool valuesOf(uint32_t number, State::Data& values) const;
    uint32_t known() const;
private:
    const uint32_t _ceiling;
    mutable std::mutex _mutex;
    std::map<StateWords, uint32_t> _numbers;
    std::vector<State::Data> _values;   // by number - 1
};

// The table of vertex-format CONTENTS and their numbers (1, 2, ...), as StateContentTable is for states: a number is
// a content's place, never reused and never given to two contents (kept pipelines are keyed by it). A content is a
// format's words (VKPipelineCache::walkFormat). BOUNDED TWICE (security's S5, 11-26): at most `ceiling` contents, and
// of those at most `fromMeshesCeiling` FIRST MET in a format built from a mesh's attribute list
// (Stream::Format::Origin::MeshAttributes: every mesh a script makes or changes). Past either, or for a content of
// more than `wordsCeiling` words, a NEW content gets no number (0), and the answer says why. A content already in the
// table is found whichever origin asks: the origin is NOT part of the content. So the formats the engine's code
// writes and every model file's (at most 192 layouts, model-baker MeshVertexLayout.h) always find room: scripts
// never hold more than `fromMeshesCeiling` places. Nothing is ever taken out. Any thread (one mutex; asked once for
// each new or changed format, never at a draw that finds its number). A class, so the unit rows fill one of their
// own; the process uses ONE, with the ceilings MAX_FORMAT_CONTENTS and MAX_FORMAT_CONTENTS_FROM_MESHES.
class FormatContentTable {
public:
    enum class Answer { Numbered, Found, Full, FromMeshesFull, TooLong };
    FormatContentTable(uint32_t ceiling, uint32_t fromMeshesCeiling, uint32_t wordsCeiling)
        : _ceiling(ceiling), _fromMeshesCeiling(fromMeshesCeiling), _wordsCeiling(wordsCeiling) {}
    // the content's number: found, or given now when there is room for it; 0 with the reason otherwise
    uint32_t numberOf(const uint64_t* words, uint32_t count, Stream::Format::Origin origin, Answer& answer);
    uint32_t known() const;              // contents numbered
    uint32_t knownFromMeshes() const;    // of them, first met in a format built from a mesh's attribute list
private:
    const uint32_t _ceiling;
    const uint32_t _fromMeshesCeiling;
    const uint32_t _wordsCeiling;
    mutable std::mutex _mutex;
    std::map<std::string, uint32_t> _numbers;
    uint32_t _fromMeshes { 0 };
};

// Everything a Vulkan pipeline is fixed for. The cache's tables are keyed on what a pipeline IS, never on which
// gpu object asked nor on where an object is (a dead object's address can be the next one's, and a pipeline found
// for it would fetch vertices at another format's offsets or draw with another program's modules):
//   programSerial   the number of the Pipeline's program (VKPipelineCache::programNumber): given once on first sight,
//                   kept in an object the program owns, so it dies with the program and is never given again.
//                   COMPARED. It is also what the program's layout is found by. 0 = not known.
//   stateId         the render state's CONTENT as a number of the process's table (VKPipelineCache::stateNumber):
//                   two gpu::Pipeline objects with equal state values share it, whichever plumber or view made them.
//                   COMPARED. 0 = not known (no state, or the table's ceiling).
//   formatId        the vertex format's CONTENT (every attribute's slot, channel, element, offset and frequency), as
//                   a number from VKPipelineCache::formatContentId; two formats with the same content share it,
//                   0 = no format.
// No draw goes out for a key with a number that is not known. So several gpu::Pipeline objects of one program with
// equal state values (the main view's, a mirror's, a shadow pass's) find ONE kept pipeline, and a kept pipeline
// lives as long as its PROGRAM does (sweepDead), not as long as one of those objects.
// `pipeline` and `format` are the draw's own live objects, for make() to read while that draw is being prepared: of
// the Pipeline only its program (fixed when the Pipeline is made: gpu/Pipeline.h has no setter), NEVER its state
// (make() reads the table's copy by stateId). They are NOT compared, and a key kept in a table is never read
// through them.
// THE RULE behind VKPipelineCache::programTakesNoVertexInput, by itself (unit rows): true only when the COMPILED
// vertex module reads no input location a format could feed (its SPIR-V, readInputKinds) AND the build's reflection
// of that shader, the one the pipeline's vertex layout is made from, lists none. Both come from the shader's
// compile; neither is a name, a flag or anything a shader's author states. No module (null) = false.
// THE DRAW CALL INFO IS NOT A FORMAT'S INPUT: the input at Stream::DRAW_CALL_INFO is fed from the backend's own
// per-instance buffer whatever format is set (make() never asks the format for it), so it counts on neither side:
// a full-screen pass that reads only it (tone mapping's) is keyed without the format a draw before it left set,
// like the sky. `reflectedFormatInputs` = the reflection's inputs that are not at that location (formatFedInputs).
bool takesNoVertexInput(const std::array<NumberKind, MAX_INPUT_LOCATIONS>* moduleInputs, size_t reflectedFormatInputs);
// Whether a reflected vertex input at this location is one a format could feed: every location but the draw call
// info's (a location outside the table counts: it keeps the format in the key).
inline bool formatFedInput(int32_t location) {
    return location != (int32_t)Stream::DRAW_CALL_INFO;
}
// The format a key is made with: none for a program that takes no vertex input, else the one given (a draw: the
// format last set; a build-ahead ask: the command's).
inline const Stream::Format* keyFormatFor(bool noVertexInput, const Stream::Format* format) {
    return noVertexInput ? nullptr : format;
}

struct PipelineKey {
    const Pipeline* pipeline { nullptr };
    const Stream::Format* format { nullptr };
    uint64_t programSerial { 0 };
    uint32_t stateId { 0 };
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

// A table of kept pipelines loses every entry whose key carries a DEAD PROGRAM's number: one walk of the table,
// whatever number of deaths (a world left at once). `sortedDead` is sorted; `retire` is called once with each entry's
// value, before the entry is erased. The number of entries taken out. A template so the walk has unit rows on a table
// of plain values (tests/gpu-vk); the cache's sweepDead is its one caller in the backend.
template <typename Table, typename Retire>
size_t takeDeadPrograms(Table& table, const std::vector<uint64_t>& sortedDead, Retire&& retire) {
    size_t taken = 0;
    for (auto entry = table.begin(); entry != table.end();) {
        if (std::binary_search(sortedDead.begin(), sortedDead.end(), entry->first.programSerial)) {
            retire(entry->second);
            entry = table.erase(entry);
            ++taken;
        } else {
            ++entry;
        }
    }
    return taken;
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
    // A PROGRAM's number died with its object. Any thread: it only writes the number down for every living cache;
    // the cache's own entries for it (its kept pipelines, then its layout) go at the next frame's start (sweepDead),
    // on the drawing thread. A dead gpu::Pipeline writes nothing anywhere: no table is keyed by a Pipeline.
    static void programDied(uint64_t programSerial);
    // how many programs' ends have come through programDied in this process (one atomic add at a program's end).
    // The unit rows read it: a gpu::Pipeline's end does not raise it, a program's end raises it by one.
    static uint64_t programDeaths();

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
    // The same find-or-make for a BUILD-AHEAD ask (entry 57; the backend's do_buildPipelineAhead): the key is the
    // one a draw of that combination builds (VKBackend::keyFor), so a later draw finds what this made. A pipeline
    // made here is counted apart ('built ahead') and never as 'made after loading'. The caller keeps neither
    // pointer: it asks and returns. A key with a number of 0 is refused here, counted, with no line.
    // `result` says what happened, for the build-ahead list's answer (gpu/BuildAhead.h): found kept (no budget is
    // asked for that), built now, refused (a key not known, no layout, a failed or refused make: kept as failed
    // where a draw's would be, never tried again), or HELD: the key is not kept and the list's budget for this
    // frame is spent, so nothing was made. The budget is asked only here, where a pipeline would really be built,
    // and only when the process has a list (it has one whenever a drain job can record the command).
    Drawn forBuildAhead(const PipelineKey& key, buildahead::Result& result);

    // Drawing thread, once at each NEW frame's start, before the backend resets its per-frame state: the two checks
    // that run once a start, then the entries of gpu objects that died are taken out (sweepDead) and retired
    // pipelines and layouts whose time has come are destroyed (destroyRetired), in that order.
    void frameStart();

    // A program's own number, for PipelineKey::programSerial. Asked where a pipeline is SET (do_setPipeline), never
    // at a draw, and with a CHECKED cast: 0 when the shader's gpuObject place holds something that is not a number
    // of ours, and when the shader is not a program; no draw goes out for a key with a 0.
    static uint64_t programNumber(const Shader& program);
    // Does this program's vertex stage take NO vertex input? Then its key carries no format and no strides
    // (keyFormatFor): the format a draw before it left set says nothing about it, and one pipeline serves it under
    // every leftover layout (the sky: a strip from gl_VertexID). Asked where a pipeline is SET and where a
    // build-ahead command runs, never at a draw; the answer is kept with the program's number (one atomic read
    // after the first ask). `vertexModule` is the program's compiled vertex module as VKShader::sync gave it; null
    // (not compiled) answers false and nothing is kept: such a program is keyed with the format, as before.
    // DRAWING THREAD ONLY, as programNumber.
    static bool programTakesNoVertexInput(const Shader& program, const VKShader* vertexModule);
    // The content number of a gpu::Pipeline's render state, for PipelineKey::stateId. THE PIPELINE OBJECT KEEPS IT
    // (in an object it owns, in its gpuObject place: a checked cast), with the state's change stamp (gpu::State's
    // setters bump it) the number was found at. An ask of a Pipeline whose state has not changed since is the cast,
    // two loads and a compare: NO table lookup. The process's table (StateContentTable, one mutex, a map find) is
    // asked only on the FIRST ask of a Pipeline object, and again after its state was changed in place (counted:
    // never expected). Asked where a pipeline is SET (do_setPipeline: when another object is set, or when the set
    // one's state stamp is not the one kept beside the backend's copy of the number: one integer compare a set),
    // never at a draw. `stampSeen` gets the stamp read BEFORE the values (a change during the ask makes the next set
    // ask again). 0 = no state, a gpuObject place that holds something else, or the table's ceiling.
    // The stamp is 32 bits: a wrong match would need a multiple of 2^32 setter calls on ONE state between two sets
    // of one Pipeline object; and even then the pipeline drawn with is the one of the key's number, made from the
    // table's copy: an older content of that same state, never another program's and never memory misread.
    static uint32_t stateNumber(const Pipeline& pipeline, Stamp& stampSeen);
    // The process's table has a ceiling. The engine's own code gives some tens of contents; no script, world or
    // builder value reaches a render state today (a path that could is a security review item before it lands).
    static const uint32_t MAX_STATE_CONTENTS = 1024;
    // the copy of the values the process's table keeps under a number (what make() builds from); false: none
    static bool stateValues(uint32_t stateId, State::Data& values);
    // A format's content as a number: the same number for the same content, whichever object holds it. The format
    // keeps its own (Stream.h: a generation its setters bump, and the generation + number it was numbered at): an
    // ask of an unchanged format is two loads and a compare; a new or changed format is walked once and the
    // process's table asked once. Nothing is in the format's gpuObject place. Drawing thread.
    // 0 for a format the process's table gives no number (FormatContentTable: no room, scripts' layouts used up, or
    // too long): its draws are left out, counted. Such a format keeps its refusal (its numbered word holds the
    // generation with 0), so it is not walked or asked again until it changes: a refused format costs a draw no
    // more than a numbered one.
    uint32_t formatContentId(const Stream::Format& format);
    // The channels the format with this number feeds, as bits, for the key's stride loop (kept at the one walk)
    uint32_t formatChannels(uint32_t id, const Stream::Format& format);
    // The process's table of format contents has a ceiling: a number is never given twice and never reused, and a
    // content met after the table is full gets none (0). The engine's own meshes give some tens of contents; a
    // script reaches the table through the Graphics mesh calls (each new attribute layout is a new content).
    static const uint32_t MAX_FORMAT_CONTENTS = 4096;
    // Of those places, at most this many go to contents first met in a format built from a mesh's attribute list (a
    // script's meshes, and three of the engine's own): a world's script can use these up, never the rest
    // (security's S5, 11-26: once they are used, a later world's script mesh with a layout not seen before is not
    // drawn with Vulkan until the app restarts, said once in the log; everything else draws).
    static const uint32_t MAX_FORMAT_CONTENTS_FROM_MESHES = 1024;
    // A format's content as words, two an attribute (slot, channel, element and frequency in the first; the offset
    // in the second; each at a fixed width: Stream::Format::getKey is not used, its offset has no fixed width, so two
    // contents could in principle spell one key), and the channels its attributes use. The origin is not in it.
    // Past MAX_FORMAT_CONTENT_WORDS the words are only counted (the table then gives no number).
    static const uint32_t MAX_FORMAT_CONTENT_WORDS = 2 * 64;   // 64 attributes (the engine's formats have under 16)
    struct FormatContent {
        uint64_t words[MAX_FORMAT_CONTENT_WORDS];
        uint32_t count { 0 };
        uint32_t channels { 0 };   // bits 0-15
    };
    static void walkFormat(const Stream::Format& format, FormatContent& content);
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
        uint32_t formatsRefusedFromMeshes { 0 };  // asks answered 0: the meshes' share was used (a script's doing)
        uint32_t statesPastTable { 0 };       // state asks answered 0 at the states' ceiling (never expected)
        uint32_t statesFoundAgain { 0 };      // a Pipeline's state was changed in place since its number (never expected)
        uint32_t stateContentsKnown { 0 };    // distinct state contents in the process's table
        uint32_t stateTableAsks { 0 };        // asks that reached the table (first sight of a Pipeline object, or a change)
        uint32_t stateTableAsksMostAFrame { 0 };
        double makingMs { 0.0 };
        double slowestMs { 0.0 };
        uint32_t madeAfterLoading { 0 };      // made AT A DRAW after loading (a build-ahead make is not counted here)
        // build-ahead asks (entry 57): all of them; those that made a pipeline (the others found it kept, or were
        // refused); of the made, those after the loading screen had gone; asks refused for a key number of 0
        uint32_t buildAheadAsks { 0 }, builtAhead { 0 }, builtAheadAfterLoading { 0 }, buildAheadRefused { 0 };
        uint32_t buildAheadHeld { 0 };        // asks not built because the budget was spent (they wait and come again)
        uint32_t buildAheadFound { 0 };       // asks whose pipeline was kept already
        double slowestBuiltAheadMs { 0.0 };
        double builtAheadMs { 0.0 };
        double slowestAfterLoadingMs { 0.0 };
        // when the NEWEST of those was made (std::chrono::steady_clock, nanoseconds; 0: none yet). Written only
        // where such a pipeline is made. A ride's report reads "none since the measured lap began" from it.
        int64_t newestAfterLoadingNs { 0 };
        uint32_t formatWalks { 0 };
        uint32_t formatContentsKnown { 0 };
        uint32_t formatContentsFromMeshes { 0 };  // of them, first met in a format built from a mesh's attributes
        uint32_t formatLookupsLastFrame { 0 };
        uint32_t stateNumbersLastFrame { 0 };
        uint64_t deadProgramsSwept { 0 };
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
    // The kept pipelines. An entry lives as long as its PROGRAM does (sweepDead), and a program lives as long as any
    // gpu::Pipeline object naming it (the engine's program map holds programs weakly, gpu/Shader.cpp). WHAT A VISIT
    // LEAVES BEHIND (security's MUST 12; read at this commit): the kinds that make Pipeline objects of their own keep
    // them in statics for the process's life: lines (PolyLineEntityRenderer::_pipelines), a shape's mirror screen
    // (RenderableShapeEntityItem.cpp screenMirrorPipeline), text (Font::_pipelines), the pointer's parabola
    // (ParabolaPointer _parabolaPipelines), terrain (RenderableTerrainEntityItem.cpp _pipelines, _mapPipeline), cards
    // (ImpostorCard.cpp _pipelines) and the sky (Skybox.cpp _pipelines); so do the plumbers. Their programs never
    // end, so their kept pipelines stay after the world that first drew them: a few a kind, times the vertex layouts
    // and target formats met. Particles keep theirs through a weak pointer (RenderableParticleEffectEntityItem.cpp
    // _texturedPipeline): it ends with its last holder, and its pipelines go with its program. One Pipeline object
    // an ITEM exists only for a builder's shader material (Procedural.cpp; off on Vulkan today): its program is its
    // own and ends with the material. It is a cache, and its count is printed (sayKept, by the pair of names).
    std::map<PipelineKey, VKPipelineObject> _pipelines;
    // by the program's own number (programNumber)
    std::map<uint64_t, ProgramLayout> _layouts;
    bool buildLayout(const Shader& program, ProgramLayout& layout);
    Counts _counts;
    bool _formatRefusedNow { false };
    bool _afterLoading { false };
    bool _buildingAhead { false };   // true only inside forBuildAhead (the drawing thread): kept() counts by it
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
    // once, beside it: two Pipeline objects with equal state values get one number; a state changed in place gets
    // its new content's number at the next ask, and its old one when it is changed back; a NaN depth bias asked
    // twice gets one number; the table's copy of a number is the content it was given for; one line, PASS or FAIL
    void stateContentCheck();
    // Retired pipelines (their PROGRAM died): a frame being recorded or still on the GPU may name one, so it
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
    // The numbers of programs that died (programDied), under the caches' one mutex; the flag is what a frame reads.
    // sweepDead (a frame's start) retires every kept pipeline of a dead program and THEN moves that program's layout
    // to the retired layouts, in the one sweep (RetiredLayout's rule 3 orders their destroys).
    std::vector<uint64_t> _deadPrograms;
    std::atomic<bool> _deadWaiting { false };
    // the ceiling on numbers waiting in the list (8 bytes each; past it a death is only counted)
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
