//
//  VKShader.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKShader.h"
#include "VKLive.h"

#include <gpu/BackendChoice.h>
#include <gpu/Context.h>
#include <shaders/Shaders.h>

#include <QtCore/QDebug>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

using namespace gpu;
using namespace gpu::vk;

// SPIR-V's own numbers (the specification's), only the few this needs
namespace spv {
    const uint32_t MAGIC = 0x07230203;
    const uint32_t HEADER_WORDS = 5;
    const uint32_t OP_TYPE_INT = 21;
    const uint32_t OP_TYPE_FLOAT = 22;
    const uint32_t OP_TYPE_VECTOR = 23;
    const uint32_t OP_TYPE_MATRIX = 24;
    const uint32_t OP_TYPE_IMAGE = 25;
    const uint32_t OP_TYPE_SAMPLED_IMAGE = 27;
    const uint32_t OP_TYPE_ARRAY = 28;
    const uint32_t OP_TYPE_POINTER = 32;
    const uint32_t DECORATION_BINDING = 33;
    const uint32_t OP_VARIABLE = 59;
    const uint32_t DECORATION_LOCATION = 30;
    const uint32_t STORAGE_INPUT = 1;
    const uint32_t OP_DECORATE = 71;
    const uint32_t DECORATION_DESCRIPTOR_SET = 34;
    const uint32_t STORAGE_UNIFORM_CONSTANT = 0;   // samplers, textures, texture buffers
    const uint32_t STORAGE_UNIFORM = 2;            // uniform buffer blocks
    const uint32_t STORAGE_STORAGE_BUFFER = 12;
    const uint32_t OP_TYPE_RUNTIME_ARRAY = 29;
    const uint32_t DECORATION_BUFFER_BLOCK = 3;    // the old form of a storage buffer: a Uniform-class block so marked
    const uint32_t OP_TYPE_STRUCT = 30;
    const uint32_t OP_MEMBER_DECORATE = 72;
    const uint32_t DECORATION_NON_WRITABLE = 24;
}

namespace {
    // The variables that are storage buffers written the old way (SPIR-V before 1.3, which the engine's shader build
    // still emits): storage class Uniform, pointing (through arrays) at a block decorated BufferBlock. Going by the
    // storage class alone takes them for uniform buffers: the wrong descriptor kind, and on a real driver a lost device
    // (the Windows shader dialect's object transforms, 11-13).
    std::unordered_set<uint32_t> oldFormStorageBuffers(const std::vector<uint32_t>& words) {
        std::unordered_set<uint32_t> bufferBlocks;                // struct types decorated BufferBlock
        std::unordered_map<uint32_t, uint32_t> inner;             // pointer -> pointee, array -> element
        std::vector<std::pair<uint32_t, uint32_t>> uniforms;      // Uniform-class variable, its pointer type
        for (size_t at = spv::HEADER_WORDS; at < words.size();) {
            const uint32_t count = words[at] >> 16, op = words[at] & 0xFFFF;
            if (count == 0 || at + count > words.size()) {
                break;
            }
            if (op == spv::OP_DECORATE && count >= 3 && words[at + 2] == spv::DECORATION_BUFFER_BLOCK) {
                bufferBlocks.insert(words[at + 1]);
            } else if (op == spv::OP_TYPE_POINTER && count >= 4) {
                inner[words[at + 1]] = words[at + 3];
            } else if ((op == spv::OP_TYPE_ARRAY || op == spv::OP_TYPE_RUNTIME_ARRAY) && count >= 3) {
                inner[words[at + 1]] = words[at + 2];
            } else if (op == spv::OP_VARIABLE && count >= 4 && words[at + 3] == spv::STORAGE_UNIFORM) {
                uniforms.push_back({ words[at + 2], words[at + 1] });
            }
            at += count;
        }
        std::unordered_set<uint32_t> found;
        for (const auto& uniform : uniforms) {
            uint32_t type = uniform.second;
            for (int step = 0; step < 4 && bufferBlocks.find(type) == bufferBlocks.end(); ++step) {
                const auto next = inner.find(type);
                if (next == inner.end()) {
                    break;
                }
                type = next->second;
            }
            if (bufferBlocks.find(type) != bufferBlocks.end()) {
                found.insert(uniform.first);
            }
        }
        return found;
    }
}

