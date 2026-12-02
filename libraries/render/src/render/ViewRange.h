//
//  ViewRange.h
//  libraries/render/src/render
//
//  Created by rendering (Darkride) on 2026-12-02.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The desktop view's field of view, near clip and far clip (draw distance) are held to the ranges the Settings
//  panel offers. One test per value says what a usable one is, for every place that takes one: where the stored
//  value is loaded and where it is set. As with the render scale (ResolutionScale.h), a value outside its range is
//  not rounded to the nearest edge: it is not a number somebody chose a little too large, so the caller's fallback
//  (the default, or the value it holds) is used instead.
//

#pragma once
#ifndef hifi_render_ViewRange_h
#define hifi_render_ViewRange_h

#include <cmath>

namespace render {

// Degrees, the Settings panel's slider (the default is 120).
constexpr float FIELD_OF_VIEW_MIN = 30.0f;
constexpr float FIELD_OF_VIEW_MAX = 150.0f;

// Metres, the range the near clip's setter has always kept (the default is 0.08).
constexpr float NEAR_CLIP_MIN = 0.01f;
constexpr float NEAR_CLIP_MAX = 5.0f;

// Metres, the Settings panel's "Draw distance" (the default is 16384). The least far clip is above the greatest
// near clip, so any usable pair makes a projection.
constexpr float FAR_CLIP_MIN = 10.0f;
constexpr float FAR_CLIP_MAX = 100000.0f;

// Whether value is a finite number from low to high. (The comparisons are written so that a NaN fails them.)
inline bool isInViewRange(float value, float low, float high) {
    return std::isfinite(value) && value >= low && value <= high;
}

inline bool isUsableFieldOfView(float degrees) {
    return isInViewRange(degrees, FIELD_OF_VIEW_MIN, FIELD_OF_VIEW_MAX);
}

inline bool isUsableNearClip(float metres) {
    return isInViewRange(metres, NEAR_CLIP_MIN, NEAR_CLIP_MAX);
}

inline bool isUsableFarClip(float metres) {
    return isInViewRange(metres, FAR_CLIP_MIN, FAR_CLIP_MAX);
}

// The value when it is usable; otherwise fallback.
inline float usableFieldOfView(float degrees, float fallback) {
    return isUsableFieldOfView(degrees) ? degrees : fallback;
}

inline float usableNearClip(float metres, float fallback) {
    return isUsableNearClip(metres) ? metres : fallback;
}

inline float usableFarClip(float metres, float fallback) {
    return isUsableFarClip(metres) ? metres : fallback;
}

}

#endif // hifi_render_ViewRange_h
