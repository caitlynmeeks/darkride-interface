//
//  MouseTravelSpreader.cpp
//  input-plugins/src/input-plugins
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MouseTravelSpreader.h"

#include <algorithm>
#include <cmath>

void MouseTravelSpreader::start() {
    _owed = 0.0f;
    _pixelSum = 0.0f;
    _countSum = 0.0f;
    _sinceCounts = COUNTS_STOPPED_SECONDS;
    _largestCatchUp = 0.0f;
}

float MouseTravelSpreader::step(float pixels, int counts, float seconds) {
    // a frame's time is never negative, and a stall longer than a second counts as one second
    seconds = std::min(std::max(seconds, 0.0f), 1.0f);

    if (counts != 0) {
        _sinceCounts = 0.0f;
    } else {
        _sinceCounts += seconds;
    }

    // the ratio: pixels per count over about the last RATIO_TIME_CONSTANT_SECONDS. It follows pointer acceleration as
    // the hand's speed changes; learned once the window holds at least a point and a count.
    const float keep = std::exp(-seconds / RATIO_TIME_CONSTANT_SECONDS);
    _pixelSum = _pixelSum * keep + std::fabs(pixels);
    _countSum = _countSum * keep + std::fabs((float)counts);
    if (_pixelSum >= 1.0f && _countSum >= 1.0f) {
        _ratio = _pixelSum / _countSum;
    }

    if (_ratio <= 0.0f || _sinceCounts >= COUNTS_STOPPED_SECONDS) {
        // no counts: the cursor's travel as it comes, to the bit; what is owed stays owed
        return pixels;
    }

    // the counts say when; the bound keeps the travel handed on within a point of the cursor's. A cursor jump (more
    // than a point with no counts behind it) is handed on in the same frame, less the point.
    _owed += pixels;
    float spread = (float)counts * _ratio;
    // a gentle pull toward the cursor (proportional feedback): without it the output drifts until it sits on the bound,
    // a point behind the cursor (~30 ms late on a slow glide); with it the bound is almost never reached
    spread += PULL_TOWARD_CURSOR * std::fabs(spread) * std::min(std::max(_owed, -1.0f), 1.0f);
    float handedOn = spread;
    if (_owed - spread > _maxLeadOrLag) {
        handedOn = _owed - _maxLeadOrLag;
    } else if (_owed - spread < -_maxLeadOrLag) {
        handedOn = _owed + _maxLeadOrLag;
    }
    _largestCatchUp = std::max(_largestCatchUp, std::fabs(handedOn - spread));
    _owed -= handedOn;
    return handedOn;
}
