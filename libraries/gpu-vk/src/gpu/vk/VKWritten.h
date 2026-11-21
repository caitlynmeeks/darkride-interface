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
// read, their stand-ins) by ONE buffer copy from UNDEFINED over every texel, the way a stored texture's texels arrive.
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

// The bytes a first-contents copy reads: every level of every layer and depth slice, one after the other, in a buffer
// of its own (never shared with an upload's). texelBytes is the format's size (not a block format).
inline uint64_t firstCopyBytes(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t layers, uint32_t texelBytes) {
    uint64_t total = 0;
    for (uint32_t level = 0; level < levels; ++level) {
        const uint64_t w = (width >> level) ? (width >> level) : 1, h = (height >> level) ? (height >> level) : 1;
        const uint64_t d = (depth >> level) ? (depth >> level) : 1;
        total += w * h * d * layers * texelBytes;
    }
    return total;
}

// a region [x0, x1) x [y0, y1), in either order of its corners, against a layer of width x height
inline bool regionCoversLayer(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t width, uint32_t height) {
    const int32_t left = x0 < x1 ? x0 : x1, right = x0 < x1 ? x1 : x0;
    const int32_t bottom = y0 < y1 ? y0 : y1, top = y0 < y1 ? y1 : y0;
    return left <= 0 && bottom <= 0 && right >= (int32_t)width && top >= (int32_t)height;
}

} }

#endif // hifi_gpu_vk_VKWritten_h
