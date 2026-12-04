//
//  VKTexture.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKTexture.h"
#include "VKLive.h"
#include "VKFileRelease.h"

#include <gpu/Context.h>

#include <QtCore/QDebug>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gpu { namespace vk { void noteDeviceObjectDied(); } }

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
        // the block formats the Mac's own pictures are stored in (the built-in sky)
        case COMPRESSED_ETC2_RGB: return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
        case COMPRESSED_ETC2_SRGB: return VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK;
        case COMPRESSED_ETC2_RGB_PUNCHTHROUGH_ALPHA: return VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK;
        case COMPRESSED_ETC2_SRGB_PUNCHTHROUGH_ALPHA: return VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK;
        case COMPRESSED_ETC2_RGBA: return VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
        case COMPRESSED_ETC2_SRGBA: return VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
        case COMPRESSED_EAC_RED: return VK_FORMAT_EAC_R11_UNORM_BLOCK;
        case COMPRESSED_EAC_RED_SIGNED: return VK_FORMAT_EAC_R11_SNORM_BLOCK;
        case COMPRESSED_EAC_XY: return VK_FORMAT_EAC_R11G11_UNORM_BLOCK;
        case COMPRESSED_EAC_XY_SIGNED: return VK_FORMAT_EAC_R11G11_SNORM_BLOCK;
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

// Security's item 18 (11-18) and its rule of 11-19: a log line never carries a texture's address, only the FILE NAME
// ALONE. A web address's tail can hold a signed link's signature or a token, its path or a Windows path a user's
// name, and a data: or blob: address its content. So, in this order:
//   - an address whose scheme is data: or blob: (letters of either case, after any leading blanks) prints fixed words;
//   - nothing from the first '?' or '#' on;
//   - only what follows the last '/' or '\';
//   - at most 60 characters;
//   - every character that is not printable ASCII, and every double quote, is written as '?' (a name comes from a
//     world's file: it must not be able to end a line or its quotes);
//   - nothing left: fixed words.
// EVERY line of this library that names a texture goes through here (the 'not made' warnings and the draw path's two
// lines too, since 11-19); it is declared in VKTexture.h.
// fileNameCheck (below) holds it against five addresses at the backend's start.
std::string gpu::vk::fileNameOnly(const std::string& source) {
    size_t start = 0;
    while (start < source.size() && (unsigned char)source[start] <= 0x20) {
        ++start;
    }
    const auto schemeIs = [&source, start](const char* scheme) {   // the scheme in small letters, with its ':'
        for (size_t at = 0; scheme[at] != 0; ++at) {
            if (start + at >= source.size()) {
                return false;
            }
            const char have = source[start + at];
            if (((have >= 'A' && have <= 'Z') ? (char)(have + ('a' - 'A')) : have) != scheme[at]) {
                return false;
            }
        }
        return true;
    };
    if (schemeIs("data:") || schemeIs("blob:")) {
        return "(an address with no file name)";
    }
    std::string file = source.substr(0, source.find_first_of("?#"));
    const size_t slash = file.find_last_of("/\\");
    if (slash != std::string::npos) {
        file.erase(0, slash + 1);
    }
    if (file.size() > 60) {
        file.resize(60);
    }
    for (char& character : file) {
        if (character < 0x20 || character > 0x7e || character == '"') {
            character = '?';
        }
    }
    return file.empty() ? std::string("(no file name)") : file;
}

// Security, 11-19: the rule above held against five addresses, one PASS / FAIL line at the backend's start, BEFORE
// the first stored texture is made (as the format content check). The addresses are made up here; none is a real
// one. The line goes through the helper library's log function (vkutil::logLine).
void VKTexture::fileNameCheck() {
    const std::string longName(70, 'n');
    const char* const signedLink = "https://files.example/worlds/a%20b/sky.ktx?X-Signature=0123abcd&token=t#part";
    const char* const windowsPath = "C:\\Users\\somebody\\Pictures\\wall.png";
    const char* const dataAddress = " DATA:image/png;base64,AAAA/BBBB";
    const char* const quoted = "http://127.0.0.1/a\"b\n.png";
    const std::string results[5] { fileNameOnly(signedLink), fileNameOnly(windowsPath), fileNameOnly(dataAddress),
                                   fileNameOnly(quoted), fileNameOnly("https://files.example/" + longName + ".ktx?x=1") };
    const bool pass = results[0] == "sky.ktx" && results[1] == "wall.png" && results[2] == "(an address with no file name)"
        && results[3] == "a?b?.png" && results[4] == std::string(60, 'n') && fileNameOnly("") == "(no file name)"
        && fileNameOnly("blob:https://files.example/1234") == "(an address with no file name)";
    vkutil::logLine("file name check (a signed link with a query, a Windows path with a user's folder, a DATA: address, a name "
                    "with a quote and a line end, a name of 70 characters; then an empty address and a blob: one): %s: \"%s\", "
                    "\"%s\", \"%s\", \"%s\", %zu characters", pass ? "PASS" : "FAIL", results[0].c_str(), results[1].c_str(),
                    results[2].c_str(), results[3].c_str(), results[4].size());
}

// What the device says a format can be used for with optimal tiling: the answer the context took at device creation
// (vkutil::Context::formatAnswers; performance, 11-21: after the start no frame asks the device anything). A format
// outside Vulkan's core list reads as 0: no texture is made with it.
static VkFormatFeatureFlags formatFeatures(const vkutil::Context& context, VkFormat format) {
    return context.formatAnswer(format).optimalTiling;
}

static void complainOnce(const Texture& texture, const char* why) {
    static std::set<uint32_t> told;
    const Element element = texture.getTexelFormat();
    const uint32_t key = ((uint32_t)element.getSemantic() << 16) | ((uint32_t)element.getType() << 8) | (uint32_t)element.getDimension();
    if (told.insert(key).second) {
        qWarning() << "VK texture not made:" << why << "semantic" << (int)element.getSemantic() << "type" << (int)element.getType()
            << "dimension" << (int)element.getDimension() << "for" << fileNameOnly(texture.source()).c_str();
    }
}