// The engine's shaders only ever read their storage buffers, but none says so, and a storage buffer a vertex or
// fragment stage might write needs device features (vertexPipelineStoresAndAtomics, fragmentStoresAndAtomics) the lab
// leaves off. So every member of every BufferBlock struct is marked NonWritable here, which is the old SPIR-V form of
// "readonly buffer": the same module then needs no feature at all.
static void markStorageBlocksReadOnly(std::vector<uint32_t>& words) {
    struct Block { size_t decorationEnd; uint32_t members; };
    std::unordered_map<uint32_t, Block> blocks;                    // BufferBlock struct -> where its decoration ends
    std::unordered_set<uint64_t> marked;                           // (struct, member) already NonWritable
    for (size_t at = spv::HEADER_WORDS; at < words.size();) {
        const uint32_t count = words[at] >> 16, op = words[at] & 0xFFFF;
        if (count == 0 || at + count > words.size()) {
            return;
        }
        if (op == spv::OP_DECORATE && count >= 3 && words[at + 2] == spv::DECORATION_BUFFER_BLOCK) {
            blocks[words[at + 1]] = { at + count, 0 };
        } else if (op == spv::OP_MEMBER_DECORATE && count >= 4 && words[at + 3] == spv::DECORATION_NON_WRITABLE) {
            marked.insert(((uint64_t)words[at + 1] << 32) | words[at + 2]);
        } else if (op == spv::OP_TYPE_STRUCT && count >= 2) {
            const auto block = blocks.find(words[at + 1]);
            if (block != blocks.end()) {
                block->second.members = count - 2;
            }
        }
        at += count;
    }
    // inserted from the back of the module forward, so the places found above stay true
    std::vector<std::pair<size_t, uint32_t>> places;               // where, which struct
    for (const auto& block : blocks) {
        places.push_back({ block.second.decorationEnd, block.first });
    }
    std::sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& place : places) {
        std::vector<uint32_t> added;
        for (uint32_t member = 0; member < blocks[place.second].members; ++member) {
            if (marked.find(((uint64_t)place.second << 32) | member) == marked.end()) {
                added.push_back((4u << 16) | spv::OP_MEMBER_DECORATE);
                added.push_back(place.second);
                added.push_back(member);
                added.push_back(spv::DECORATION_NON_WRITABLE);
            }
        }
        words.insert(words.begin() + place.first, added.begin(), added.end());
    }
}

bool gpu::vk::assignDescriptorSets(std::vector<uint32_t>& words) {
    if (words.size() < spv::HEADER_WORDS || words[0] != spv::MAGIC) {
        return false;
    }
    // decorations come before the variables they name, so: the variables' storage classes first, then the decorations
    std::unordered_map<uint32_t, uint32_t> storageOf;
    for (size_t at = spv::HEADER_WORDS; at < words.size();) {
        const uint32_t count = words[at] >> 16, op = words[at] & 0xFFFF;
        if (count == 0 || at + count > words.size()) {
            return false;
        }
        if (op == spv::OP_VARIABLE && count >= 4) {
            storageOf[words[at + 2]] = words[at + 3];
        }
        at += count;
    }
    for (uint32_t variable : oldFormStorageBuffers(words)) {
        storageOf[variable] = spv::STORAGE_STORAGE_BUFFER;
    }
    for (size_t at = spv::HEADER_WORDS; at < words.size();) {
        const uint32_t count = words[at] >> 16, op = words[at] & 0xFFFF;
        if (op == spv::OP_DECORATE && count >= 4 && words[at + 2] == spv::DECORATION_DESCRIPTOR_SET) {
            const auto variable = storageOf.find(words[at + 1]);
            if (variable != storageOf.end()) {
                switch (variable->second) {
                    case spv::STORAGE_UNIFORM_CONSTANT: words[at + 3] = SET_TEXTURES; break;
                    case spv::STORAGE_UNIFORM: words[at + 3] = SET_UNIFORM_BUFFERS; break;
                    case spv::STORAGE_STORAGE_BUFFER: words[at + 3] = SET_RESOURCE_BUFFERS; break;
                    default: break;
                }
            }
        }
        at += count;
    }
    markStorageBlocksReadOnly(words);
    return true;
}

