//
//  VKTexture.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKTexture.h"

#include <gpu/Context.h>

#include <QtCore/QDebug>

#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace gpu;
using namespace gpu::vk;

VkFormat gpu::vk::evalFormat(const Element& element) {
    const Semantic semantic = element.getSemantic();
    const Type type = element.getType();
    const Dimension dimension = element.getDimension();
    switch (semantic) {
        case DEPTH:
            return (type == UINT16 || type == NUINT16) ? VK_FORMAT_D16_UNORM : VK_FORMAT_D32_SFLOAT;
        case DEPTH_STENCIL:
            // 24-bit depth with stencil isn't offered by every GPU (Apple's have none); 32-bit float depth is, and
            // reversed depth is at its best in it
            return VK_FORMAT_D32_SFLOAT_S8_UINT;
        // the block formats a desktop file texture is stored in (the device must offer them: see syncStored)
        case COMPRESSED_BC1_SRGB: return VK_FORMAT_BC1_RGB_SRGB_BLOCK;
        case COMPRESSED_BC1_SRGBA: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
        case COMPRESSED_BC3_SRGBA: return VK_FORMAT_BC3_SRGB_BLOCK;
        case COMPRESSED_BC4_RED: return VK_FORMAT_BC4_UNORM_BLOCK;
        case COMPRESSED_BC5_XY: return VK_FORMAT_BC5_UNORM_BLOCK;
        case COMPRESSED_BC6_RGB: return VK_FORMAT_BC6H_UFLOAT_BLOCK;
        case COMPRESSED_BC7_SRGBA: return VK_FORMAT_BC7_SRGB_BLOCK;
        case R11G11B10:
            return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        case RGB9E5:
            return VK_FORMAT_E5B9G9R9_UFLOAT_PACK32;
        default:
            break;
    }
    const bool srgb = semantic == SRGB || semantic == SRGBA || semantic == SBGRA;
    const bool bgra = semantic == BGRA || semantic == SBGRA;
    switch (type) {
        case NUINT8:
        case UINT8:
            if (type == UINT8 && dimension != VEC4) {
                break;
            }
            switch (dimension) {
                case SCALAR: return VK_FORMAT_R8_UNORM;
                case VEC2: return VK_FORMAT_R8G8_UNORM;
                case VEC3:   // three bytes are stored as four everywhere
                case VEC4:
                    if (bgra) {
                        return srgb ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
                    }
                    return srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
                default: break;
            }
            break;
        case NINT8:
            switch (dimension) {
                case SCALAR: return VK_FORMAT_R8_SNORM;
                case VEC2: return VK_FORMAT_R8G8_SNORM;
                case VEC3:
                case VEC4: return VK_FORMAT_R8G8B8A8_SNORM;
                default: break;
            }
            break;
        case NUINT16:
            switch (dimension) {
                case SCALAR: return VK_FORMAT_R16_UNORM;
                case VEC2: return VK_FORMAT_R16G16_UNORM;
                case VEC3:
                case VEC4: return VK_FORMAT_R16G16B16A16_UNORM;
                default: break;
            }
            break;
        case HALF:
            switch (dimension) {
                case SCALAR: return VK_FORMAT_R16_SFLOAT;
                case VEC2: return VK_FORMAT_R16G16_SFLOAT;
                case VEC3:
                case VEC4: return VK_FORMAT_R16G16B16A16_SFLOAT;
                default: break;
            }
            break;
        case FLOAT:
            switch (dimension) {
                case SCALAR: return VK_FORMAT_R32_SFLOAT;
                case VEC2: return VK_FORMAT_R32G32_SFLOAT;
                case VEC3:
                case VEC4: return VK_FORMAT_R32G32B32A32_SFLOAT;
                default: break;
            }
            break;
        case NUINT2:
        case NINT2_10_10_10:
            return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        default:
            break;
    }
    return VK_FORMAT_UNDEFINED;
}