static VKTexture::StoredStats _storedStats;
static std::atomic<bool> _storedNames { false };
static bool _fileNameChecked { false };
void VKTexture::setStoredNames(bool on) {
    _storedNames = on;
}
const VKTexture::StoredStats& VKTexture::storedStats() {
    return _storedStats;
}

// One stored mip face, as the bytes Vulkan's copy wants: rows tight (the engine pads rows to 4 bytes, as OpenGL's
// unpack does), and three channels widened to four (no GPU stores three). faceLayout says how many bytes that makes
// from the stored size alone (false when the size fits neither reading of its rows); writeFace writes exactly that
// many. (11-19: in two steps so a texture's faces go straight into the staging buffer, each planned before any is
// read; they used to be gathered in a growing vector and copied again.)
struct FaceLayout {
    size_t outSize { 0 };
    size_t rowStride { 0 };     // 0: block formats, the stored bytes as they are
    size_t tightRow { 0 };
    size_t rows { 0 };
    uint32_t width { 0 };
    uint32_t texel { 0 };
    uint32_t channel { 0 };     // one channel's bytes when three channels are widened to four, else 0
    uint8_t one[4] { 0xff, 0xff, 0xff, 0xff };   // the fourth channel: 1 in the channel's own kind of number
};

// One block's bytes for a block format (every one the engine names is 4 x 4 texels); 0 = a format not known here
static uint32_t blockBytes(Semantic blocks) {
    switch (blocks) {
        case COMPRESSED_BC1_SRGB:
        case COMPRESSED_BC1_SRGBA:
        case COMPRESSED_BC4_RED:
        case COMPRESSED_ETC2_RGB:
        case COMPRESSED_ETC2_SRGB:
        case COMPRESSED_ETC2_RGB_PUNCHTHROUGH_ALPHA:
        case COMPRESSED_ETC2_SRGB_PUNCHTHROUGH_ALPHA:
        case COMPRESSED_EAC_RED:
        case COMPRESSED_EAC_RED_SIGNED:
            return 8;
        case COMPRESSED_BC3_SRGBA:
        case COMPRESSED_BC5_XY:
        case COMPRESSED_BC6_RGB:
        case COMPRESSED_BC7_SRGBA:
        case COMPRESSED_ETC2_RGBA:
        case COMPRESSED_ETC2_SRGBA:
        case COMPRESSED_EAC_XY:
        case COMPRESSED_EAC_XY_SIGNED:
            return 16;
        default:
            return 0;
    }
}

static bool faceLayout(size_t size, const Element& stored, bool compressed, uint32_t width, uint32_t height, uint32_t slices,
                       FaceLayout& layout) {
    layout = FaceLayout();
    layout.width = width;
    if (compressed) {
        // Security's check (11-19): the copy reads blocks across x blocks down x one block's bytes for each slice
        // of the mip's extent, whatever the file says it stored: a stored size that is not exactly that is refused
        // (a shorter one would let the copy read past the face's bytes, past the staging buffer for the last face).
        // Each step is held under the stored size, so no product can wrap.
        const uint64_t block = blockBytes(stored.getSemantic());
        if (block == 0 || width == 0 || height == 0 || slices == 0) {
            return false;
        }
        const uint64_t blocks = (((uint64_t)width + 3) / 4) * (((uint64_t)height + 3) / 4);
        if (blocks > (uint64_t)size / block) {
            return false;
        }
        const uint64_t oneSlice = blocks * block;
        if (slices > (uint64_t)size / oneSlice || oneSlice * slices != (uint64_t)size) {
            return false;
        }
        layout.outSize = size;
        return true;
    }
    const uint32_t texel = stored.getSize();
    const uint32_t channels = stored.getScalarCount();
    if (texel == 0 || channels == 0) {
        return false;
    }
    layout.texel = texel;
    layout.tightRow = (size_t)width * texel;
    const size_t paddedRow = (layout.tightRow + 3) & ~(size_t)3;
    layout.rows = (size_t)height * slices;
    if (size == layout.tightRow * layout.rows) {
        layout.rowStride = layout.tightRow;
    } else if (size == paddedRow * layout.rows) {
        layout.rowStride = paddedRow;
    } else {
        return false;
    }
    if (channels != 3) {
        layout.outSize = layout.tightRow * layout.rows;
        return true;
    }
    // three channels to four
    layout.channel = texel / 3;
    if (stored.getType() == HALF) {
        const uint16_t value = 0x3c00;
        memcpy(layout.one, &value, 2);
    } else if (stored.getType() == FLOAT) {
        const float value = 1.0f;
        memcpy(layout.one, &value, 4);
    } else if (layout.channel > 2) {
        return false;
    }
    layout.outSize = layout.rows * width * layout.channel * 4;
    return true;
}

static void writeFace(uint8_t* to, const uint8_t* bytes, const FaceLayout& layout) {
    if (layout.channel == 0) {
        if (layout.rowStride == 0 || layout.rowStride == layout.tightRow) {
            memcpy(to, bytes, layout.outSize);
        } else {
            for (size_t row = 0; row < layout.rows; ++row) {
                memcpy(to + row * layout.tightRow, bytes + row * layout.rowStride, layout.tightRow);
            }
        }
        return;
    }
    for (size_t row = 0; row < layout.rows; ++row) {
        const uint8_t* from = bytes + row * layout.rowStride;
        for (uint32_t x = 0; x < layout.width; ++x) {
            memcpy(to, from, layout.texel);
            memcpy(to + layout.texel, layout.one, layout.channel);
            to += layout.channel * 4;
            from += layout.texel;
        }
    }
}