std::array<NumberKind, MAX_INPUT_LOCATIONS> gpu::vk::readInputKinds(const std::vector<uint32_t>& words) {
    std::array<NumberKind, MAX_INPUT_LOCATIONS> kinds {};
    if (words.size() < spv::HEADER_WORDS || words[0] != spv::MAGIC) {
        return kinds;
    }
    std::unordered_map<uint32_t, NumberKind> kindOfType;      // scalar, vector and matrix types
    std::unordered_map<uint32_t, uint32_t> pointee;           // pointer type -> what it points at
    std::unordered_map<uint32_t, uint32_t> locationOf;        // variable -> its location
    std::unordered_map<uint32_t, uint32_t> inputPointerOf;    // input variable -> its pointer type
    for (size_t at = spv::HEADER_WORDS; at < words.size();) {
        const uint32_t count = words[at] >> 16, op = words[at] & 0xFFFF;
        if (count == 0 || at + count > words.size()) {
            break;
        }
        if (op == spv::OP_TYPE_FLOAT && count >= 3) {
            kindOfType[words[at + 1]] = NumberKind::FLOAT;
        } else if (op == spv::OP_TYPE_INT && count >= 4) {
            kindOfType[words[at + 1]] = words[at + 3] ? NumberKind::SIGNED : NumberKind::UNSIGNED;
        } else if ((op == spv::OP_TYPE_VECTOR || op == spv::OP_TYPE_MATRIX) && count >= 4) {
            kindOfType[words[at + 1]] = kindOfType[words[at + 2]];
        } else if (op == spv::OP_TYPE_POINTER && count >= 4) {
            pointee[words[at + 1]] = words[at + 3];
        } else if (op == spv::OP_VARIABLE && count >= 4 && words[at + 3] == spv::STORAGE_INPUT) {
            inputPointerOf[words[at + 2]] = words[at + 1];
        } else if (op == spv::OP_DECORATE && count >= 4 && words[at + 2] == spv::DECORATION_LOCATION) {
            locationOf[words[at + 1]] = words[at + 3];
        }
        at += count;
    }
    for (const auto& input : inputPointerOf) {
        const auto location = locationOf.find(input.first);
        if (location != locationOf.end() && location->second < MAX_INPUT_LOCATIONS) {
            kinds[location->second] = kindOfType[pointee[input.second]];
        }
    }
    return kinds;
}

