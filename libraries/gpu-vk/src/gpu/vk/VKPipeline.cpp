//
//  VKPipeline.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKPipeline.h"

#include "VKShader.h"
#include "VKTexture.h"

#include <gpu/Shader.h>
#include <gpu/ShaderConstants.h>
#include <gpu/State.h>

#include <QtCore/QDebug>
#include <QtCore/QElapsedTimer>


#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace gpu;
using namespace gpu::vk;

bool PipelineKey::operator<(const PipelineKey& other) const {
    const auto mine = std::tie(pipeline, format, primitive, colourCount, depth, samples);
    const auto theirs = std::tie(other.pipeline, other.format, other.primitive, other.colourCount, other.depth, other.samples);
    if (mine != theirs) {
        return mine < theirs;
    }
    const int byColours = memcmp(colours, other.colours, sizeof(colours));
    if (byColours != 0) {
        return byColours < 0;
    }
    return memcmp(strides, other.strides, sizeof(strides)) < 0;
}

VKPipelineCache::~VKPipelineCache() {
    for (const auto& entry : _pipelines) {
        if (entry.second.pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(_context.device, entry.second.pipeline, nullptr);
        }
    }
    for (const auto& entry : _layouts) {
        if (entry.second.layout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(_context.device, entry.second.layout, nullptr);
        }
        for (VkDescriptorSetLayout set : entry.second.sets) {
            if (set != VK_NULL_HANDLE) {
                vkDestroyDescriptorSetLayout(_context.device, set, nullptr);
            }
        }
    }
}

const VKPipelineObject& VKPipelineCache::get(const PipelineKey& key) {
    const auto found = _pipelines.find(key);
    if (found != _pipelines.end()) {
        return found->second;
    }
    QElapsedTimer timer;
    timer.start();
    const VKPipelineObject pipeline = make(key);
    const double ms = timer.nsecsElapsed() / 1.0e6;
    _makingMs += ms;
    _slowestMs = std::max(_slowestMs, ms);
    ++(pipeline.pipeline != VK_NULL_HANDLE ? _made : _failed);
    return _pipelines[key] = pipeline;
}

