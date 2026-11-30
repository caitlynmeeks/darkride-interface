//
//  MouseTravelSpreader.h
//  input-plugins/src/input-plugins
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MouseTravelSpreader_h
#define hifi_MouseTravelSpreader_h

// Spreads the cursor's travel along one axis smoothly in time, with the mouse's raw counts as the clock.
//
// Windows moves the cursor in whole pixels, and on a slow glide a pixel comes only every ~33 ms, so a look that follows
// the pixels turns in steps. The mouse's raw counts come at the mouse's report rate. The cursor's pixels still decide
// how far the look turns, so the pointer speed and acceleration feel as they always have; the counts, times a running
// ratio of pixels per count, decide when. The travel handed on never strays more than one point from the cursor's.
//
// No counts (none at all, or none for COUNTS_STOPPED_SECONDS): the cursor's travel is handed on as it comes, exactly.
// What is owed when a glide ends (less than a point) is carried, not paid: at the end of a glide the counts run a little
// ahead of the pixels, and paying it would turn the look back.
//
// Pure arithmetic, one per axis, called once a frame. No platform code.
class MouseTravelSpreader {
public:
    static constexpr float RATIO_TIME_CONSTANT_SECONDS = 0.2f;   // the running ratio's memory (exponential)
    static constexpr float MAX_LEAD_OR_LAG = 1.0f;               // points: how far the output may stray from the cursor
    static constexpr float COUNTS_STOPPED_SECONDS = 0.1f;        // this long with no counts: the cursor's travel as it comes
    static constexpr float PULL_TOWARD_CURSOR = 0.25f;           // per point owed, the counts' travel is up to 25% more or less

    // maxLeadOrLag other than MAX_LEAD_OR_LAG is for tests only (a control with the bound taken away).
    explicit MouseTravelSpreader(float maxLeadOrLag = MAX_LEAD_OR_LAG) : _maxLeadOrLag(maxLeadOrLag) {}

    // A new hold of the button: what is owed, the ratio's sums and the hold's numbers start over. The ratio itself is
    // kept (the pointer settings rarely change) until the hold has relearned it.
    void start();

    // One frame. `pixels`: the cursor's travel since the last frame (points, with any fraction); `counts`: the raw
    // counts since the last frame (0 when none came); `seconds`: the frame's time. Returns the travel to hand on.
    float step(float pixels, int counts, float seconds);

    // The hold's numbers, for the log at its end.
    float largestCatchUp() const { return _largestCatchUp; }   // the largest correction the bound made in one frame
    float owed() const { return _owed; }                       // the cursor's travel not handed on (negative: ahead)
    float ratio() const { return _ratio; }                     // points per count; 0 = not learned yet

private:
    const float _maxLeadOrLag;
    float _owed { 0.0f };
    float _pixelSum { 0.0f };
    float _countSum { 0.0f };
    float _ratio { 0.0f };
    float _sinceCounts { COUNTS_STOPPED_SECONDS };
    float _largestCatchUp { 0.0f };
};

#endif // hifi_MouseTravelSpreader_h