ShaderBindings gpu::vk::readBindings(const std::vector<uint32_t>& words) {
    ShaderBindings bindings;
    if (words.size() < spv::HEADER_WORDS || words[0] != spv::MAGIC) {
        return bindings;
    }
    struct ImageType { uint32_t sampledType; uint32_t dim; bool depth, arrayed, multisampled, storage; };
    std::unordered_map<uint32_t, NumberKind> kindOfType;
    std::unordered_map<uint32_t, ImageType> images;
    std::unordered_map<uint32_t, uint32_t> inner;         // sampled image -> image, array -> element, pointer -> pointee
    std::unordered_map<uint32_t, uint32_t> bindingOf;     // variable -> its binding
    struct Variable { uint32_t id, pointer, storage; };
    std::vector<Variable> variables;
    for (size_t at = spv::HEADER_WORDS; at < words.size();) {
        const uint32_t count = words[at] >> 16, op = words[at] & 0xFFFF;
        if (count == 0 || at + count > words.size()) {
            break;
        }
        if (op == spv::OP_TYPE_FLOAT && count >= 3) {
            kindOfType[words[at + 1]] = NumberKind::FLOAT;
        } else if (op == spv::OP_TYPE_INT && count >= 4) {
            kindOfType[words[at + 1]] = words[at + 3] ? NumberKind::SIGNED : NumberKind::UNSIGNED;
        } else if (op == spv::OP_TYPE_IMAGE && count >= 8) {
            images[words[at + 1]] = { words[at + 2], words[at + 3], words[at + 4] == 1, words[at + 5] != 0, words[at + 6] != 0,
                                      words[at + 7] == 2 };
        } else if ((op == spv::OP_TYPE_SAMPLED_IMAGE || op == spv::OP_TYPE_ARRAY) && count >= 3) {
            inner[words[at + 1]] = words[at + 2];
        } else if (op == spv::OP_TYPE_POINTER && count >= 4) {
            inner[words[at + 1]] = words[at + 3];
        } else if (op == spv::OP_VARIABLE && count >= 4) {
            variables.push_back({ words[at + 2], words[at + 1], words[at + 3] });
        } else if (op == spv::OP_DECORATE && count >= 4 && words[at + 2] == spv::DECORATION_BINDING) {
            bindingOf[words[at + 1]] = words[at + 3];
        }
        at += count;
    }
    const std::unordered_set<uint32_t> oldFormStorage = oldFormStorageBuffers(words);
    std::vector<ShaderBindings::Shared> seen;   // every bound variable's (set, binding); 3 = a class with no set of ours
    for (Variable& variable : variables) {
        if (oldFormStorage.find(variable.id) != oldFormStorage.end()) {
            variable.storage = spv::STORAGE_STORAGE_BUFFER;
        }
        const auto binding = bindingOf.find(variable.id);
        if (binding == bindingOf.end()) {
            continue;
        }
        {
            // the set assignDescriptorSets gives the variable's class
            const uint32_t set = variable.storage == spv::STORAGE_UNIFORM ? (uint32_t)SET_UNIFORM_BUFFERS
                : variable.storage == spv::STORAGE_UNIFORM_CONSTANT ? (uint32_t)SET_TEXTURES
                : variable.storage == spv::STORAGE_STORAGE_BUFFER ? (uint32_t)SET_RESOURCE_BUFFERS : 3u;
            const auto same = [set, &binding](const ShaderBindings::Shared& other) {
                return other.set == set && other.binding == binding->second;
            };
            if (std::find_if(seen.begin(), seen.end(), same) == seen.end()) {
                seen.push_back({ set, binding->second });
            } else if (std::find_if(bindings.shared.begin(), bindings.shared.end(), same) == bindings.shared.end()) {
                bindings.shared.push_back({ set, binding->second });
            }
        }
        if (variable.storage == spv::STORAGE_UNIFORM) {
            bindings.uniformBuffers.push_back(binding->second);
        } else if (variable.storage == spv::STORAGE_STORAGE_BUFFER) {
            bindings.storageBuffers.push_back(binding->second);
        } else if (variable.storage == spv::STORAGE_UNIFORM_CONSTANT) {
            // pointer -> (array ->) sampled image -> image
            uint32_t type = variable.pointer;
            for (int step = 0; step < 4 && images.find(type) == images.end(); ++step) {
                const auto next = inner.find(type);
                if (next == inner.end()) {
                    break;
                }
                type = next->second;
            }
            const auto image = images.find(type);
            if (image == images.end() || image->second.storage) {
                // a bare sampler, a storage image: nothing the backend feeds
                bindings.unsupported.push_back(binding->second);
                continue;
            }
            TextureBinding texture;
            texture.binding = binding->second;
            texture.dim = (uint8_t)image->second.dim;
            texture.arrayed = image->second.arrayed;
            texture.multisampled = image->second.multisampled;
            texture.depth = image->second.depth;
            texture.kind = kindOfType[image->second.sampledType];
            bindings.textures.push_back(texture);
        } else {
            bindings.unsupported.push_back(binding->second);   // a bound variable of a class the backend doesn't know
        }
    }
    return bindings;
}

