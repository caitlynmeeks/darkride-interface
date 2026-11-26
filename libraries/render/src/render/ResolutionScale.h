//
//  ResolutionScale.h
//  libraries/render/src/render
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The render scale (the main view's targets are the view's size times this number on each side) is held to a sane
//  range. One function says what a usable scale is, for every place that takes one: where the stored value is
//  loaded, where it is set, and where the render tasks size their targets.
//

#pragma once
#ifndef hifi_render_ResolutionScale_h
#define hifi_render_ResolutionScale_h

#include <cmath>

namespace render {

// The range a render scale may have. 0.1 is a tenth of the view's size on each side; 2.0 is four times the pixels,
// the most the mirrors allow themselves too.
constexpr float RESOLUTION_SCALE_MIN = 0.1f;
constexpr float RESOLUTION_SCALE_MAX = 2.0f;
constexpr float RESOLUTION_SCALE_DEFAULT = 1.0f;

// Whether scale is a finite number inside the range. (The comparisons are written so that a NaN fails them.)
inline bool isUsableResolutionScale(float scale) {
    return std::isfinite(scale) && scale >= RESOLUTION_SCALE_MIN && scale <= RESOLUTION_SCALE_MAX;
}

// scale when it is usable; otherwise fallback. Not a clamp: a number outside the range is not a scale somebody chose
// a little too large, so it is not rounded to the nearest edge.
inline float usableResolutionScale(float scale, float fallback = RESOLUTION_SCALE_DEFAULT) {
    return isUsableResolutionScale(scale) ? scale : fallback;
}

}

#endif // hifi_render_ResolutionScale_h
