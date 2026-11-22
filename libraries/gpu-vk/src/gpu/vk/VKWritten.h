//
//  VKWritten.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Which layers of an image hold contents this process wrote over their whole extent, and what the first use of a
//  layer that does not must do. THE RULE: no layer of an image is loaded by a pass, sampled, copied from or shown
//  before every texel of it was written. A layer becomes written by: the fill or the copy an image is made with, a
//  pass begun with a clear on load over the layer's whole extent, a copy or resolve whose destination is the whole
//  layer. Plain functions and one small class: no Vulkan call is made here (tests/gpu-vk WrittenTests).
//
#ifndef hifi_gpu_vk_VKWritten_h
#define hifi_gpu_vk_VKWritten_h

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace gpu { namespace vk {

// One mark per layer (an array's slice, a cube's face) at the level passes draw into (level 0). The other levels of
// a drawn-into image are shown to no shader until generateMips fills them (VKTexture::sampledMips).
// A new object has every layer unwritten; nothing copies marks from one object to another.
class WrittenLayers {
public:
    // an image just made, nothing written yet
    void reset(uint32_t layers) {
        _written.assign(layers, false);
        _unwritten = layers;
    }
    void mark(uint32_t layer) {
        if (layer < _written.size() && !_written[layer]) {
            _written[layer] = true;
            --_unwritten;
        }
    }
    void markAll() {
        _written.assign(_written.size(), true);
        _unwritten = 0;
    }
    bool written(uint32_t layer) const { return layer < _written.size() && _written[layer]; }
    // every layer of [first, first + count): what a view or a copy covering those layers needs
    bool written(uint32_t first, uint32_t count) const {
        if (count == 0 || (uint64_t)first + count > _written.size()) {
            return false;
        }
        if (_unwritten == 0) {
            return true;   // the usual case: one compare
        }
        for (uint32_t layer = first; layer < first + count; ++layer) {
            if (!_written[layer]) {
                return false;
            }
        }
        return true;
    }
    bool all() const { return _unwritten == 0 && !_written.empty(); }
    uint32_t layers() const { return (uint32_t)_written.size(); }

private:
    std::vector<bool> _written;
    uint32_t _unwritten { 0 };
};

// What a pass's begin does with one aspect of one attachment layer.
//   clearOnLoad   the aspect's load operation is a clear (else it is a load of what is there)
//   forced        the clear was not asked for by the batch: the backend's own, with its own constant
//   ownPassFirst  the pass's area does not cover the layer, so a clear on load in it would leave the rest unwritten:
//                 first a pass of its own over the WHOLE layer, clear on load of every aspect, nothing drawn; then
//                 the layer is written and the pass begins as for a written one
struct BeginChoice {
    bool clearOnLoad { false };
    bool forced { false };
    bool ownPassFirst { false };
};

// written: the layer's mark. named: the batch's clear names this aspect. areaCoversLayer: the pass's render area is
// the layer's whole extent.
inline BeginChoice beginChoice(bool written, bool named, bool areaCoversLayer) {
    BeginChoice choice;
    if (written) {
        choice.clearOnLoad = named;
    } else if (areaCoversLayer) {
        choice.clearOnLoad = true;
        choice.forced = !named;
    } else {
        choice.ownPassFirst = true;
        choice.clearOnLoad = named;
    }
    return choice;
}

// A copy or a resolve INTO a layer: when the layer is unwritten and the destination region is not all of it, the
// layer first gets a pass of its own with a clear on load over its whole extent.
inline bool copyNeedsClearFirst(bool written, bool regionCoversLayer) {
    return !written && !regionCoversLayer;
}

// How a WHOLE new image gets its first contents when it is made (a stand-in; a texture that has no stored texels).
// THE ONE PLACE the way is chosen, from the image's usage alone: an image that can be drawn into (colour or depth
// attachment use) by a pass's clear on load, a pass a level a layer; an image that cannot (3D, a cube made only to be
// read, their stand-ins) by ONE buffer copy command from UNDEFINED over every texel, the way a stored texture's texels
// arrive (zeros: from the shared zero source below, by regions; a stand-in's own texel: from a few bytes of its own).
// Never the copy on an attachment-usage image; never a clear command on any image.
enum class FirstWay { Pass, Copy };
inline FirstWay firstWayFor(bool attachmentUse) {
    return attachmentUse ? FirstWay::Pass : FirstWay::Copy;
}

// The two doors whole new images come through, and whether each makes its image one that can be drawn into. Their
// makers ask here (VKBackend::standInView, VKTexture::syncCleared), so the usage and the way cannot drift apart.
//   a stand-in: an image of depth or of several samples must be one that can be drawn into; every other shape
//   (flat, 1D, cube, 3D colour of one sample) is made for reading only
inline bool standInAttachmentUse(bool depth, bool multisampled) {
    return depth || multisampled;
}
//   a texture with no stored texels: a flat one may be a target the frame draws; a cube or a 3D one is only read
inline bool noTexelsTextureAttachmentUse(bool cube, bool volume) {
    return !cube && !volume;
}

// The texel bytes a first-contents copy writes: every level of every layer and depth slice. texelBytes is the format's
// size (not a block format).
inline uint64_t firstCopyBytes(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t layers, uint32_t texelBytes) {
    uint64_t total = 0;
    for (uint32_t level = 0; level < levels; ++level) {
        const uint64_t w = (width >> level) ? (width >> level) : 1, h = (height >> level) ? (height >> level) : 1;
        const uint64_t d = (depth >> level) ? (depth >> level) : 1;
        total += w * h * d * layers * texelBytes;
    }
    return total;
}

// A mark is set only from a write that was RECORDED. A pass whose attachment view could not be made (a null view,
// which Vulkan skips) writes nothing: no mark. True when the mark was set.
inline bool markWhenViewed(WrittenLayers& written, uint32_t layer, bool viewMade) {
    if (!viewMade) {
        return false;
    }
    written.mark(layer);
    return true;
}

// THE ZEROS A FIRST-CONTENTS COPY READS (performance + security, 11-21): ONE buffer of ZERO_SOURCE_BYTES, made once
// at the backend's start, zero-filled once, never written again, used only as a copy's SOURCE, freed at the backend's
// end. An all-zero image is written by regions that EACH read from offset 0 of it (Vulkan allows source ranges of one
// copy command to overlap each other: its rules forbid a location read by a source region AND written by a
// destination region, VUID-vkCmdCopyBufferToImage-pRegions-00173, and a location written by more than one
// destination region, -12483). No buffer an image; nothing filled inside a frame.
static const uint64_t ZERO_SOURCE_BYTES = 4ull * 1024 * 1024;
// an image with more texel bytes than this is not given zeros: refused, counted (never expected), the zeros stand-in
// answers
static const uint64_t FIRST_COPY_REFUSE_BYTES = 64ull * 1024 * 1024;
// first-contents copies recorded in one frame of the client: once a frame holds some, one that would take it past
// this waits for a later frame (the first of a frame always goes, whatever its size under the refuse line)
static const uint64_t FIRST_COPY_BYTES_A_FRAME = 16ull * 1024 * 1024;
inline bool firstCopyFitsFrame(uint64_t frameBytesSoFar, uint64_t bytes) {
    return frameBytesSoFar == 0 || frameBytesSoFar + bytes <= FIRST_COPY_BYTES_A_FRAME;
}

// One region of a first-contents copy from the zero source: rows [y, y + height) of depth slices [z, z + depth) of
// layers [firstLayer, firstLayer + layerCount) of a level, every column. It reads 'bytes' from offset 0.
struct FirstCopyRegion {
    uint32_t level { 0 }, firstLayer { 0 }, layerCount { 1 };
    uint32_t y { 0 }, z { 0 };
    uint32_t width { 1 }, height { 1 }, depth { 1 };
    uint64_t bytes { 0 };
};

// THE CUT: the regions that together write every texel of the image EXACTLY ONCE, each reading no more than
// sourceBytes. A level whose slices fit is cut into runs of whole slices (depth ranges of a 3D level, layer ranges of
// an array or cube); a slice that does not fit is cut into runs of whole rows. False (and no regions) when one row
// does not fit, or a size is 0. Every region's bytes are checked HERE against sourceBytes: the copy is recorded from
// this list alone.
inline bool firstCopyRegions(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t layers, uint32_t texelBytes,
                             uint64_t sourceBytes, std::vector<FirstCopyRegion>& regions) {
    regions.clear();
    if (width == 0 || height == 0 || depth == 0 || levels == 0 || layers == 0 || texelBytes == 0) {
        return false;
    }
    const auto push = [&](uint32_t level, uint32_t firstLayer, uint32_t layerCount, uint32_t y, uint32_t z, uint32_t w, uint32_t h, uint32_t d) {
        FirstCopyRegion region;
        region.level = level;
        region.firstLayer = firstLayer;
        region.layerCount = layerCount;
        region.y = y;
        region.z = z;
        region.width = w;
        region.height = h;
        region.depth = d;
        region.bytes = (uint64_t)w * h * d * layerCount * texelBytes;
        regions.push_back(region);
        return region.bytes != 0 && region.bytes <= sourceBytes;
    };
    bool fits = true;
    for (uint32_t level = 0; level < levels && fits; ++level) {
        const uint32_t w = (width >> level) ? (width >> level) : 1, h = (height >> level) ? (height >> level) : 1;
        const uint32_t d = (depth >> level) ? (depth >> level) : 1;
        const uint64_t rowBytes = (uint64_t)w * texelBytes, sliceBytes = rowBytes * h;
        if (rowBytes > sourceBytes) {
            fits = false;
        } else if (sliceBytes <= sourceBytes) {
            const uint64_t slices = sourceBytes / sliceBytes;   // whole slices a region, 1 or more
            if (d > 1) {
                for (uint32_t layer = 0; layer < layers && fits; ++layer) {
                    for (uint32_t z = 0; z < d && fits; ) {
                        const uint32_t run = (uint32_t)(slices < (uint64_t)(d - z) ? slices : (uint64_t)(d - z));
                        fits = push(level, layer, 1, 0, z, w, h, run);
                        z += run;
                    }
                }
            } else {
                for (uint32_t layer = 0; layer < layers && fits; ) {
                    const uint32_t run = (uint32_t)(slices < (uint64_t)(layers - layer) ? slices : (uint64_t)(layers - layer));
                    fits = push(level, layer, run, 0, 0, w, h, 1);
                    layer += run;
                }
            }
        } else {
            const uint64_t rows = sourceBytes / rowBytes;       // whole rows a region, 1 or more
            for (uint32_t layer = 0; layer < layers && fits; ++layer) {
                for (uint32_t z = 0; z < d && fits; ++z) {
                    for (uint32_t y = 0; y < h && fits; ) {
                        const uint32_t run = (uint32_t)(rows < (uint64_t)(h - y) ? rows : (uint64_t)(h - y));
                        fits = push(level, layer, 1, y, z, w, run, 1);
                        y += run;
                    }
                }
            }
        }
    }
    if (!fits) {
        regions.clear();
    }
    return fits;
}

// a region [x0, x1) x [y0, y1), in either order of its corners, against a layer of width x height
inline bool regionCoversLayer(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t width, uint32_t height) {
    const int32_t left = x0 < x1 ? x0 : x1, right = x0 < x1 ? x1 : x0;
    const int32_t bottom = y0 < y1 ? y0 : y1, top = y0 < y1 ? y1 : y0;
    return left <= 0 && bottom <= 0 && right >= (int32_t)width && top >= (int32_t)height;
}

// Which of the lights' two shadow atlases a framebuffer draws to, from the name render-utils makes it with
// (RenderLocalShadowTask.cpp: "Local shadow atlas", the one the lighting reads, and "Local shadow static atlas", its
// twin that holds the things that do not move). Asked ONCE for each framebuffer object, where the backend first meets
// it (VKBackend::atlasOf keeps the answer by the object, KeptByObject below); never at a pass's begin. For counting only: nothing is
// drawn differently for the answer. tests/gpu-vk reads the two names out of render-utils' source.
enum class ShadowAtlas : uint8_t { None, Working, Static };
inline ShadowAtlas shadowAtlasOf(const std::string& framebufferName) {
    return framebufferName == "Local shadow atlas" ? ShadowAtlas::Working
        : framebufferName == "Local shadow static atlas" ? ShadowAtlas::Static : ShadowAtlas::None;
}

// A small value kept FOR an object, by the object's address, in the keeper's own memory: nothing is put on the object
// (a gpu object's backend place is shared with the OpenGL backend, which reads it by a plain cast: security, 11-22).
// The address alone is not trusted: an entry also holds a weak reference, and an ask answers from the entry only when
// its reference and the asker's share one owner (no count is touched by that compare). Another object at a dead
// one's address gets its own value. At 'most' entries the dead ones are dropped; still full = the value is made at
// each ask and not kept (never expected), and the table is not walked again for the dead until 'most' more such asks
// have come (security, 11-22: a full table must not be walked at every pass begin). An empty pointer is answered with
// a default value: nothing is made or kept for it. One thread's only.
template <typename T, typename V> class KeptByObject {
public:
    explicit KeptByObject(size_t most) : _most(most) {}
    template <typename Make> V get(const std::shared_ptr<T>& object, Make&& make) {
        if (!object) {
            return V();
        }
        const auto found = _kept.find(object.get());
        if (found != _kept.end()) {
            if (!found->second.first.owner_before(object) && !object.owner_before(found->second.first)) {
                return found->second.second;
            }
            ++made;
            found->second = { std::weak_ptr<T>(object), make(*object) };
            return found->second.second;
        }
        if (_kept.size() >= _most) {
            if (_asksUntilWalk > 0) {
                --_asksUntilWalk;
                ++notKept;
                return make(*object);
            }
            ++walks;
            for (auto entry = _kept.begin(); entry != _kept.end();) {
                entry = entry->second.first.expired() ? _kept.erase(entry) : std::next(entry);
            }
            if (_kept.size() >= _most) {
                _asksUntilWalk = _most;
                ++notKept;
                return make(*object);
            }
        }
        ++made;
        return _kept.emplace(object.get(), std::make_pair(std::weak_ptr<T>(object), make(*object))).first->second.second;
    }
    size_t size() const { return _kept.size(); }
    uint64_t made { 0 };      // values made and kept (an allocation each, unless an entry was written again)
    uint64_t notKept { 0 };   // asks answered without keeping: the table was full of living objects (never expected)
    uint64_t walks { 0 };     // walks of the whole table for its dead entries

private:
    const size_t _most;
    size_t _asksUntilWalk { 0 };   // after a walk that freed nothing: unkept asks still to answer before the next walk
    std::unordered_map<const T*, std::pair<std::weak_ptr<T>, V>> _kept;
};

// A count that is also wanted as 'the most in one frame': add() at each event, newFrame() where a new frame's
// recording begins. (A frame recorded in several command buffers is one frame: only a NEW frame begins the count.)
struct CountWithMostAFrame {
    uint64_t total { 0 };
    uint32_t inFrame { 0 }, mostAFrame { 0 };
    void add() {
        ++total;
        if (++inFrame > mostAFrame) {
            mostAFrame = inFrame;
        }
    }
    void newFrame() { inFrame = 0; }
};

// Lines that may be said only so many times in a process (a world that keeps causing them cannot fill a log; the
// count beside them goes on): true for the first 'most' asks.
struct SaidAtMost {
    uint32_t said { 0 };
    bool again(uint32_t most) {
        if (said >= most) {
            return false;
        }
        ++said;
        return true;
    }
};

// A blit of DEPTH between two depth-only framebuffers (Batch::blit): which way it is carried out, from plain values.
//   Resolve   the source has several samples a texel: a pass over the source that names the destination as its
//             resolve image (sample 0). Whole image to whole image: the two extents must be equal.
//   Copy      the source has one sample (a light's shadow tile starts as a copy of its static tile, #262): an exact
//             image copy of the depth aspect over the rectangle. A copy cannot scale or turn over: the two
//             rectangles are the same size, not empty, their corners in order, each inside its own image.
//   Refused   everything else: not carried out, counted, said. In both ways the destination has one sample, the two
//             formats are the same and have a depth aspect. A ONE-SAMPLE copy of a format that also has STENCIL is
//             refused: the copy writes depth alone (as OpenGL's depth blit), and a layer written in one of its two
//             aspects cannot be marked written (the engine's shadow maps are depth alone).
enum class DepthBlitWay { Resolve, Copy, Refused };
struct DepthBlitSide {
    uint32_t samples { 1 };
    uint32_t width { 0 }, height { 0 };
    // the blit's rectangle on this side: [x0, x1) x [y0, y1)
    int32_t x0 { 0 }, y0 { 0 }, x1 { 0 }, y1 { 0 };
};
inline bool rectInside(const DepthBlitSide& side) {
    return side.x0 >= 0 && side.y0 >= 0 && side.x0 < side.x1 && side.y0 < side.y1
        && (int64_t)side.x1 <= (int64_t)side.width && (int64_t)side.y1 <= (int64_t)side.height;
}
inline DepthBlitWay depthBlitWay(const DepthBlitSide& source, const DepthBlitSide& destination, bool sameFormat, bool hasDepth,
                                 bool hasStencil) {
    if (!sameFormat || !hasDepth || destination.samples != 1 || source.samples == 0) {
        return DepthBlitWay::Refused;
    }
    if (source.samples != 1) {
        return (source.width == destination.width && source.height == destination.height) ? DepthBlitWay::Resolve : DepthBlitWay::Refused;
    }
    if (hasStencil || !rectInside(source) || !rectInside(destination)) {
        return DepthBlitWay::Refused;
    }
    const bool sameSize = (int64_t)source.x1 - source.x0 == (int64_t)destination.x1 - destination.x0
        && (int64_t)source.y1 - source.y0 == (int64_t)destination.y1 - destination.y0;
    return sameSize ? DepthBlitWay::Copy : DepthBlitWay::Refused;
}

} }

#endif // hifi_gpu_vk_VKWritten_h