// The platform's dialect.
shader::Dialect gpu::vk::dialectInUse() {
    return shader::DEFAULT_DIALECT;
}

// made at first use, never at launch (the client carries this library whether or not Vulkan is chosen)
struct LiveShaders {
    std::mutex mutex;
    std::vector<VKShader*> list;
};
static LiveShaders& live() {
    static LiveShaders shaders;
    return shaders;
}

static std::atomic<uint64_t> nextSerial { 1 };

static std::atomic<uint32_t> builderTextShaders { 0 };
static std::atomic<uint32_t> otherTextShaders { 0 };

TextShader gpu::vk::textShaderKind(const Shader::Source& source) {
    static const std::string VERSION_KEY { "//PROCEDURAL_VERSION" };
    static const std::string BLOCK_KEY { "//PROCEDURAL_BLOCK" };
    static const char* const VERSION_LINES[] = {
        "#define PROCEDURAL_V1", "#define PROCEDURAL_V2", "#define PROCEDURAL_V3", "#define PROCEDURAL_V4",
    };
    if (source.replacements.empty()) {
        return TextShader::BUILD;
    }
    if (source.replacements.size() == 1) {
        const auto& only = *source.replacements.begin();
        if (only.first == VERSION_KEY) {
            for (const char* line : VERSION_LINES) {
                if (only.second == line) {
                    return TextShader::BUILD;   // nothing of a builder in it
                }
            }
        }
    }
    return source.replacements.count(BLOCK_KEY) ? TextShader::BUILDER_TEXT : TextShader::OTHER_TEXT;
}

TextShaderCounts gpu::vk::textShaderCounts() {
    TextShaderCounts counts;
    // a shader that carries a builder's code, counted here when it is made, plus the shader materials that were
    // given the shared plain template with no code in it (counted at the material's first draw: BackendChoice.h)
    counts.builderText = builderTextShaders.load(std::memory_order_relaxed)
        + gpu::ownTextProgramsDrawnPlain().load(std::memory_order_relaxed);
    counts.otherText = otherTextShaders.load(std::memory_order_relaxed);
    return counts;
}

VKShader::VKShader(const vkutil::Context& context) : context(context), serial(nextSerial++) {}

uint64_t VKShader::serialOf(const Shader& shader) {
    if (shader.isProgram()) {
        return 0;   // a program's backend slot holds its number object, never a VKShader (as sync refuses a program)
    }
    const VKShader* made = Backend::getGPUObject<VKShader>(shader);
    return made ? made->serial : 0;
}

void ModuleHold::destroyNow() {
    if (module != VK_NULL_HANDLE) {
        // a device seen lost is asked nothing more, not even a destroy (VKLive.h): the module goes with the process
        if (!deviceIsLost()) {
            vkDestroyShaderModule(device, module, nullptr);
        }
        module = VK_NULL_HANDLE;
    }
}

void VKShader::releaseAll() {
    // Every pipeline is made in line on the drawing thread (no worker pool), so no create call is reading a module
    // while this runs: a job's count, if one were left, then holds a holder with no module.
    std::lock_guard<std::mutex> guard(live().mutex);
    for (VKShader* shader : live().list) {
        if (shader->hold) {
            shader->hold->destroyNow();
            shader->hold.reset();
        }
        shader->module = VK_NULL_HANDLE;
    }
    live().list.clear();
}

