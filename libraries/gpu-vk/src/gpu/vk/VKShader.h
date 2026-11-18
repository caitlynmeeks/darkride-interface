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
};
ShaderBindings readBindings(const std::vector<uint32_t>& words);

// the shader dialect whose SPIR-V the backend takes (see VKShader.cpp)
shader::Dialect dialectInUse();

class VKShader : public GPUObject {
public:
    // The shader's module, made on first ask. A shader that can't have one is remembered as failed (and logged) so
    // it is tried once; madeNow says this call did the try.
    static const VKShader* sync(const vkutil::Context& context, const Shader& shader, bool& madeNow);
    ~VKShader() override;
    // Programs are kept by the gpu library for the life of the process, longer than a device: before a device goes,
    // every module made on it is given back here (the shaders then count as failed, not as dangling).
    static void releaseAll();

    const vkutil::Context& context;
    VkShaderModule module { VK_NULL_HANDLE };
    std::array<NumberKind, MAX_INPUT_LOCATIONS> inputKinds {};
    ShaderBindings bindings;

private:
    explicit VKShader(const vkutil::Context& context) : context(context) {}
};

} }