VkImageAspectFlags gpu::vk::evalAspect(VkFormat format) {
    switch (format) {
        case VK_FORMAT_D16_UNORM:
        case VK_FORMAT_D32_SFLOAT:
            return VK_IMAGE_ASPECT_DEPTH_BIT;
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
        case VK_FORMAT_D24_UNORM_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        default:
            return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

static void complainOnce(const Texture& texture, const char* why) {
    static std::set<uint32_t> told;
    const Element element = texture.getTexelFormat();
    const uint32_t key = ((uint32_t)element.getSemantic() << 16) | ((uint32_t)element.getType() << 8) | (uint32_t)element.getDimension();
    if (told.insert(key).second) {
        qWarning() << "VK texture not made:" << why << "semantic" << (int)element.getSemantic() << "type" << (int)element.getType()
            << "dimension" << (int)element.getDimension() << "for" << texture.source().c_str();
    }
}

static VKTexture::StoredStats _storedStats;
const VKTexture::StoredStats& VKTexture::storedStats() {
    return _storedStats;
}

// One stored mip face, as the bytes Vulkan's copy wants: rows tight (the engine pads rows to 4 bytes, as OpenGL's
// unpack does), and three channels widened to four (no GPU stores three). Empty when the size fits neither reading.
static bool appendFace(std::vector<uint8_t>& out, const uint8_t* bytes, size_t size, const Element& stored, bool compressed,
                       uint32_t width, uint32_t height, uint32_t slices) {
    if (compressed) {
        out.insert(out.end(), bytes, bytes + size);
        return true;
    }
    const uint32_t texel = stored.getSize();
    const uint32_t channels = stored.getScalarCount();
    if (texel == 0 || channels == 0) {
        return false;
    }
    const size_t tightRow = (size_t)width * texel;
    const size_t paddedRow = (tightRow + 3) & ~(size_t)3;
    const size_t rows = (size_t)height * slices;
    size_t rowStride = 0;
    if (size == tightRow * rows) {
        rowStride = tightRow;
    } else if (size == paddedRow * rows) {
        rowStride = paddedRow;
    } else {
        return false;
    }
    if (channels != 3) {
        if (rowStride == tightRow) {
            out.insert(out.end(), bytes, bytes + size);
        } else {
            for (size_t row = 0; row < rows; ++row) {
                out.insert(out.end(), bytes + row * rowStride, bytes + row * rowStride + tightRow);
            }
        }
        return true;
    }
    // three channels to four: the fourth is 1 in the channel's own kind of number
    const uint32_t channel = texel / 3;
    uint8_t one[4] { 0xff, 0xff, 0xff, 0xff };
    if (stored.getType() == HALF) {
        const uint16_t value = 0x3c00;
        memcpy(one, &value, 2);
    } else if (stored.getType() == FLOAT) {
        const float value = 1.0f;
        memcpy(one, &value, 4);
    } else if (channel > 2) {
        return false;
    }
    const size_t start = out.size();
    out.resize(start + rows * width * channel * 4);
    uint8_t* to = out.data() + start;
    for (size_t row = 0; row < rows; ++row) {
        const uint8_t* from = bytes + row * rowStride;
        for (uint32_t x = 0; x < width; ++x) {
            memcpy(to, from, texel);
            memcpy(to + texel, one, channel);
            to += channel * 4;
            from += texel;
        }
    }
    return true;
}

static void refuseStored(const Texture& texture, const char* why) {
    ++_storedStats.refused;
    static std::set<std::string> told;
    const Element stored = texture.getStoredMipFormat();
    char line[240];
    snprintf(line, sizeof(line), "%s: type %d slices %u, stored semantic %d type %d dimension %d", why, (int)texture.getType(),
             (unsigned)texture.getNumSlices(), (int)stored.getSemantic(), (int)stored.getType(), (int)stored.getDimension());
    if (told.insert(line).second) {
        qWarning() << "VK stored texture not made:" << line << "e.g." << texture.source().substr(0, 80).c_str();
    }
}

// A texture with stored texels: an image of every stored mip from the first whole one down, filled by one copy.
VKTexture* VKTexture::syncStored(const vkutil::Context& context, const Texture& texture) {
    // a refusal is remembered: the same texture is bound again at every draw that names it
    static std::set<const Texture*> refused;
    if (refused.count(&texture)) {
        return nullptr;
    }
    const auto refuse = [&](const char* why) -> VKTexture* {
        refused.insert(&texture);
        refuseStored(texture, why);
        return nullptr;
    };
    // no texels to read (a texture made in memory, which a saved frame keeps empty; a 3D one): its real shape, all zeros,
    // as OpenGL's replay leaves such a texture's storage (performance, 11-14).
    const bool noZeroed = false;
    const auto zeroedOrRefuse = [&](const char* why) -> VKTexture* {
        if (!noZeroed) {
            if (VKTexture* zeroed = syncCleared(context, texture)) {
                ++_storedStats.zeroed;
                qWarning() << "VK stored texture given zeros at its real shape (" << why << "):" << texture.source().substr(0, 80).c_str();
                return zeroed;
            }
        }
        return refuse(why);
    };
    if (!texture.hasStorage()) {
        if (!noZeroed) {
            if (VKTexture* zeroed = syncCleared(context, texture)) {
                ++_storedStats.zeroed;
                return zeroed;
            }
        }
        refused.insert(&texture);
        ++_storedStats.refused;
        return nullptr;   // nothing stored (a saved frame keeps no texels for it)
    }
    const Element texel = texture.getTexelFormat();
    // a stored format nobody set (a captured texture whose KTX header names a format the reader has no entry for, as a
    // one-channel float): the texels are in the format the texture is read in
    const Element stored = texture.getStoredMipFormat() == Element() ? texel : texture.getStoredMipFormat();
    const bool compressed = stored.isCompressed();
    if (texture.getType() != Texture::TEX_2D && texture.getType() != Texture::TEX_CUBE) {
        return zeroedOrRefuse("only flat and cube images yet");
    }
    if (compressed != texel.isCompressed() || (compressed && stored.getSemantic() != texel.getSemantic())) {
        return refuse("stored and read formats differ in their block format");
    }
    VkFormat format = evalFormat(texel);
    if (!compressed) {
        // the stored order of the channels decides (blue first, as a picture file often is)
        const Semantic order = stored.getSemantic();
        const bool srgb = format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_B8G8R8A8_SRGB;
        const bool unorm8 = format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_B8G8R8A8_UNORM;
        if (srgb || unorm8) {
            const bool blueFirst = order == BGRA || order == SBGRA;
            format = blueFirst ? (srgb ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM)
                               : (srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM);
        }
        const uint32_t storedChannels = stored.getScalarCount() == 3 ? 4 : stored.getScalarCount();
        const uint32_t readChannels = texel.getScalarCount() == 3 ? 4 : texel.getScalarCount();
        if (stored.getType() != texel.getType() || storedChannels != readChannels) {
            return refuse("stored and read formats differ in their numbers");
        }
    } else if (!context.features.textureCompressionBC) {
        return refuse("the device has no BC block formats");
    }
    if (format == VK_FORMAT_UNDEFINED || evalAspect(format) != VK_IMAGE_ASPECT_COLOR_BIT) {
        return refuse("no Vulkan format yet");
    }
    VkFormatProperties properties {};
    vkGetPhysicalDeviceFormatProperties(context.physical, format, &properties);
    if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        return refuse("the device can't sample this format");
    }

    const bool isCube = texture.getType() == Texture::TEX_CUBE;
    const uint32_t slices = texture.getNumSlices();
    const uint32_t faces = texture.getNumStoredFaces();          // a cube's (and a cube array's) faces; else one
    const uint32_t layers = isCube ? faces : slices;             // a flat array's slices are one stored face
    const uint32_t slicesPerFace = isCube ? 1 : slices;
    const uint16_t allMips = texture.getNumMips();
    // the first mip of which every face is stored, then every whole mip after it
    uint16_t first = allMips;
    for (uint16_t mip = 0; mip < allMips && first == allMips; ++mip) {
        bool whole = true;
        for (uint32_t face = 0; face < faces && whole; ++face) {
            whole = texture.isStoredMipFaceAvailable(mip, (uint8_t)face);
        }
        if (whole) {
            first = mip;
        }
    }
    if (first == allMips) {
        return refuse("no stored mip is whole");
    }
    std::vector<uint8_t> bytes;
    std::vector<VkBufferImageCopy> regions;
    uint32_t levels = 0;
    for (uint16_t mip = first; mip < allMips; ++mip) {
        const Vec3u size = texture.evalMipDimensions(mip);
        bool whole = true;
        const size_t mipStart = bytes.size();
        const size_t regionStart = regions.size();
        for (uint32_t face = 0; face < faces && whole; ++face) {
            const Texture::PixelsPointer data = texture.isStoredMipFaceAvailable(mip, (uint8_t)face)
                ? texture.accessStoredMipFace(mip, (uint8_t)face) : Texture::PixelsPointer();
            if (!data || data->size() == 0) {
                whole = false;
                break;
            }
            // a copy starts at a multiple of the texel's size, and of 4
            bytes.resize((bytes.size() + 15) & ~(size_t)15);
            VkBufferImageCopy region {};
            region.bufferOffset = bytes.size();
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)(mip - first), isCube ? face : 0, isCube ? 1 : slices };
            region.imageExtent = { size.x, size.y, 1 };
            if (!appendFace(bytes, data->data(), data->size(), stored, compressed, size.x, size.y, slicesPerFace)) {
                if (mip == first) {
                    return refuse("a stored mip's size fits no reading of its rows");
                }
                whole = false;
                break;
            }
            regions.push_back(region);
        }
        if (!whole) {
            bytes.resize(mipStart);
            regions.resize(regionStart);
            break;   // the mips after a missing one are left out: the image's levels must run on without a gap
        }
        ++levels;
    }
    if (levels == 0) {
        return zeroedOrRefuse("the first stored mip can't be read");
    }
    const Vec3u top = texture.evalMipDimensions(first);

    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.flags = isCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { top.x, top.y, 1 };
    info.mipLevels = levels;
    info.arrayLayers = layers;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo {};
    allocationInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    vkutil::Buffer staging;
    if (!vkutil::createBuffer(context, bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vkutil::BufferAccess::CPU_WRITES, staging)
        || !staging.mapped) {
        return refuse("no memory for the copy");
    }
    memcpy(staging.mapped, bytes.data(), bytes.size());
    VKTexture* made = new VKTexture(context);
    if (vmaCreateImage(context.allocator, &info, &allocationInfo, &made->image, &made->allocation, nullptr) != VK_SUCCESS) {
        vkutil::destroyBuffer(context, staging);
        delete made;
        return refuse("the image could not be made");
    }
    made->format = format;
    made->aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    made->extent = { info.extent.width, info.extent.height };
    made->layers = layers;
    made->mips = levels;
    made->cube = isCube;
    made->samples = VK_SAMPLE_COUNT_1_BIT;
    made->_layerViews.assign(made->layers, VK_NULL_HANDLE);

    VkCommandBuffer once = context.beginOnce();
    made->toLayout(once, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(once, staging.buffer, made->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)regions.size(), regions.data());
    made->toLayout(once, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const bool copied = context.endOnce(once);
    vkutil::destroyBuffer(context, staging);
    if (!copied) {
        delete made;
        return refuse("the copy was not carried out");
    }
    ++_storedStats.made;
    _storedStats.bytes += bytes.size();
    Backend::setGPUObject(texture, made);
    return made;
}

