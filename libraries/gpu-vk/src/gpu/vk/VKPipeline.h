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
    VKPipelineObject() { memset(channelBinding, -1, sizeof(channelBinding)); }
};

// everything a Vulkan pipeline is fixed for
struct PipelineKey {
    const Pipeline* pipeline { nullptr };
    const Stream::Format* format { nullptr };
    Primitive primitive { TRIANGLES };
    VkFormat colours[Framebuffer::MAX_NUM_RENDER_BUFFERS] {};
    uint32_t colourCount { 0 };
    VkFormat depth { VK_FORMAT_UNDEFINED };
    VkSampleCountFlagBits samples { VK_SAMPLE_COUNT_1_BIT };
    // each vertex buffer's stride as the batch set it (zero for the channels the format doesn't use)
    uint16_t strides[16] {};

    bool operator<(const PipelineKey& other) const;
};

// a program's descriptor set layouts and pipeline layout (shared by every pipeline made from the program)
struct ProgramLayout {
    VkDescriptorSetLayout sets[3] { VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkPipelineLayout layout { VK_NULL_HANDLE };
    // what each set holds, from the shaders' SPIR-V (both stages together)
    std::vector<uint32_t> uniformBuffers;
    std::vector<TextureBinding> textures;
    std::vector<uint32_t> storageBuffers;
    std::vector<uint32_t> unsupported;   // bindings of a kind the backend feeds nothing to: no draw of this program goes out
    // with kept sets: the camera block (set 0) and the object transforms read as a storage buffer (set 2) take a
    // dynamic offset each at the bind, in that order
    bool cameraDynamic { false };
    bool objectsDynamic { false };
};

// LAB (11-16, the vertex-input check after the shader-build fix, master plan section 4): the optimizer now drops
// unused inputs from vertex shaders, so a mesh's format can carry attributes its program no longer declares. Counted
// once for each pipeline made, never per draw.
struct VertexInputCheck {
    uint32_t pipelines { 0 };            // pipelines whose vertex input was built
    uint32_t declared { 0 };             // inputs the programs declare (reflection), summed over those pipelines
    uint32_t fedByFormat { 0 };          // of them: read from the mesh's format
    uint32_t fedByConstants { 0 };       // of them: the format has none, so the constants (OpenGL's current values)
    uint32_t fedByDrawCallInfo { 0 };    // of them: the per-instance draw call info
    uint32_t noVulkanFormat { 0 };       // of the constants: the format HAS the attribute but in a layout Vulkan has no format for
    uint32_t formatUnused { 0 };         // format attributes no input of the program reads (left unbound)
    uint32_t pipelinesWithUnused { 0 };  // pipelines with at least one
    uint32_t unusedBySlot[VKPipelineObject::MAX_CHANNELS] {};
    uint32_t moduleOnly { 0 };           // inputs the SPIR-V module reads that the reflection lacks: NOT FED, an error
    uint32_t reflectionOnly { 0 };       // inputs in the reflection the module no longer reads: bound for nothing
    uint32_t duplicates { 0 };           // pipelines equal to an earlier one in everything Vulkan sees (the key told them apart)
    uint32_t duplicatesByUnused { 0 };   // of them: this pipeline's format carries unused attributes
};

class VKPipelineCache {
public:
    explicit VKPipelineCache(const vkutil::Context& context) : _context(context) {}
    ~VKPipelineCache();

    // the pipeline for a key, made on first ask; its pipeline is VK_NULL_HANDLE when it can't be made (logged)
    const VKPipelineObject& get(const PipelineKey& key);

    uint32_t made() const { return _made; }
    uint32_t failed() const { return _failed; }
    double makingMs() const { return _makingMs; }      // total time spent making pipelines
    double slowestMs() const { return _slowestMs; }    // the longest single one

    const VertexInputCheck& vertexInputCheck() const { return _inputCheck; }

    // a program's layout, made on first ask (its layout is VK_NULL_HANDLE when it can't be made)
    const ProgramLayout* layoutFor(const Shader& program);

private:
    VKPipelineObject make(const PipelineKey& key);

    const vkutil::Context& _context;
    std::map<PipelineKey, VKPipelineObject> _pipelines;
    std::map<const Shader*, ProgramLayout> _layouts;
    uint32_t _made { 0 };
    uint32_t _failed { 0 };
    double _makingMs { 0.0 };
    double _slowestMs { 0.0 };
    VertexInputCheck _inputCheck;
    std::map<std::string, uint32_t> _effective;   // what Vulkan sees of a pipeline -> how many were made of it
};

} }