// The descriptor sets a program's shaders name, read from their SPIR-V: uniform buffers in set 0, textures in set 1
// (a texture buffer among them is a buffer view: the Mac's shader dialect reads the object transforms and the resource
// buffers that way), storage buffers in set 2 (the other dialect's resource buffers).
const ProgramLayout* VKPipelineCache::layoutFor(const Shader& program) {
    const auto found = _layouts.find(&program);
    if (found != _layouts.end()) {
        return &found->second;
    }
    ProgramLayout layout;
    // each binding is named for the stages that really read it (a layer over Metal spends a buffer slot per stage)
    std::vector<VkDescriptorSetLayoutBinding> bindings[3];
    const auto add = [&](uint32_t set, uint32_t number, VkDescriptorType type, VkShaderStageFlags stage) {
        for (auto& binding : bindings[set]) {
            if (binding.binding == number) {
                binding.stageFlags |= stage;
                return false;
            }
        }
        VkDescriptorSetLayoutBinding binding {};
        binding.binding = number;
        binding.descriptorType = type;
        binding.descriptorCount = 1;
        binding.stageFlags = stage;
        bindings[set].push_back(binding);
        return true;
    };
    const VkShaderStageFlags stageOf[2] { VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT };
    for (uint32_t stage = 0; stage < 2 && stage < program.getShaders().size(); ++stage) {
        bool madeNow = false;
        const VKShader* module = program.getShaders()[stage] ? VKShader::sync(_context, *program.getShaders()[stage], madeNow) : nullptr;
        if (!module) {
            continue;
        }
        for (uint32_t number : module->bindings.uniformBuffers) {
            const bool dynamic = keepSets() && number == slot::buffer::CameraTransform;
            if (add(SET_UNIFORM_BUFFERS, number, dynamic ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                    stageOf[stage])) {
                layout.uniformBuffers.push_back(number);
                layout.cameraDynamic = layout.cameraDynamic || dynamic;
            }
        }
        for (const TextureBinding& texture : module->bindings.textures) {
            const VkDescriptorType type = texture.dim == TextureBinding::DIM_BUFFER ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER
                : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            if (add(SET_TEXTURES, texture.binding, type, stageOf[stage])) {
                layout.textures.push_back(texture);
            }
        }
        for (uint32_t number : module->bindings.storageBuffers) {
            const bool dynamic = keepSets() && number == slot::storage::ObjectTransforms;
            if (add(SET_RESOURCE_BUFFERS, number, dynamic ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                    stageOf[stage])) {
                layout.storageBuffers.push_back(number);
                layout.objectsDynamic = layout.objectsDynamic || dynamic;
            }
        }
        layout.unsupported.insert(layout.unsupported.end(), module->bindings.unsupported.begin(), module->bindings.unsupported.end());
    }
    vkutil::setValidationLabel("layout of program " + std::to_string(program.getID()));
    bool ok = true;
    for (uint32_t set = 0; set < 3; ++set) {
        VkDescriptorSetLayoutCreateInfo info { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        info.bindingCount = (uint32_t)bindings[set].size();
        info.pBindings = bindings[set].data();
        ok = ok && vkCreateDescriptorSetLayout(_context.device, &info, nullptr, &layout.sets[set]) == VK_SUCCESS;
    }
    VkPipelineLayoutCreateInfo info { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    info.setLayoutCount = 3;
    info.pSetLayouts = layout.sets;
    ok = ok && vkCreatePipelineLayout(_context.device, &info, nullptr, &layout.layout) == VK_SUCCESS;
    if (!ok) {
        qWarning() << "VK pipeline layout not made for program" << program.getID();
    }
    return &(_layouts[&program] = layout);
}

// a vertex attribute's format: its scalars as they lie in the buffer
static VkFormat evalVertexFormat(const Element& element) {
    const uint32_t count = element.getScalarCount();
    if (count < 1 || count > 4) {
        return VK_FORMAT_UNDEFINED;
    }
    const bool bgra = element.getSemantic() == BGRA || element.getSemantic() == SBGRA;
    static const VkFormat FLOATS[4] { VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT };
    static const VkFormat HALFS[4] { VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT };
    static const VkFormat INT32S[4] { VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT, VK_FORMAT_R32G32B32A32_SINT };
    static const VkFormat UINT32S[4] { VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT };
    static const VkFormat INT16S[4] { VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16_SINT, VK_FORMAT_R16G16B16A16_SINT };
    static const VkFormat UINT16S[4] { VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16_UINT, VK_FORMAT_R16G16B16A16_UINT };
    static const VkFormat NINT16S[4] { VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM, VK_FORMAT_R16G16B16A16_SNORM };
    static const VkFormat NUINT16S[4] { VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16_UNORM, VK_FORMAT_R16G16B16A16_UNORM };
    static const VkFormat INT8S[4] { VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8_SINT, VK_FORMAT_R8G8B8A8_SINT };
    static const VkFormat UINT8S[4] { VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8B8_UINT, VK_FORMAT_R8G8B8A8_UINT };
    static const VkFormat NINT8S[4] { VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8_SNORM, VK_FORMAT_R8G8B8_SNORM, VK_FORMAT_R8G8B8A8_SNORM };
    static const VkFormat NUINT8S[4] { VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
    switch (element.getType()) {
        case FLOAT: return FLOATS[count - 1];
        case HALF: return HALFS[count - 1];
        case INT32: return INT32S[count - 1];
        case UINT32: return UINT32S[count - 1];
        case INT16: return INT16S[count - 1];
        case UINT16: return UINT16S[count - 1];
        case NINT16: return NINT16S[count - 1];
        case NUINT16: return NUINT16S[count - 1];
        case INT8: return INT8S[count - 1];
        case UINT8: return UINT8S[count - 1];
        case NINT8: return NINT8S[count - 1];
        case NUINT8: return (bgra && count == 4) ? VK_FORMAT_B8G8R8A8_UNORM : NUINT8S[count - 1];
        case NINT2_10_10_10: return VK_FORMAT_A2B10G10R10_SNORM_PACK32;
        case NUINT2: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        default: return VK_FORMAT_UNDEFINED;
    }
}

static VkBlendFactor evalBlendFactor(State::BlendArg arg) {
    switch (arg) {
        case State::ZERO: return VK_BLEND_FACTOR_ZERO;
        case State::ONE: return VK_BLEND_FACTOR_ONE;
        case State::SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
        case State::INV_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case State::SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
        case State::INV_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case State::DEST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
        case State::INV_DEST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case State::DEST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
        case State::INV_DEST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case State::SRC_ALPHA_SAT: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case State::FACTOR_COLOR: return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case State::INV_FACTOR_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case State::FACTOR_ALPHA: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case State::INV_FACTOR_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: return VK_BLEND_FACTOR_ONE;
    }
}

static VkStencilOpState evalStencil(const State::StencilTest& test, uint8 writeMask) {
    VkStencilOpState state {};
    // the gpu library's stencil operations and comparison functions are in Vulkan's order
    state.failOp = (VkStencilOp)test.getFailOp();
    state.passOp = (VkStencilOp)test.getPassOp();
    state.depthFailOp = (VkStencilOp)test.getDepthFailOp();
    state.compareOp = (VkCompareOp)test.getFunction();
    state.compareMask = test.getReadMask();
    state.writeMask = writeMask;
    state.reference = (uint8_t)test.getReference();
    return state;
}

// the same bytes read as the kind of number the shader asks for (an integer input must get an integer format of its sign)
static VkFormat matchKind(VkFormat format, NumberKind kind) {
    if (kind == NumberKind::SIGNED) {
        switch (format) {
            case VK_FORMAT_R8_UINT: return VK_FORMAT_R8_SINT;
            case VK_FORMAT_R8G8_UINT: return VK_FORMAT_R8G8_SINT;
            case VK_FORMAT_R8G8B8_UINT: return VK_FORMAT_R8G8B8_SINT;
            case VK_FORMAT_R8G8B8A8_UINT: return VK_FORMAT_R8G8B8A8_SINT;
            case VK_FORMAT_R16_UINT: return VK_FORMAT_R16_SINT;
            case VK_FORMAT_R16G16_UINT: return VK_FORMAT_R16G16_SINT;
            case VK_FORMAT_R16G16B16_UINT: return VK_FORMAT_R16G16B16_SINT;
            case VK_FORMAT_R16G16B16A16_UINT: return VK_FORMAT_R16G16B16A16_SINT;
            case VK_FORMAT_R32_UINT: return VK_FORMAT_R32_SINT;
            case VK_FORMAT_R32G32_UINT: return VK_FORMAT_R32G32_SINT;
            case VK_FORMAT_R32G32B32_UINT: return VK_FORMAT_R32G32B32_SINT;
            case VK_FORMAT_R32G32B32A32_UINT: return VK_FORMAT_R32G32B32A32_SINT;
            default: break;
        }
    }
    return format;
}

VKPipelineObject VKPipelineCache::make(const PipelineKey& key) {
    VKPipelineObject object;
    const Pipeline& pipeline = *key.pipeline;
    const ShaderPointer& program = pipeline.getProgram();
    const StatePointer& state = pipeline.getState();
    if (!program || !state || program->getShaders().size() <= Shader::PIXEL) {
        return object;
    }
    const ShaderPointer& vertexShader = program->getShaders()[Shader::VERTEX];
    const ShaderPointer& pixelShader = program->getShaders()[Shader::PIXEL];
    bool madeNow = false;
    const VKShader* vertexModule = vertexShader ? VKShader::sync(_context, *vertexShader, madeNow) : nullptr;
    const VKShader* pixelModule = pixelShader ? VKShader::sync(_context, *pixelShader, madeNow) : nullptr;
    const ProgramLayout* layout = layoutFor(*program);
    if (!vertexModule || !pixelModule || layout->layout == VK_NULL_HANDLE) {
        return object;
    }
    object.layout = layout->layout;

    VkPipelineShaderStageCreateInfo stages[2] {};
    stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexModule->module;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = pixelModule->module;
    stages[0].pName = stages[1].pName = "main";

    // The vertex layout: each input the vertex shader reads comes from the format's attribute at that slot; the draw
    // call info from its own per-instance buffer; anything else from the constants (OpenGL's current attribute values).
    std::vector<VkVertexInputAttributeDescription> attributes;
    std::vector<VkVertexInputBindingDescription> bindings;
    const auto newBinding = [&](uint32_t stride, VkVertexInputRate rate) {
        bindings.push_back({ (uint32_t)bindings.size(), stride, rate });
        return (int8_t)(bindings.size() - 1);
    };
    const Shader::Reflection vertexReflection = vertexShader->getReflection(dialectInUse(), shader::Variant::Mono);
    for (const auto& input : vertexReflection.inputs) {
        if (input.second < 0 || input.second >= (int32_t)MAX_INPUT_LOCATIONS) {
            continue;
        }
        const uint32_t location = (uint32_t)input.second;
        const NumberKind kind = vertexModule->inputKinds[location];
        VkVertexInputAttributeDescription attribute {};
        attribute.location = location;
        if (location == Stream::DRAW_CALL_INFO) {
            if (object.drawCallInfoBinding < 0) {
                object.drawCallInfoBinding = newBinding(2 * sizeof(int16_t), VK_VERTEX_INPUT_RATE_INSTANCE);
            }
            attribute.binding = (uint32_t)object.drawCallInfoBinding;
            attribute.format = kind == NumberKind::UNSIGNED ? VK_FORMAT_R16G16_UINT : VK_FORMAT_R16G16_SINT;
            attributes.push_back(attribute);
            continue;
        }
        const Stream::Attribute* fed = nullptr;
        if (key.format) {
            const auto found = key.format->getAttributes().find((Stream::Slot)location);
            if (found != key.format->getAttributes().end() && found->second._channel < VKPipelineObject::MAX_CHANNELS) {
                fed = &found->second;
            }
        }
        const VkFormat format = fed ? matchKind(evalVertexFormat(fed->_element), kind) : VK_FORMAT_UNDEFINED;
        if (fed && format != VK_FORMAT_UNDEFINED) {
            int8_t& binding = object.channelBinding[fed->_channel];
            if (binding < 0) {
                binding = newBinding(key.strides[fed->_channel],
                                     fed->_frequency == Stream::PER_INSTANCE ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX);
            }
            attribute.binding = (uint32_t)binding;
            attribute.format = format;
            attribute.offset = (uint32_t)fed->_offset;
        } else {
            // the constants: one buffer, sixteen float values then sixteen integer ones, every vertex reading the same
            if (object.defaultsBinding < 0) {
                object.defaultsBinding = newBinding(0, VK_VERTEX_INPUT_RATE_VERTEX);
            }
            const bool isFloat = kind == NumberKind::FLOAT || kind == NumberKind::NONE;
            attribute.binding = (uint32_t)object.defaultsBinding;
            attribute.format = isFloat ? VK_FORMAT_R32G32B32A32_SFLOAT
                : kind == NumberKind::SIGNED ? VK_FORMAT_R32G32B32A32_SINT : VK_FORMAT_R32G32B32A32_UINT;
            attribute.offset = (location + (isFloat ? 0 : MAX_INPUT_LOCATIONS)) * 4 * sizeof(float);
        }
        attributes.push_back(attribute);
    }
    // LAB: the vertex-input check (VertexInputCheck in the header). The effective key is everything Vulkan is told
    // about this pipeline; two keys with the same effective key made the same pipeline twice.
    {
        VertexInputCheck& check = _inputCheck;
        ++check.pipelines;
        bool declaredAt[MAX_INPUT_LOCATIONS] {};
        for (const auto& input : vertexReflection.inputs) {
            if (input.second >= 0 && input.second < (int32_t)MAX_INPUT_LOCATIONS) {
                declaredAt[input.second] = true;
            }
        }
        for (const VkVertexInputAttributeDescription& attribute : attributes) {
            ++check.declared;
            if ((int8_t)attribute.binding == object.drawCallInfoBinding) {
                ++check.fedByDrawCallInfo;
            } else if ((int8_t)attribute.binding == object.defaultsBinding) {
                ++check.fedByConstants;
                if (key.format && key.format->getAttributes().count((Stream::Slot)attribute.location)) {
                    ++check.noVulkanFormat;
                }
            } else {
                ++check.fedByFormat;
            }
        }
        for (uint32_t location = 0; location < MAX_INPUT_LOCATIONS; ++location) {
            const bool inModule = vertexModule->inputKinds[location] != NumberKind::NONE;
            if (inModule && !declaredAt[location]) {
                ++check.moduleOnly;
                qWarning() << "VK vertex input: the module reads location" << location << "but the reflection has no such input:"
                    << vertexShader->getSource().name.c_str();
            } else if (!inModule && declaredAt[location]) {
                ++check.reflectionOnly;
            }
        }
        uint32_t unused = 0;
        if (key.format) {
            for (const auto& attribute : key.format->getAttributes()) {
                const uint32_t slot = (uint32_t)attribute.first;
                if (slot >= MAX_INPUT_LOCATIONS || !declaredAt[slot]) {
                    ++unused;
                    ++check.unusedBySlot[slot < 16 ? slot : 15];
                }
            }
        }
        check.formatUnused += unused;
        check.pipelinesWithUnused += unused ? 1 : 0;

        std::string effective;
        const auto put = [&effective](const void* bytes, size_t size) { effective.append((const char*)bytes, size); };
        put(&key.pipeline, sizeof(key.pipeline));
        put(&key.primitive, sizeof(key.primitive));
        put(&key.colourCount, sizeof(key.colourCount));
        put(key.colours, sizeof(key.colours));
        put(&key.depth, sizeof(key.depth));
        put(&key.samples, sizeof(key.samples));
        put(object.channelBinding, sizeof(object.channelBinding));
        put(&object.defaultsBinding, sizeof(object.defaultsBinding));
        put(&object.drawCallInfoBinding, sizeof(object.drawCallInfoBinding));
        for (const VkVertexInputBindingDescription& binding : bindings) {
            const uint32_t fields[3] { binding.binding, binding.stride, (uint32_t)binding.inputRate };
            put(fields, sizeof(fields));
        }
        std::vector<VkVertexInputAttributeDescription> byLocation = attributes;
        std::sort(byLocation.begin(), byLocation.end(),
                  [](const VkVertexInputAttributeDescription& a, const VkVertexInputAttributeDescription& b) { return a.location < b.location; });
        for (const VkVertexInputAttributeDescription& attribute : byLocation) {
            const uint32_t fields[4] { attribute.location, attribute.binding, (uint32_t)attribute.format, attribute.offset };
            put(fields, sizeof(fields));
        }
        const bool duplicate = _effective[effective]++ > 0;
        if (duplicate) {
            ++check.duplicates;
            check.duplicatesByUnused += unused ? 1 : 0;
        }
    }

    VkPipelineVertexInputStateCreateInfo vertexInput { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vertexInput.vertexBindingDescriptionCount = (uint32_t)bindings.size();
    vertexInput.pVertexBindingDescriptions = bindings.data();
    vertexInput.vertexAttributeDescriptionCount = (uint32_t)attributes.size();
    vertexInput.pVertexAttributeDescriptions = attributes.data();

    VkPipelineInputAssemblyStateCreateInfo assembly { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    switch (key.primitive) {
        case POINTS: assembly.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST; break;
        case LINES: assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; break;
        case LINE_STRIP: assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
        case TRIANGLES: assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; break;
        case TRIANGLE_STRIP: assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; break;
        default: return object;   // triangle fans: not on every device (none of Apple's)
    }

    VkPipelineViewportStateCreateInfo viewport { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo raster { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    raster.depthClampEnable = state->isDepthClampEnable() && _context.features.depthClamp;
    raster.polygonMode = (state->getFillMode() == State::FILL_LINE && _context.features.fillModeNonSolid) ? VK_POLYGON_MODE_LINE
        : (state->getFillMode() == State::FILL_POINT && _context.features.fillModeNonSolid) ? VK_POLYGON_MODE_POINT : VK_POLYGON_MODE_FILL;
    raster.cullMode = state->getCullMode() == State::CULL_FRONT ? VK_CULL_MODE_FRONT_BIT
        : state->getCullMode() == State::CULL_BACK ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    // rows are kept as OpenGL keeps them, which turns a triangle's winding over in Vulkan's eyes: the other one is front
    raster.frontFace = state->isFrontFaceClockwise() ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    raster.depthBiasEnable = state->getDepthBias() != 0.0f || state->getDepthBiasSlopeScale() != 0.0f;
    raster.depthBiasConstantFactor = state->getDepthBias();
    raster.depthBiasSlopeFactor = state->getDepthBiasSlopeScale();
    raster.lineWidth = 1.0f;

    const uint32_t sampleMask = state->getSampleMask();
    VkPipelineMultisampleStateCreateInfo multisample { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    multisample.rasterizationSamples = key.samples;
    multisample.pSampleMask = &sampleMask;
    multisample.alphaToCoverageEnable = state->isAlphaToCoverageEnabled();

    VkPipelineDepthStencilStateCreateInfo depthStencil { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    depthStencil.depthTestEnable = state->isDepthTestEnabled();
    depthStencil.depthWriteEnable = state->isDepthTestEnabled() && state->getDepthTestWriteMask() != 0;
    depthStencil.depthCompareOp = (VkCompareOp)state->getDepthTestFunc();
    depthStencil.stencilTestEnable = state->isStencilEnabled();
    depthStencil.front = evalStencil(state->getStencilTestFront(), state->getStencilWriteMaskFront());
    depthStencil.back = evalStencil(state->getStencilTestBack(), state->getStencilWriteMaskBack());

    const State::BlendFunction& blend = state->getBlendFunction();
    VkPipelineColorBlendAttachmentState blendAttachment {};
    blendAttachment.blendEnable = blend.isEnabled();
    blendAttachment.srcColorBlendFactor = evalBlendFactor(blend.getSourceColor());
    blendAttachment.dstColorBlendFactor = evalBlendFactor(blend.getDestinationColor());
    blendAttachment.colorBlendOp = (VkBlendOp)blend.getOperationColor();   // the same order
    blendAttachment.srcAlphaBlendFactor = evalBlendFactor(blend.getSourceAlpha());
    blendAttachment.dstAlphaBlendFactor = evalBlendFactor(blend.getDestinationAlpha());
    blendAttachment.alphaBlendOp = (VkBlendOp)blend.getOperationAlpha();
    blendAttachment.colorWriteMask = (VkColorComponentFlags)state->getColorWriteMask();   // the same bits
    std::vector<VkPipelineColorBlendAttachmentState> blendAttachments(key.colourCount, blendAttachment);
    VkPipelineColorBlendStateCreateInfo colourBlend { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    colourBlend.attachmentCount = key.colourCount;
    colourBlend.pAttachments = blendAttachments.data();

    const VkDynamicState dynamics[] { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS };
    VkPipelineDynamicStateCreateInfo dynamic { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dynamic.dynamicStateCount = 3;
    dynamic.pDynamicStates = dynamics;

    VkPipelineRenderingCreateInfo rendering { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    rendering.colorAttachmentCount = key.colourCount;
    rendering.pColorAttachmentFormats = key.colours;
    rendering.depthAttachmentFormat = key.depth;
    rendering.stencilAttachmentFormat = (evalAspect(key.depth) & VK_IMAGE_ASPECT_STENCIL_BIT) ? key.depth : VK_FORMAT_UNDEFINED;

    VkGraphicsPipelineCreateInfo info { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depthStencil;
    info.pColorBlendState = &colourBlend;
    info.pDynamicState = &dynamic;
    info.layout = layout->layout;
    vkutil::setValidationLabel("pipeline " + vertexShader->getSource().name + " + " + pixelShader->getSource().name);
    const VkResult result = vkCreateGraphicsPipelines(_context.device, VK_NULL_HANDLE, 1, &info, nullptr, &object.pipeline);
    if (result != VK_SUCCESS) {
        qWarning() << "VK pipeline not made: vkCreateGraphicsPipelines =" << (int)result << "for program" << program->getID()
            << vertexShader->getSource().name.c_str() << pixelShader->getSource().name.c_str();
        object.pipeline = VK_NULL_HANDLE;
    }
    return object;
}
