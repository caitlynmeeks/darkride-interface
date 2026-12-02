//
//  VKPanelLevels.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-12-01.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The regions of the blit that makes one lower level (mip level) of a panel's picture from the level above
//  (VKExternalTexture.cpp, recordPanelCopy). Plain arithmetic: no Vulkan call, so it is tested alone
//  (tests/gpu-vk PanelLevelsTests).
//
//  WHY IT IS NOT "THE WHOLE LEVEL TO THE WHOLE LEVEL". A level is the level above halved and rounded DOWN, so a
//  level above of an odd size is not twice the size of the one made from it (409 -> 204: 2.005 times). A linear blit
//  of whole to whole then reads between two texels at one edge (their average), and drifts across the level until it
//  reads at a texel's centre (one texel alone, every other one skipped): a fine even pattern on a page fades to white
//  or black across the page's width when the page is seen small. So the region READ is exactly twice the region
//  written on each axis: every texel written is the plain average of its own two by two texels above, with no drift.
//  The price: where the level above is odd, its last column (or row) is left out of the level below: one texel a
//  level, at the far edge. An axis that has reached one texel stays one to one.
//
#ifndef hifi_gpu_vk_VKPanelLevels_h
#define hifi_gpu_vk_VKPanelLevels_h

#include <algorithm>
#include <cstdint>

namespace gpu { namespace vk {

struct PanelLevelRegions {
    int32_t readWidth { 1 }, readHeight { 1 };         // of level - 1, from its first texel
    int32_t writtenWidth { 1 }, writtenHeight { 1 };   // of `level`: the whole level
};

// One axis: `size` is the picture's (level 0), `level` the one being made (1 or more). read = min(twice written, the
// level above), which is the level above itself only where that is one texel.
inline void panelLevelAxis(uint32_t size, uint32_t level, int32_t& read, int32_t& written) {
    const uint32_t shiftAbove = std::min<uint32_t>(level == 0 ? 0 : level - 1, 31);
    const uint32_t shift = std::min<uint32_t>(level, 31);
    const uint32_t above = std::max<uint32_t>(1, size >> shiftAbove);
    const uint32_t made = std::max<uint32_t>(1, size >> shift);
    written = (int32_t)made;
    read = (int32_t)std::min<uint32_t>(above, made * 2);
}

inline PanelLevelRegions panelLevelRegions(uint32_t width, uint32_t height, uint32_t level) {
    PanelLevelRegions regions;
    panelLevelAxis(width, level, regions.readWidth, regions.writtenWidth);
    panelLevelAxis(height, level, regions.readHeight, regions.writtenHeight);
    return regions;
}

} }   // namespace gpu::vk

#endif // hifi_gpu_vk_VKPanelLevels_h