VKTexture* VKTexture::sync(const vkutil::Context& context, const Texture& texture) {
    if (VKTexture* made = Backend::getGPUObject<VKTexture>(texture)) {
        return made;
    }
    if (texture.getUsageType() == TextureUsageType::RESOURCE || texture.getUsageType() == TextureUsageType::STRICT_RESOURCE) {
        return syncStored(context, texture);
    }
    if (texture.getUsageType() == TextureUsageType::EXTERNAL) {
        return nullptr;   // another context's picture (a web page, a panel): a stand-in on replay
    }
    const VkFormat format = evalFormat(texture.getTexelFormat());
    if (format == VK_FORMAT_UNDEFINED) {
        complainOnce(texture, "no Vulkan format yet for");
        return nullptr;
    }
    if (texture.getType() != Texture::TEX_2D && texture.getType() != Texture::TEX_CUBE) {
        complainOnce(texture, "only flat and cube images yet;");
        return nullptr;
    }
    const VkImageAspectFlags aspect = evalAspect(format);
    const bool isCube = texture.getType() == Texture::TEX_CUBE;

    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.flags = isCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { texture.getWidth(), texture.getHeight(), 1 };
    info.mipLevels = 1;
    info.arrayLayers = (uint32_t)texture.getNumSlices() * (isCube ? 6 : 1);
    info.samples = (VkSampleCountFlagBits)std::max<uint32_t>(1, texture.getNumSamples());
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    // what a drawn-into image is used for: drawn into, sampled, copied from and to (a resolve, a blit, a picture)
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
        | ((aspect & VK_IMAGE_ASPECT_COLOR_BIT) ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo {};
    allocationInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VKTexture* made = new VKTexture(context);
    const VkResult result = vmaCreateImage(context.allocator, &info, &allocationInfo, &made->image, &made->allocation, nullptr);
    if (result != VK_SUCCESS) {
        qWarning() << "VK texture not made: vmaCreateImage =" << (int)result << "format" << (int)format << info.extent.width << "x"
            << info.extent.height << "samples" << (int)info.samples << "for" << texture.source().c_str();
        delete made;
        return nullptr;
    }
    made->format = format;
    made->aspect = aspect;
    made->extent = { info.extent.width, info.extent.height };
    made->layers = info.arrayLayers;
    made->cube = isCube;
    made->samples = info.samples;
    made->_layerViews.assign(made->layers, VK_NULL_HANDLE);
    Backend::setGPUObject(texture, made);
    return made;
}

VKTexture* VKTexture::syncCleared(const vkutil::Context& context, const Texture& texture) {
    if (VKTexture* made = Backend::getGPUObject<VKTexture>(texture)) {
        return made;
    }
    const VkFormat format = evalFormat(texture.getTexelFormat());
    const bool isCube = texture.getType() == Texture::TEX_CUBE, isVolume = texture.getType() == Texture::TEX_3D;
    // (a block format can't be cleared: such a texture stays refused)
    if (format == VK_FORMAT_UNDEFINED || evalAspect(format) != VK_IMAGE_ASPECT_COLOR_BIT || texture.getTexelFormat().isCompressed()
        || (texture.getType() != Texture::TEX_2D && !isCube && !isVolume) || texture.getNumSamples() > 1) {
        return nullptr;
    }
    VkFormatProperties properties {};
    vkGetPhysicalDeviceFormatProperties(context.physical, format, &properties);
    if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        return nullptr;
    }
    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.flags = isCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    info.imageType = isVolume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { texture.getWidth(), texture.getHeight(), isVolume ? std::max<uint32_t>(1, texture.getDepth()) : 1 };
    info.mipLevels = std::max<uint32_t>(1, texture.getNumMips());
    info.arrayLayers = isVolume ? 1 : std::max<uint32_t>(1, texture.getNumSlices()) * (isCube ? 6 : 1);
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    // (a flat one may be a target the frame reads; a cube or a 3D image here is only ever read)
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
        | ((isCube || isVolume) ? 0 : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo {};
    allocationInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    VKTexture* made = new VKTexture(context);
    if (vmaCreateImage(context.allocator, &info, &allocationInfo, &made->image, &made->allocation, nullptr) != VK_SUCCESS) {
        delete made;
        return nullptr;
    }
    made->format = format;
    made->aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    made->extent = { info.extent.width, info.extent.height };
    made->layers = info.arrayLayers;
    made->mips = info.mipLevels;
    made->cube = isCube;
    made->volume = isVolume;
    made->samples = VK_SAMPLE_COUNT_1_BIT;
    made->_layerViews.assign(made->layers, VK_NULL_HANDLE);
    VkCommandBuffer once = context.beginOnce();
    made->toLayout(once, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkClearColorValue zeros {};
    const VkImageSubresourceRange whole { VK_IMAGE_ASPECT_COLOR_BIT, 0, made->mips, 0, made->layers };
    vkCmdClearColorImage(once, made->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeros, 1, &whole);
    made->toLayout(once, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (!context.endOnce(once)) {
        delete made;
        return nullptr;
    }
    Backend::setGPUObject(texture, made);
    return made;
}

namespace gpu { namespace vk { void noteDeviceObjectDied(); } }

VKTexture::~VKTexture() {
    noteDeviceObjectDied();
    for (VkImageView view : _sampleViews) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(context.device, view, nullptr);
        }
    }
    for (VkImageView view : _layerViews) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(context.device, view, nullptr);
        }
    }
    if (image != VK_NULL_HANDLE) {
        vmaDestroyImage(context.allocator, image, allocation);
    }
}

