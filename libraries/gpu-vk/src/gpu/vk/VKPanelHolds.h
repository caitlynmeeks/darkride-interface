//
//  VKPanelHolds.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The Vulkan backend's book of a panel's shared pictures (master plan entry 61; shared/SharedSurfaceSource.h has the
//  rules both sides keep): which pictures the 3D view holds, of which source, until which frame, and whether a draw may
//  read the copy the backend made. Plain C++ and one small class: no Vulkan call, no Mac call and no clock in here, so
//  each rule is tested alone (tests/gpu-vk PanelHoldsTests). The Vulkan work is VKExternalTexture.cpp's.
//
#ifndef hifi_gpu_vk_VKPanelHolds_h
#define hifi_gpu_vk_VKPanelHolds_h

#include <array>
#include <cstdint>
#include <memory>

#include <shared/SharedSurfaceSource.h>

namespace gpu { namespace vk {

// MAY A DRAW READ A PANEL'S COPY? Only when the copy holds a whole picture AND that picture came from the source the
// texture names at this moment. `pictureStamp` is the texture's stamp that came with the source the picture was taken
// from; `stampNow` is the texture's stamp read by this bind. Three cases:
//   - no whole picture yet (a new panel, a new size whose copy was not recorded)        -> no
//   - a picture of the source named now                                                -> yes
//   - the stamp moved since (the name was cleared, or the texture names another source) -> no
// "No" draws the see-through stand-in: never the last picture of a source the texture no longer names.
inline bool panelPictureMayBeRead(bool pictureWhole, uint32_t pictureStamp, uint32_t stampNow) {
    return pictureWhole && pictureStamp == stampNow;
}

// THE FRAME'S ALLOWANCE OF COPIES, all panels together (the master plan's F1). Asked BEFORE a picture is taken: with
// no room left the source is not asked, so a picture that is not copied this frame stays with its source and nothing
// of it is held. THE 3D VIEW'S THREAD ONLY.
class PanelCopyAllowance {
public:
    explicit PanelCopyAllowance(uint32_t copiesAFrame) : _copiesAFrame(copiesAFrame) {}
    void beginFrame() { _used = 0; }
    bool room() const { return _used < _copiesAFrame; }
    void used() { ++_used; }
    uint32_t usedThisFrame() const { return _used; }

private:
    const uint32_t _copiesAFrame;
    uint32_t _used { 0 };
};

// The holds one panel's texture has out. THE 3D VIEW'S THREAD ONLY.
// - A FIXED number of places: a hold that could not be given back (the source answered busy) stays in its place and
//   is asked again at the next frame's start; nothing is allocated for it and nothing grows. No picture is taken
//   when no place is free.
// - Each place keeps its OWN pointer to the source its hold came from, until that hold has been given back with a
//   "done" answer: a hold goes back to the SAME source, also after the texture names another one or none, and the
//   source outlives every hold of it that is out.
// - A hold is given back only once the frame that read its picture is KNOWN finished on the GPU.
class PanelHolds {
public:
    // A source has at most four surfaces; a place stays taken for the frames its copy is in flight, plus any frames
    // a give-back was answered busy, plus the same for a source the texture named before.
    static const uint32_t PLACES = 8;

    enum class Took {
        Picture,   // `hold` and `ioSurface` are set and a place keeps the hold
        Nothing,   // the source has no new picture
        Busy,      // the source's lock was busy this instant: skipped for this frame (counted)
        NoRoom     // every place is taken: the source was NOT asked (counted)
    };

    struct Counts {
        uint64_t pictures { 0 };
        uint64_t takesBusy { 0 };
        uint64_t noRoom { 0 };
        uint64_t givenBack { 0 };
        uint64_t giveBacksBusy { 0 };
        uint64_t mostFramesOut { 0 };   // the most frames between a take and its done give-back
    };

    PanelHolds() = default;
    PanelHolds(const PanelHolds&) = delete;
    PanelHolds& operator=(const PanelHolds&) = delete;

    // The newest picture of `source`, to be read by a copy recorded in frame `frame`. A null source answers Nothing.
    Took take(const std::shared_ptr<SharedSurfaceSource>& source, uint64_t frame, uint32_t& hold, void*& ioSurface) {
        if (!source) {
            return Took::Nothing;
        }
        Place* place = nullptr;
        for (Place& candidate : _places) {
            if (!candidate.source) {
                place = &candidate;
                break;
            }
        }
        if (!place) {
            ++_counts.noRoom;
            return Took::NoRoom;
        }
        uint32_t taken = 0;
        void* surface = nullptr;
        switch (source->tryTake(taken, surface)) {
            case SharedSurfaceSource::Take::Picture:
                break;
            case SharedSurfaceSource::Take::Busy:
                ++_counts.takesBusy;
                return Took::Busy;
            default:
                return Took::Nothing;
        }
        place->source = source;
        place->hold = taken;
        place->frame = frame;
        ++_out;
        ++_counts.pictures;
        hold = taken;
        ioSurface = surface;
        return Took::Picture;
    }

    // Every hold whose frame is at or under `finishedFrame` goes back to its own source. A busy answer leaves the
    // hold in its place for the next call. Returns how many are still out.
    // The place's pointer is let go here, after the give-back: it may be the source's last, and the source is then
    // closed and holds no surface (the producer closes before it lets its own pointer go; this side had no other
    // hold of it out, or the place of that hold would still keep a pointer).
    // `nowFrame` is the frame being begun: only for the count of how long holds are out.
    uint32_t giveBackFinished(uint64_t finishedFrame, uint64_t nowFrame = 0) {
        if (_out == 0) {
            return 0;
        }
        for (Place& place : _places) {
            if (!place.source || place.frame > finishedFrame) {
                continue;
            }
            if (place.source->giveBack(place.hold)) {
                place.source.reset();
                --_out;
                ++_counts.givenBack;
                if (nowFrame > place.frame && nowFrame - place.frame > _counts.mostFramesOut) {
                    _counts.mostFramesOut = nowFrame - place.frame;
                }
            } else {
                ++_counts.giveBacksBusy;
            }
        }
        return _out;
    }

    uint32_t out() const { return _out; }
    const Counts& counts() const { return _counts; }

private:
    struct Place {
        std::shared_ptr<SharedSurfaceSource> source;   // null = free
        uint32_t hold { 0 };
        uint64_t frame { 0 };
    };
    std::array<Place, PLACES> _places;
    uint32_t _out { 0 };
    Counts _counts;
};

} }

#endif