const VKShader* VKShader::sync(const vkutil::Context& context, const Shader& shader, bool& madeNow) {
    madeNow = false;
    if (shader.isProgram()) {
        // A program is never given a module. Its gpuObject place holds the program's number for the pipeline cache
        // (VKPipeline.cpp, ObjectSerial), which read here as a VKShader would be another object's bytes. Callers hand
        // in a program's stage shaders; this line makes that a rule.
        static uint32_t said = 0;
        if (++said <= 8) {
            qWarning() << "VK shader refused: a program was handed to the stage shaders' sync:" << shader.getSource().name.c_str();
        }
        return nullptr;
    }
    if (VKShader* made = Backend::getGPUObject<VKShader>(shader)) {
        return made->module != VK_NULL_HANDLE ? made : nullptr;
    }
    madeNow = true;
    VKShader* made = new VKShader(context);
    Backend::setGPUObject(shader, made);   // kept even when it fails: one try a shader

    // the SPIR-V of the dialect in use, one eye
    static const shader::Binary NONE;
    const shader::Binary* found = &NONE;
    const auto dialect = shader.getSource().dialectSources.find(dialectInUse());
    if (dialect != shader.getSource().dialectSources.end()) {
        const auto variant = dialect->second.variantSources.find(shader::Variant::Mono);
        if (variant != dialect->second.variantSources.end()) {
            found = &variant->second.spirv;
        }
    }
    const shader::Binary& bytes = *found;
    std::vector<uint32_t> words(bytes.size() / sizeof(uint32_t));
    if (!words.empty()) {
        memcpy(words.data(), bytes.data(), words.size() * sizeof(uint32_t));
    }
    if (!assignDescriptorSets(words)) {
        qWarning() << "VK shader not made: no SPIR-V (" << bytes.size() << "bytes ) for shader" << shader.getSource().name.c_str()
            << "id" << shader.getSource().id;
        return nullptr;
    }
    made->inputKinds = readInputKinds(words);
    made->bindings = readBindings(words);
    VkShaderModuleCreateInfo info { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    info.codeSize = words.size() * sizeof(uint32_t);
    info.pCode = words.data();
    vkutil::setValidationLabel("shader " + shader.getSource().name);
    VkShaderModule module = VK_NULL_HANDLE;
    const VkResult result = vkCreateShaderModule(context.device, &info, nullptr, &module);
    if (result != VK_SUCCESS) {
        made->module = VK_NULL_HANDLE;
        qWarning() << "VK shader not made: vkCreateShaderModule =" << (int)result << "for shader" << shader.getSource().name.c_str();
        return nullptr;
    }
    made->hold = std::make_shared<ModuleHold>(context.device, module);
    made->module = module;
    // A shader made from text has just been given its template's build module (see TextShader): counted once a
    // shader object, and said once for the process. No text of the shader is read, kept or printed.
    const TextShader kind = textShaderKind(shader.getSource());
    if (kind != TextShader::BUILD) {
        const uint32_t before = (kind == TextShader::BUILDER_TEXT ? builderTextShaders : otherTextShaders)++;
        if (before == 0) {
            vkutil::logLine(kind == TextShader::BUILDER_TEXT
                ? "a shader material's own code is not compiled in the Vulkan view: its surfaces are drawn with the plain material (said once; counted)"
                : "a shader with text put in at run time is not compiled in the Vulkan view: it is drawn as its build shader (said once; counted)");
        }
    }
    {
        std::lock_guard<std::mutex> guard(live().mutex);
        live().list.push_back(made);
    }
    return made;
}

VKShader::~VKShader() {
    std::lock_guard<std::mutex> guard(live().mutex);
    const auto mine = std::find(live().list.begin(), live().list.end(), this);
    if (mine != live().list.end()) {
        live().list.erase(mine);
    }
    // the shader's count goes; the module is destroyed here unless a pipeline creation job still names it, and then
    // when that job goes (after releaseAll there is no holder: the module went with the device's others)
    hold.reset();
}