VkImageView VKTexture::layerView(uint32_t layer) {
    if (layer >= layers) {
        return VK_NULL_HANDLE;
    }
    if (_layerViews[layer] == VK_NULL_HANDLE) {
        VkImageViewCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        info.image = image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = format;
        info.subresourceRange = { aspect, 0, 1, layer, 1 };
        vkCreateImageView(context.device, &info, nullptr, &_layerViews[layer]);
    }
    return _layerViews[layer];
}

VkImageView VKTexture::sampleView(VkImageViewType type) {
    uint32_t count = 1;
    switch (type) {
        case VK_IMAGE_VIEW_TYPE_2D: break;
        case VK_IMAGE_VIEW_TYPE_2D_ARRAY: count = layers; break;
        case VK_IMAGE_VIEW_TYPE_CUBE: if (!cube) { return VK_NULL_HANDLE; } count = 6; break;
        case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY: if (!cube) { return VK_NULL_HANDLE; } count = layers; break;
        case VK_IMAGE_VIEW_TYPE_3D: if (!volume) { return VK_NULL_HANDLE; } break;
        default: return VK_NULL_HANDLE;
    }
    if (volume && type != VK_IMAGE_VIEW_TYPE_3D) {
        return VK_NULL_HANDLE;
    }
    if (_sampleViews[type] == VK_NULL_HANDLE) {
        VkImageViewCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        info.image = image;
        info.viewType = type;
        info.format = format;
        info.subresourceRange = { (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : aspect, 0, mips, 0, count };
        vkCreateImageView(context.device, &info, nullptr, &_sampleViews[type]);
    }
    return _sampleViews[type];
}

void VKTexture::toLayout(VkCommandBuffer commands, VkImageLayout to) {
    if (layout == to) {
        return;
    }
    // the widest waits: correct everywhere, to be narrowed where a measurement asks
    VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcAccessMask = layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.oldLayout = layout;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = { aspect, 0, mips, 0, layers };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &barrier);
    layout = to;
}
