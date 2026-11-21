//
//  VKShader.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  One shader stage's module on the Vulkan device (LAB: team/rendering/VULKAN-BENCH-M1.md). The build already compiles
//  every shader to SPIR-V under Vulkan's rules; what OpenGL's numbering leaves to do is done here at load: uniform
//  buffers and textures are numbered separately there, so textures move to a descriptor set of their own.
//
#pragma once

#include <gpu/Shader.h>
#include <shaders/Shaders.h>
#include <vk/Context.h>

#include <array>
#include <vector>

namespace gpu { namespace vk {

// the descriptor sets the backend's shaders use
enum DescriptorSet : uint32_t {
    SET_UNIFORM_BUFFERS = 0,
    SET_TEXTURES = 1,
    SET_RESOURCE_BUFFERS = 2,
};

// Rewrites, in place, the descriptor set of every variable in a SPIR-V module by its storage class. Returns false
// when the words aren't a SPIR-V module.
bool assignDescriptorSets(std::vector<uint32_t>& words);

// what kind of number a shader input is: a vertex attribute's format must be of the same kind
enum class NumberKind : uint8_t { NONE, FLOAT, SIGNED, UNSIGNED };
static const uint32_t MAX_INPUT_LOCATIONS = 16;
// the kind of each input location a SPIR-V module reads (NONE where it reads none)
std::array<NumberKind, MAX_INPUT_LOCATIONS> readInputKinds(const std::vector<uint32_t>& words);

// a texture, shadow sampler or texture buffer a shader stage names (descriptor set 1)
struct TextureBinding {
    static const uint8_t DIM_1D = 0, DIM_2D = 1, DIM_3D = 2, DIM_CUBE = 3, DIM_BUFFER = 5;   // SPIR-V's numbers
    uint32_t binding { 0 };
    uint8_t dim { DIM_2D };
    bool arrayed { false };
    bool multisampled { false };
    bool depth { false };   // read with a comparison (a shadow sampler)
    NumberKind kind { NumberKind::FLOAT };
};
// what a SPIR-V module names in each descriptor set (after assignDescriptorSets)
struct ShaderBindings {
    std::vector<TextureBinding> textures;
    std::vector<uint32_t> uniformBuffers;
    std::vector<uint32_t> storageBuffers;
    std::vector<uint32_t> unsupported;   // bound variables of a kind the backend feeds nothing to (a storage image, a bare sampler)
    // (set, binding) pairs that two or more variables of the module name. One descriptor cannot feed two variables:
    // a pipeline from a module with any is never made (layoutCovers, VKPipeline.h)
    struct Shared { uint32_t set; uint32_t binding; };
    std::vector<Shared> shared;
};
ShaderBindings readBindings(const std::vector<uint32_t>& words);

// the shader dialect whose SPIR-V the backend takes (see VKShader.cpp)
shader::Dialect dialectInUse();

// A shader module on the device, counted. Its shader holds one count; a pipeline creation job that names the module
// holds another for as long as its create call may run (Vulkan: a module must outlive the call that names it, and may
// go right after). The module is destroyed when the last count goes. Counts are taken and dropped on the drawing
// thread only.
struct ModuleHold {
    ModuleHold(VkDevice device, VkShaderModule module) : device(device), module(module) {}
    ~ModuleHold() { destroyNow(); }
    ModuleHold(const ModuleHold&) = delete;
    ModuleHold& operator=(const ModuleHold&) = delete;
    // before the device goes (VKShader::releaseAll): the module is destroyed whoever still counts on it
    void destroyNow();
    const VkDevice device;
    VkShaderModule module;
};

// A shader made from text (its source carries replacements: a shader material's own code, a debug view's) is NOT
// compiled in the Vulkan view at this step: it gets the build's module of its template, so it draws as the template
// draws with nothing put in. What a source is, read from the source alone:
enum class TextShader : uint8_t {
    BUILD,          // no replacement, or only the engine's own version line (one of its four): the build's module IS its module
    BUILDER_TEXT,   // it carries a builder's code (the //PROCEDURAL_BLOCK key): drawn with the plain template
    OTHER_TEXT,     // any other replacement (a debug view's text, a version line that is not the engine's): the same
};
TextShader textShaderKind(const Shader::Source& source);
// shaders given a module so far that were drawn plain in place of their text, by kind (any thread may read)
struct TextShaderCounts { uint32_t builderText { 0 }; uint32_t otherText { 0 }; };
TextShaderCounts textShaderCounts();

class VKShader : public GPUObject {
public:
    // The shader's module, made on first ask. A shader that can't have one is remembered as failed (and logged) so
    // it is tried once; madeNow says this call did the try. A PROGRAM is refused (null): its gpuObject place holds the
    // program's number for the pipeline cache, never a VKShader; callers hand in a program's stage shaders.
    static const VKShader* sync(const vkutil::Context& context, const Shader& shader, bool& madeNow);
    ~VKShader() override;
    // Programs are kept by the gpu library for the life of the process, longer than a device: before a device goes,
    // every module made on it is given back here (the shaders then count as failed, not as dangling).
    static void releaseAll();

    const vkutil::Context& context;
    VkShaderModule module { VK_NULL_HANDLE };
    // the same module, counted: what a pipeline creation job takes a count on (null when there is no module)
    std::shared_ptr<ModuleHold> hold;
    std::array<NumberKind, MAX_INPUT_LOCATIONS> inputKinds {};
    ShaderBindings bindings;
    // never the same for two objects in a process (a new shader can sit at a dead one's address)
    const uint64_t serial;
    // the serial of the shader's object, 0 when it has none yet
    static uint64_t serialOf(const Shader& shader);

private:
    explicit VKShader(const vkutil::Context& context);
};

} }