static void refuseStored(const Texture& texture, const char* why) {
    ++_storedStats.refused;
    static std::set<std::string> told;
    const Element stored = texture.getStoredMipFormat();
    char line[240];
    snprintf(line, sizeof(line), "%s: type %d slices %u, stored semantic %d type %d dimension %d", why, (int)texture.getType(),
             (unsigned)texture.getNumSlices(), (int)stored.getSemantic(), (int)stored.getType(), (int)stored.getDimension());
    if (told.insert(line).second) {
        qWarning() << "VK stored texture not made:" << line << "e.g." << fileNameOnly(texture.source()).c_str();
    }
}

// A texture with stored texels: an image of every stored mip from the first whole one down, filled by one copy.
// (Its lines name the file by fileNameOnly, above.)

VKTexture* VKTexture::imageOf(const Texture& texture) {
    VKTexture* const made = Backend::getGPUObject<VKTexture>(texture);
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    if (made && made->panel) {
        return nullptr;   // a panel's copy is no target and no source of anything but a draw's read (bindPanel)
    }
#endif
    return (made && made->hasImage()) ? made : nullptr;
}

VKTexture* VKTexture::syncStored(const vkutil::Context& context, const Texture& texture) {
    // A texture with no image yet keeps an object with no image (VKTexture::hasImage false) in its GPU-object place:
    //  - 'refused': a refusal is for good (the same texture is bound again at every draw that names it). The mark is
    //    on the texture's own object, so it goes when the texture does; a set of addresses would give a later
    //    texture at the same address the earlier one's refusal;
    //  - live, texels not arrived yet: not refused and no zeros: 'askedAtFrame' is this frame, the draw reads the
    //    stand-in, and it is asked again at its first bind of a LATER frame (VKTexture::wantsSync: one integer
    //    compare at every other bind of this frame; performance, 11-21).
    // Neither touches an object that already holds an image (a texture being made again from a larger mip keeps the
    // image it has).
    VKTexture* const before = Backend::getGPUObject<VKTexture>(texture);
    if (before && !before->hasImage() && before->refused) {
        return nullptr;
    }
    const auto noImageObject = [&]() -> VKTexture* {
        if (before) {
            return before->hasImage() ? nullptr : before;
        }
        VKTexture* none = new VKTexture(context);
        Backend::setGPUObject(texture, none);
        return none;
    };
    const auto refuse = [&](const char* why) -> VKTexture* {
        if (VKTexture* none = noImageObject()) {
            none->refused = true;
        }
        refuseStored(texture, why);
        return nullptr;
    };
    const bool live = isLive();
    const auto notYet = [&]() -> VKTexture* {
        if (VKTexture* none = noImageObject()) {
            none->askedAtFrame = frameNumber();
        }
        ++_storedStats.notYet;
        return nullptr;
    };
    // no texels to read (a texture made in memory, which a saved frame keeps empty; a 3D one): not live, its real
    // shape, all zeros, as OpenGL's replay leaves such a texture's storage (performance, 11-14)
    const auto zeroedOrRefuse = [&](const char* why) -> VKTexture* {
        bool deferred = false;
        if (VKTexture* zeroed = ((before && before->hasImage()) ? nullptr : syncCleared(context, texture, &deferred))) {
            ++_storedStats.zeroed;   // ('before', an object with no image, is gone: the zeroed one took its place)
            qWarning() << "VK stored texture given zeros at its real shape (" << why << "; a flat one reads the zeros stand-in until it is drawn into):"
                       << fileNameOnly(texture.source()).c_str();
            return zeroed;
        }
        // no zeros now: the ZEROS stand-in answers (not the unbound unit's black), refused for good or waiting
        if (VKTexture* none = noImageObject()) {
            none->readsZeros = true;
            if (deferred) {
                // this frame's allowance of first-contents copy bytes is used up: asked again at its first bind of
                // a later frame (wantsSync), as a texture whose texels have not arrived
                none->askedAtFrame = frameNumber();
                return nullptr;
            }
        }
        return refuse(why);
    };
    if (!texture.hasStorage()) {
        if (live) {
            return notYet();
        }
        if (VKTexture* zeroed = ((before && before->hasImage()) ? nullptr : syncCleared(context, texture))) {
            ++_storedStats.zeroed;
            return zeroed;
        }
        if (VKTexture* none = noImageObject()) {
            none->refused = true;
            none->readsZeros = true;   // it was to be zeros: the zeros stand-in answers
        }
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
    } else {
        const Semantic blocks = stored.getSemantic();
        const bool etc = blocks >= COMPRESSED_ETC2_RGB && blocks <= COMPRESSED_EAC_XY_SIGNED;
        if (etc ? !context.features.textureCompressionETC2 : !context.features.textureCompressionBC) {
            return refuse(etc ? "the device has no ETC2 block formats" : "the device has no BC block formats");
        }
    }
    if (format == VK_FORMAT_UNDEFINED || evalAspect(format) != VK_IMAGE_ASPECT_COLOR_BIT) {
        return refuse("no Vulkan format yet");
    }
    if (!(formatFeatures(context, format) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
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
        if (live) {
            return notYet();
        }
        return refuse("no stored mip is whole");
    }
    // Pass 1, the sizes alone (nothing is read yet): where each face goes in ONE staging buffer of the exact size
    struct PlannedFace {
        uint16_t mip { 0 };
        uint8_t face { 0 };
        size_t storedSize { 0 };
        size_t offset { 0 };
        FaceLayout layout;
    };
    std::vector<PlannedFace> planned;          // one for each region, in the same order
    std::vector<VkBufferImageCopy> regions;
    size_t total = 0;
    uint32_t levels = 0;
    for (uint16_t mip = first; mip < allMips; ++mip) {
        const Vec3u size = texture.evalMipDimensions(mip);
        bool whole = true;
        const size_t mipStart = total;
        const size_t regionStart = regions.size();
        for (uint32_t face = 0; face < faces && whole; ++face) {
            PlannedFace plan;
            plan.mip = mip;
            plan.face = (uint8_t)face;
            plan.storedSize = texture.isStoredMipFaceAvailable(mip, (uint8_t)face)
                ? (size_t)texture.getStoredMipFaceSize(mip, (uint8_t)face) : 0;
            if (plan.storedSize == 0) {
                whole = false;
                break;
            }
            if (!faceLayout(plan.storedSize, stored, compressed, size.x, size.y, slicesPerFace, plan.layout)) {
                if (mip == first) {
                    return refuse(compressed ? "a stored mip's size is not its blocks' size"
                                             : "a stored mip's size fits no reading of its rows");
                }
                whole = false;
                break;
            }
            // a copy starts at a multiple of the texel's size, and of 4
            total = (total + 15) & ~(size_t)15;
            plan.offset = total;
            VkBufferImageCopy region {};
            region.bufferOffset = total;
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)(mip - first), isCube ? face : 0, isCube ? 1 : slices };
            region.imageExtent = { size.x, size.y, 1 };
            total += plan.layout.outSize;
            planned.push_back(plan);
            regions.push_back(region);
        }
        if (!whole) {
            total = mipStart;
            planned.resize(regionStart);
            regions.resize(regionStart);
            break;   // the mips after a missing one are left out: the image's levels must run on without a gap
        }
        ++levels;
    }
    if (levels == 0) {
        if (live) {
            return notYet();
        }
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
    if (!vkutil::createBuffer(context, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vkutil::BufferAccess::CPU_WRITES, staging)
        || !staging.mapped) {
        return refuse("no memory for the copy");
    }
    // Pass 2: each face straight from the storage's own bytes (a cached file's mapping where there is one) into its
    // place; the face's bytes are let go before the next is asked for. A face is copied ONLY when its bytes are
    // exactly the size pass 1 planned its place from (security, 11-21): a view of any other size, larger or smaller,
    // is treated as bytes gone, so writeFace never reads or writes past what was planned.
    StoredMakeScope storedMake;   // VKFileRelease.h: no cache file is let go while this make reads its bytes
    for (size_t at = 0; at < planned.size(); ++at) {
        const PlannedFace& plan = planned[at];
        const Texture::PixelsPointer data = texture.accessStoredMipFaceView(plan.mip, plan.face);
        if (data && data->size() == plan.storedSize) {
            writeFace((uint8_t*)staging.mapped + plan.offset, data->data(), plan.layout);
            continue;
        }
        // the bytes went between the two passes (a cache file removed): this mip and the ones after it are left out.
        // The image is then made with 'keep' levels (info.mipLevels below), so no view can name a level that was
        // neither written nor cleared.
        const uint32_t keep = (uint32_t)(plan.mip - first);
        if (keep == 0) {
            vkutil::destroyBuffer(context, staging);
            if (live) {
                return notYet();
            }
            return zeroedOrRefuse("the first stored mip can't be read");
        }
        const size_t cut = (size_t)keep * faces;
        total = planned[cut].offset;
        planned.resize(cut);
        regions.resize(cut);
        levels = keep;
        info.mipLevels = levels;
        break;
    }
    storedMake.end();   // every view is dropped: the cache files may be let go again
    VKTexture* made = new VKTexture(context);
    if (vkutil::createImageCounted(context.allocator, &info, &allocationInfo, &made->image, &made->allocation, nullptr) != VK_SUCCESS) {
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
    made->firstMip = first;
    made->checkedAtFrame = frameNumber();
    made->_layerViews.assign(made->layers, VK_NULL_HANDLE);
    made->written.reset(made->layers);

    const SetupWork work = beginSetup(context);
    VkCommandBuffer once = work.commands;
    made->toLayout(once, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(once, staging.buffer, made->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)regions.size(), regions.data());
    made->toLayout(once, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const bool copied = endSetup(context, work, WaitedFor::StoredTexture);
    if (work.waited) {
        vkutil::destroyBuffer(context, staging);
    } else {
        // recorded in the frame's set-up buffer: the staging memory is read when the frame runs, and goes with the
        // trash once that frame is done
        const vkutil::Context* device = &context;
        destroyLater([device, staging]() mutable { vkutil::destroyBuffer(*device, staging); });
    }
    if (!copied) {
        delete made;
        return refuse("the copy was not carried out");
    }
    made->written.markAll();   // every kept level of every layer came with the copy
    ++_storedStats.made;
    _storedStats.bytes += total;
    _storedStats.lastBytes = total;
    if (_storedNames.load(std::memory_order_relaxed)) {
        // only while the diagnostic line is on (performance, 11-21: no string per stored texture otherwise).
        // Security's item 18 (11-18): the FILE NAME ALONE (fileNameOnly, above); with which mip it was made from
        _storedStats.newest = fileNameOnly(texture.source()) + " from mip " + std::to_string(first)
            + " of " + std::to_string(allMips);
    }
    // How much of the texture is on the GPU now: its most detailed mip, with a new residency stamp, as the OpenGL
    // backends set it when they transfer (gpu/Texture.h). Whatever copies the texture elsewhere waits for that stamp:
    // a terrain draws a layer's map into its arrays only once the map's source has one, and again whenever it
    // changes (RenderableTerrainEntityItem.cpp, drawMapsDue). Without it every textured terrain showed its layers'
    // plain colours with Vulkan on (#376). Each make sets it, the first and each one again from a larger mip.
    texture.setResidentMip(first);
    Backend::setGPUObject(texture, made);
    return made;
}

VKTexture* VKTexture::sync(const vkutil::Context& context, const Texture& texture) {
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    if (texture.getUsageType() == TextureUsageType::EXTERNAL) {
        // A panel's texture is never a target and never made here: its object may HAVE an image (the backend's
        // copy), which only the draw's bind reads, through bindPanel (VKExternalTexture.cpp).
        return nullptr;
    }
#endif
    const bool stored = texture.getUsageType() == TextureUsageType::RESOURCE
        || texture.getUsageType() == TextureUsageType::STRICT_RESOURCE;
    if (stored && !_fileNameChecked) {
        _fileNameChecked = true;   // before the first stored texture is made, once (the present thread)
        fileNameCheck();
    }
    if (VKTexture* made = Backend::getGPUObject<VKTexture>(texture)) {
        if (!made->hasImage()) {
            // a stored texture with no image yet (see syncStored): refused for good, or asked once a frame
            if (!stored || made->refused || !made->wantsSync(frameNumber())) {
                return nullptr;
            }
            return syncStored(context, texture);
        }
        // Live: a stored texture made from a smaller mip is made again once the next larger mip has arrived whole;
        // looked at every half second of frames or so, within the frame's allowance in count and bytes (VKLive.h).
        // No streaming by detail level: the largest mip that is there.
        // REACHED FROM THE DRAW'S BIND through VKTexture::wantsSync (an image with firstMip > 0), which must use the
        // object this hands back: the one before is deleted when the new one takes its place, and its image and
        // views go to the trash, so a frame in flight still reads them.
        // THIS IS SAFE ONLY WHILE DESCRIPTOR SETS ARE MADE AGAIN EVERY FRAME (the pool is reset at each frame's
        // start, keepSetsLevel() 0): no set of a later frame names the old views. If sets are ever kept across
        // frames, a texture made again must drop every kept set that names the old image (security, 11-21).
        const uint64_t CHECK_EVERY_FRAMES = 30;
        if (made->firstMip > 0 && isLive() && frameNumber() >= made->checkedAtFrame + CHECK_EVERY_FRAMES) {
            made->checkedAtFrame = frameNumber();
            bool larger = true;
            const uint32_t faces = texture.getNumStoredFaces();
            for (uint32_t face = 0; face < faces && larger; ++face) {
                larger = texture.isStoredMipFaceAvailable((uint16_t)(made->firstMip - 1), (uint8_t)face);
            }
            if (larger && takeRemakeAllowance()) {
                if (VKTexture* better = syncStored(context, texture)) {
                    ++_storedStats.madeAgain;
                    noteRemade(_storedStats.lastBytes);
                    return better;   // ('made' is gone: it was deleted when this one took its place)
                }
            }
        }
        return made;
    }
    if (stored) {
        return syncStored(context, texture);
    }
    if (texture.getUsageType() == TextureUsageType::EXTERNAL) {
        return nullptr;   // another context's picture (a web page, a panel): a stand-in until the panels step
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
    info.samples = (VkSampleCountFlagBits)std::max<uint32_t>(1, texture.getNumSamples());
    // every level the texture names, for a one-sample colour image (the terrain's layer arrays, a shadow cookie
    // array): Batch::generateTextureMips fills them (VKTexture::generateMips); until then a shader sees level 0 alone
    // (sampledMips = 1 below; sampleView covers sampledMips levels), so no view samples a level never written
    const bool mipped = (aspect & VK_IMAGE_ASPECT_COLOR_BIT) && info.samples == VK_SAMPLE_COUNT_1_BIT && texture.getNumMips() > 1;
    info.mipLevels = mipped ? (uint32_t)texture.getNumMips() : 1;
    info.arrayLayers = (uint32_t)texture.getNumSlices() * (isCube ? 6 : 1);
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    // what a drawn-into image is used for: drawn into, sampled, copied from and to (a resolve, a blit, a picture)
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
        | ((aspect & VK_IMAGE_ASPECT_COLOR_BIT) ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo {};
    allocationInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VKTexture* made = new VKTexture(context);
    const VkResult result = vkutil::createImageCounted(context.allocator, &info, &allocationInfo, &made->image, &made->allocation, nullptr);
    if (result != VK_SUCCESS) {
        qWarning() << "VK texture not made: vmaCreateImage =" << (int)result << "format" << (int)format << info.extent.width << "x"
            << info.extent.height << "samples" << (int)info.samples << "for" << fileNameOnly(texture.source()).c_str();
        delete made;
        return nullptr;
    }
    made->format = format;
    made->aspect = aspect;
    made->extent = { info.extent.width, info.extent.height };
    made->layers = info.arrayLayers;
    made->mips = info.mipLevels;
    made->sampledMips = 1;
    made->cube = isCube;
    made->samples = info.samples;
    made->_layerViews.assign(made->layers, VK_NULL_HANDLE);
    made->written.reset(made->layers);
    Backend::setGPUObject(texture, made);
    return made;
}

// the size of one texel of a plain (not block) format this backend makes; 0 = not one of them
static uint32_t plainTexelBytes(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM: return 1;
        case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM: case VK_FORMAT_R16_UNORM: case VK_FORMAT_R16_SFLOAT: return 2;
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SNORM: case VK_FORMAT_R8G8B8A8_SRGB: case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB: case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32: case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32: case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R16G16_SFLOAT: case VK_FORMAT_R32_SFLOAT: return 4;
        case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SFLOAT: case VK_FORMAT_R32G32_SFLOAT: return 8;
        case VK_FORMAT_R32G32B32A32_SFLOAT: return 16;
        default: return 0;
    }
}

static std::atomic<uint64_t> _firstByPass { 0 }, _firstByCopy { 0 }, _firstCopyBytes { 0 }, _firstRefused { 0 };
static std::atomic<uint64_t> _firstCopyNsMax { 0 }, _firstDeferred { 0 }, _firstOverCap { 0 }, _layerViewsNotMade { 0 };
// the shared zero source (VKWritten.h): named by the backend at its start, null at its end
static std::atomic<VkBuffer> _zeroSource { VK_NULL_HANDLE };
static std::atomic<uint64_t> _zeroSourceBytes { 0 };
// first-contents copy bytes recorded in the frame being recorded (the recording thread's alone; live only)
static uint64_t _firstCopyFrame = 0, _firstCopyFrameBytes = 0;

FirstContentsCounts gpu::vk::firstContentsCounts() {
    FirstContentsCounts counts;
    counts.byPass = _firstByPass.load();
    counts.byCopy = _firstByCopy.load();
    counts.copyBytes = _firstCopyBytes.load();
    counts.copyNsMax = _firstCopyNsMax.load();
    counts.deferred = _firstDeferred.load();
    counts.refused = _firstRefused.load();
    counts.overCap = _firstOverCap.load();
    counts.viewsNotMade = _layerViewsNotMade.load();
    return counts;
}

void gpu::vk::setFirstContentsZeroSource(VkBuffer buffer, uint64_t bytes) {
    _zeroSourceBytes.store(buffer != VK_NULL_HANDLE ? bytes : 0);
    _zeroSource.store(buffer);
}

bool gpu::vk::recordFirstContents(const vkutil::Context& context, VkCommandBuffer commands, VkImage image, const VkImageCreateInfo& info,
                                  VkImageAspectFlags aspect, const FirstFill& fill, VkImageLayout finalLayout, std::function<void()>& after) {
    const bool attachmentUse = (info.usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) != 0;
    const bool colour = (aspect & VK_IMAGE_ASPECT_COLOR_BIT) != 0;
    // every level and layer at once; the widest waits, as toLayout's
    const auto change = [&](VkImageLayout from, VkImageLayout to) {
        VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        barrier.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = { aspect, 0, info.mipLevels, 0, info.arrayLayers };
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr,
                             1, &barrier);
    };
    const VkDevice device = context.device;
    if (firstWayFor(attachmentUse) == FirstWay::Pass) {
        if (info.imageType == VK_IMAGE_TYPE_3D) {
            ++_firstRefused;   // a 3D image is never made with attachment use here; it has no pass form
            return false;
        }
        // the views first, so nothing is recorded when one cannot be made
        std::vector<VkImageView> views;
        for (uint32_t level = 0; level < info.mipLevels; ++level) {
            for (uint32_t layer = 0; layer < info.arrayLayers; ++layer) {
                VkImageViewCreateInfo viewInfo { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
                viewInfo.image = image;
                viewInfo.viewType = info.imageType == VK_IMAGE_TYPE_1D ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_2D;
                viewInfo.format = info.format;
                viewInfo.subresourceRange = { aspect, level, 1, layer, 1 };
                VkImageView view = VK_NULL_HANDLE;
                if (vkCreateImageView(device, &viewInfo, nullptr, &view) != VK_SUCCESS) {
                    for (VkImageView made : views) {
                        vkDestroyImageView(device, made, nullptr);
                    }
                    ++_firstRefused;
                    return false;
                }
                views.push_back(view);
            }
        }
        const VkImageLayout drawn = colour ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        change(VK_IMAGE_LAYOUT_UNDEFINED, drawn);
        size_t next = 0;
        for (uint32_t level = 0; level < info.mipLevels; ++level) {
            for (uint32_t layer = 0; layer < info.arrayLayers; ++layer) {
                VkRenderingAttachmentInfo attachment { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
                attachment.imageView = views[next++];
                attachment.imageLayout = drawn;
                attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                attachment.clearValue = fill.clear;
                VkRenderingInfo pass { VK_STRUCTURE_TYPE_RENDERING_INFO };
                pass.renderArea = { { 0, 0 }, { std::max<uint32_t>(1, info.extent.width >> level), std::max<uint32_t>(1, info.extent.height >> level) } };
                pass.layerCount = 1;
                if (colour) {
                    pass.colorAttachmentCount = 1;
                    pass.pColorAttachments = &attachment;
                } else {
                    pass.pDepthAttachment = (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? &attachment : nullptr;
                    pass.pStencilAttachment = (aspect & VK_IMAGE_ASPECT_STENCIL_BIT) ? &attachment : nullptr;
                }
                context.beginRendering(commands, &pass);
                context.endRendering(commands);
            }
        }
        change(drawn, finalLayout);
        after = [device, views]() {
            for (VkImageView view : views) {
                vkDestroyImageView(device, view, nullptr);
            }
        };
        ++_firstByPass;
        return true;
    }
    // The copy. Zeros: regions that each read from offset 0 of the shared zero source (VKWritten.h: nothing made or
    // filled here; the cut writes every texel exactly once and no region reads past the source's end). A stand-in's
    // own texel (black with full alpha): a few bytes of its own, one region a level.
    const uint32_t texelBytes = plainTexelBytes(info.format);
    if (texelBytes == 0 || !colour || info.samples != VK_SAMPLE_COUNT_1_BIT || (!fill.zeros && texelBytes != 4)) {
        ++_firstRefused;
        return false;
    }
    const uint64_t total = firstCopyBytes(info.extent.width, info.extent.height, info.extent.depth, info.mipLevels, info.arrayLayers, texelBytes);
    if (total > FIRST_COPY_REFUSE_BYTES) {
        ++_firstOverCap;
        ++_firstRefused;
        return false;
    }
    const auto started = std::chrono::steady_clock::now();
    std::vector<VkBufferImageCopy> regions;
    VkBuffer from = VK_NULL_HANDLE;
    vkutil::Buffer own;
    if (fill.zeros) {
        from = _zeroSource.load();
        const uint64_t sourceBytes = _zeroSourceBytes.load();
        std::vector<FirstCopyRegion> cut;
        if (from == VK_NULL_HANDLE
            || !firstCopyRegions(info.extent.width, info.extent.height, info.extent.depth, info.mipLevels, info.arrayLayers, texelBytes, sourceBytes, cut)) {
            ++_firstRefused;
            return false;
        }
        regions.resize(cut.size());
        for (size_t i = 0; i < cut.size(); ++i) {
            VkBufferImageCopy& region = regions[i];
            region.bufferOffset = 0;   // every region reads the same zeros (bytes <= the source's size: the cut's check)
            region.imageSubresource = { aspect, cut[i].level, cut[i].firstLayer, cut[i].layerCount };
            region.imageOffset = { 0, (int32_t)cut[i].y, (int32_t)cut[i].z };
            region.imageExtent = { cut[i].width, cut[i].height, cut[i].depth };
        }
    } else {
        // only ever a stand-in: one texel a layer (4 to 24 bytes)
        static const uint64_t OWN_TEXEL_BYTES_MOST = 4096;
        if (total > OWN_TEXEL_BYTES_MOST
            || !vkutil::createBuffer(context, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vkutil::BufferAccess::CPU_WRITES, own) || !own.mapped) {
            vkutil::destroyBuffer(context, own);
            ++_firstRefused;
            return false;
        }
        for (uint64_t at = 0; at < total; at += 4) {
            memcpy((uint8_t*)own.mapped + at, fill.texel, 4);
        }
        from = own.buffer;
        regions.resize(info.mipLevels);
        uint64_t offset = 0;
        for (uint32_t level = 0; level < info.mipLevels; ++level) {
            VkBufferImageCopy& region = regions[level];
            region.bufferOffset = offset;
            region.imageSubresource = { aspect, level, 0, info.arrayLayers };
            region.imageExtent = { std::max<uint32_t>(1, info.extent.width >> level), std::max<uint32_t>(1, info.extent.height >> level),
                                   std::max<uint32_t>(1, info.extent.depth >> level) };
            offset += (uint64_t)region.imageExtent.width * region.imageExtent.height * region.imageExtent.depth * info.arrayLayers * texelBytes;
        }
        const vkutil::Context* owner = &context;
        after = [owner, own]() mutable { vkutil::destroyBuffer(*owner, own); };
    }
    change(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(commands, from, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)regions.size(), regions.data());
    change(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, finalLayout);
    ++_firstByCopy;
    _firstCopyBytes += total;
    const uint64_t ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count();
    uint64_t longest = _firstCopyNsMax.load();
    while (ns > longest && !_firstCopyNsMax.compare_exchange_weak(longest, ns)) {
    }
    return true;
}

VKTexture* VKTexture::syncCleared(const vkutil::Context& context, const Texture& texture, bool* deferred) {
    if (VKTexture* made = Backend::getGPUObject<VKTexture>(texture)) {
        if (made->hasImage()) {
            return made;
        }
        // an object with no image (syncStored's): the cleared one made below takes its place
    }
    const VkFormat format = evalFormat(texture.getTexelFormat());
    const bool isCube = texture.getType() == Texture::TEX_CUBE, isVolume = texture.getType() == Texture::TEX_3D;
    // (a block format can't be cleared: such a texture stays refused)
    if (format == VK_FORMAT_UNDEFINED || evalAspect(format) != VK_IMAGE_ASPECT_COLOR_BIT || texture.getTexelFormat().isCompressed()
        || (texture.getType() != Texture::TEX_2D && !isCube && !isVolume) || texture.getNumSamples() > 1) {
        return nullptr;
    }
    if (!(formatFeatures(context, format) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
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
        | (noTexelsTextureAttachmentUse(isCube, isVolume) ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    // A copy's bytes against this frame's allowance (live only: a tool's set-up is waited for outside any frame),
    // BEFORE anything is made: one that does not fit waits for a later frame. One over the refuse line is not held
    // back here: recordFirstContents refuses it for good.
    uint64_t copyBytes = 0;
    if (!noTexelsTextureAttachmentUse(isCube, isVolume)) {
        copyBytes = firstCopyBytes(info.extent.width, info.extent.height, info.extent.depth, info.mipLevels, info.arrayLayers, plainTexelBytes(format));
        if (copyBytes == 0 || copyBytes > FIRST_COPY_REFUSE_BYTES) {
            // no plain texel size, or over the refuse line: refused HERE, before an image is made for nothing
            // (the same two tests and counts as recordFirstContents, which such a texture now never reaches)
            if (copyBytes != 0) {
                ++_firstOverCap;
            }
            ++_firstRefused;
            return nullptr;
        }
        if (isLive()) {
            if (_firstCopyFrame != frameNumber()) {
                _firstCopyFrame = frameNumber();
                _firstCopyFrameBytes = 0;
            }
            if (!firstCopyFitsFrame(_firstCopyFrameBytes, copyBytes)) {
                ++_firstDeferred;
                if (deferred) {
                    *deferred = true;
                }
                return nullptr;
            }
        }
    }
    VmaAllocationCreateInfo allocationInfo {};
    allocationInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    VKTexture* made = new VKTexture(context);
    if (vkutil::createImageCounted(context.allocator, &info, &allocationInfo, &made->image, &made->allocation, nullptr) != VK_SUCCESS) {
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
    made->written.reset(made->layers);
    if (noTexelsTextureAttachmentUse(isCube, isVolume)) {
        // A flat one can be drawn into: nothing is written now. Its first contents are the clear on load of the first
        // pass that draws into it (VKBackend::beginRendering); until then its layout stays UNDEFINED, no layer is
        // written, and a shader that reads it gets the zeros stand-in. As every drawn-into image (sync), a shader's
        // view shows level 0 alone until generateMips has filled the others: passes write level 0 only.
        made->readsZeros = true;
        made->sampledMips = 1;
        Backend::setGPUObject(texture, made);
        return made;
    }
    // A cube or a 3D image here is only ever read and cannot be drawn into: zeros over every texel by one buffer copy
    const SetupWork work = beginSetup(context);
    std::function<void()> after;
    const bool recorded = recordFirstContents(context, work.commands, made->image, info, VK_IMAGE_ASPECT_COLOR_BIT, FirstFill(),
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, after);
    const bool ran = endSetup(context, work, WaitedFor::ClearedTexture);
    if (after) {
        if (work.waited) {
            after();
        } else {
            destroyLater(after);   // read when the frame runs: it goes with the trash once that frame is done
        }
    }
    if (!recorded || !ran) {
        delete made;
        return nullptr;
    }
    made->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    made->written.markAll();   // every texel of every level and layer came with the copy
    if (isLive()) {
        _firstCopyFrameBytes += copyBytes;
    }
    Backend::setGPUObject(texture, made);
    return made;
}


// ONE BODY ON EVERY PLATFORM (a marked exception to "added lines only" in this file; master plan entry 61, M7): the
// destructor's steps are dropImage's, which a panel's object on the Mac also runs when its source changes.
VKTexture::~VKTexture() {
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    if (panel) {
        panelObjectDied();   // its holds and the surfaces taken in are the next frame start's (VKExternalTexture.cpp)
    }
#endif
    dropImage();
}

// the image and its views go to the trash (a frame in flight may still read them); the object then has no image
void VKTexture::dropImage() {
    if (!hasImage()) {
        return;   // an object with no image (refused, or texels not arrived): nothing of the device's to let go
    }
    noteDeviceObjectDied();
    // through the trash (VKLive.h): at once when not live, at the next emptying in the client
    std::vector<VkImageView> views;
    for (VkImageView& view : _sampleViews) {
        if (view != VK_NULL_HANDLE) {
            views.push_back(view);
            view = VK_NULL_HANDLE;
        }
    }
    for (VkImageView view : _layerViews) {
        if (view != VK_NULL_HANDLE) {
            views.push_back(view);
        }
    }
    _layerViews.clear();
    const vkutil::Context* device = &context;
    const VkImage deadImage = image;
    const VmaAllocation deadAllocation = allocation;
    image = VK_NULL_HANDLE;
    allocation = VK_NULL_HANDLE;
    layout = VK_IMAGE_LAYOUT_UNDEFINED;
    written.reset(0);
    destroyLater([device, views, deadImage, deadAllocation] {
        for (VkImageView view : views) {
            vkDestroyImageView(device->device, view, nullptr);
        }
        if (deadImage != VK_NULL_HANDLE) {
            vkutil::destroyImageCounted(device->allocator, deadImage, deadAllocation);
        }
    });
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
        info.subresourceRange = { aspect, 0, 1, layer, 1 };   // level 0: the one level a pass draws into
        VkImageView view = VK_NULL_HANDLE;
        if (vkCreateImageView(context.device, &info, nullptr, &view) != VK_SUCCESS) {
            ++_layerViewsNotMade;   // never expected; null is handed back and the view is asked for again next time
            view = VK_NULL_HANDLE;
        }
        _layerViews[layer] = view;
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
        info.subresourceRange = { (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : aspect, 0,
                                  sampledMips ? sampledMips : mips, 0, count };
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

// one level range of every layer from one layout to another (generateMips walks the levels one by one)
static void changeLevelRange(VkCommandBuffer commands, VkImage image, uint32_t firstLevel, uint32_t levels, uint32_t layers,
                             VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, firstLevel, levels, 0, layers };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &barrier);
}

bool VKTexture::generateMips(VkCommandBuffer commands) {
    if (image == VK_NULL_HANDLE || mips < 2 || samples != VK_SAMPLE_COUNT_1_BIT || aspect != VK_IMAGE_ASPECT_COLOR_BIT || volume
        || layout == VK_IMAGE_LAYOUT_UNDEFINED) {
        return false;
    }
    // the device's answer for the format, asked once a format (formatFeatures); it still gates the copy at every call
    const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT
        | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((formatFeatures(context, format) & needed) != needed) {
        return false;
    }
    // level 0 (what was drawn) to read-from, the rest to written-to; their old texels are not kept
    toLayout(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    changeLevelRange(commands, image, 1, mips - 1, layers, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const int32_t w = (int32_t)extent.width, h = (int32_t)extent.height;
    for (uint32_t level = 1; level < mips; ++level) {
        VkImageBlit blit {};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, layers };
        blit.srcOffsets[1] = { std::max(1, w >> (level - 1)), std::max(1, h >> (level - 1)), 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, layers };
        blit.dstOffsets[1] = { std::max(1, w >> level), std::max(1, h >> level), 1 };
        vkCmdBlitImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                       VK_FILTER_LINEAR);
        changeLevelRange(commands, image, level, 1, layers, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;   // every level is, now
    toLayout(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (sampledMips != 0 && sampledMips != mips) {
        // the first fill: a shader's views were made over level 0 alone; they go to the trash (a frame in flight may
        // still read them) and the next draw that names the image gets views over every level. ONCE a texture: after
        // it sampledMips == mips, and a later call makes and trashes nothing (the count below then stands still)
        std::vector<VkImageView> views;
        for (VkImageView& view : _sampleViews) {
            if (view != VK_NULL_HANDLE) {
                views.push_back(view);
                view = VK_NULL_HANDLE;
            }
        }
        if (!views.empty()) {
            _storedStats.viewsMadeAgain += (uint32_t)views.size();
            noteDeviceObjectDied();   // a kept descriptor set may name one of them: the kept sets are dropped, as at any death
            const vkutil::Context* device = &context;
            destroyLater([device, views] {
                for (VkImageView view : views) {
                    vkDestroyImageView(device->device, view, nullptr);
                }
            });
        }
        sampledMips = mips;
    }
    return true;
}
