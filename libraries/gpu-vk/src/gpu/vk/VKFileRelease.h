//
//  VKFileRelease.h
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-12-04.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Letting the texture cache's open files go while Vulkan draws. A stored texture's bytes are read straight from
//  its cache file; the gpu library keeps every file it opened on a list until someone asks it to let them go
//  (gpu::Texture::KtxStorage::releaseOpenKtxFiles). OpenGL's transfer thread asks after each batch. This is the
//  Vulkan backend's asker: one small thread of its own.
//
//  The rules:
//   - THE THREAD LIVES WHILE A VULKAN BACKEND DOES: armFileRelease(this) in the backend's constructor starts it,
//     stopFileRelease(this) is the first thing the backend's end does. A run that draws with OpenGL never has it.
//     Nothing on the present thread ever starts it. THE ARMED BACKENDS ARE KEPT BY ADDRESS: the thread ends when
//     the LAST armed one stops; a stop by a backend that never armed (the one with no device) changes nothing.
//   - THE PRESENT THREAD'S WHOLE PART IS A StoredMakeScope around a stored make's read of its bytes: three steps
//     on two counts (one add; one up, one down). No lock, no wake, no clock. EVERY make of a stored image is
//     counted, whether its bytes sit in a cache file or in memory.
//   - THE FILES ARE LET GO ON THE THREAD, never on the present thread. The thread looks every
//     FILE_RELEASE_WAKE_MS and lets them go:
//       when no stored make happened for FILE_RELEASE_QUIET_MS: AT EVERY LOOK, also with nothing made since the
//       last time (the loader opens cache files too, for pictures a world loads and never draws; with nothing on
//       the list a letting-go is one swap of an empty list);
//       or at once when FILE_RELEASE_MAKES_CEILING makes happened since the last time, quiet or not (a long
//       burst never holds more than about that many files);
//       or when FILE_RELEASE_QUIET_MS passed since the last letting-go, WHATEVER THE MAKES DID (a world that
//       makes one picture every second or so is never quiet and far from the ceiling, while the loader goes on
//       opening files): so there is at least one letting-go in every FILE_RELEASE_QUIET_MS + one look.
//   - NEVER WHILE A STORED MAKE IS UNDER WAY: the thread reads the scope's count first; raised means not now, and
//     it looks again after FILE_RELEASE_HELD_WAKE_MS, at most FILE_RELEASE_HELD_LOOKS times in a row before it
//     falls back to its plain looks. A make that begins in the gap between that read and the letting-go is not
//     stopped by it: then the make's view can be a file's last holder, and that file's unmap and close run ON THE
//     PRESENT THREAD when the make drops the view (one file for each make that begins while a letting-go runs).
//   - THE HOLD-BACK ENDS: a due letting-go that has been held back for FILE_RELEASE_HELD_MAX_MS goes anyway, with
//     a make under way (makes that overlap without a gap must not keep the files open for good). That one is
//     FORCED: counted apart and said in its log line. The make under way pays as in the gap above.
//   - LETTING GO IS ALL OR NOTHING (the list is the gpu library's): a file let go between two levels of one
//     picture is opened again by whoever reads it next; for a make that is the present thread, once a make (the
//     re-open puts the file back on the list). Waiting for the quiet keeps that rare.
//   - THE THREAD RUNS AT NORMAL PRIORITY: it works for well under a millisecond every few seconds, but it holds
//     locks a make takes (the list's, and each file's around its unmap and close), so what a ride would pay is
//     how long it holds them, not how much it runs.
//   - THE STOP wakes the thread and WAITS for it, before anything of the device goes; the thread is never left
//     running past the backend. The thread holds no texture, no view and nothing of the device: there is nothing
//     of its own to let go at the stop. A make after the stop only moves the counts.
//   - A letting-go that follows makes, and every forced one, says one log line, from the thread (how long it
//     took, how many so far, the makes so far, the forced so far). The quiet's repeats say nothing.
//
//  The deciding (FileReleaseWatch) is plain numbers: no clock, no lock, no thread (tests/gpu-vk FileReleaseTests).
//  INCLUDE THIS FROM .cpp FILES ONLY (VKTexture.cpp, VKBackendDraw.cpp, VKFileRelease.cpp).
//
#ifndef hifi_gpu_vk_VKFileRelease_h
#define hifi_gpu_vk_VKFileRelease_h

#include <cstdint>

namespace gpu { namespace vk {

// no stored make for this long: the open files are let go, at every look
static const uint64_t FILE_RELEASE_QUIET_MS = 2000;
// this many stored makes since the last time: they are let go at the thread's next look, quiet or not
static const uint64_t FILE_RELEASE_MAKES_CEILING = 128;
// how often the thread looks
static const uint64_t FILE_RELEASE_WAKE_MS = 500;
// held back by a make under way: it looks again this soon, this many times in a row at most
static const uint64_t FILE_RELEASE_HELD_WAKE_MS = 5;
static const uint32_t FILE_RELEASE_HELD_LOOKS = 40;
// a due letting-go held back this long goes anyway (forced)
static const uint64_t FILE_RELEASE_HELD_MAX_MS = 2000;

// The thread's deciding, one look at a time. `makes` is the count of stored makes so far (it only rises); `nowMs`
// is the thread's own clock. A clock that reads earlier than a kept time is "no time passed" since it.
struct FileReleaseWatch {
    uint64_t seenMakes { 0 };        // the count at the last look
    uint64_t releasedAtMakes { 0 };  // the count at the last letting-go
    uint64_t lastChangeMs { 0 };     // the look at which the count last moved
    uint64_t releasedAtMs { 0 };     // the last letting-go (before the first one: the first look)
    uint64_t heldSinceMs { 0 };      // the look at which this due letting-go was first held back
    bool began { false };            // the first look has been
    bool held { false };             // a due letting-go is being held back

    // Is a letting-go due at this look? It stays due, look after look, until released() (or, for the quiet,
    // until a make).
    bool due(uint64_t makes, uint64_t nowMs) {
        if (!began) {
            releasedAtMs = nowMs;
        }
        if (!began || makes != seenMakes) {
            began = true;
            seenMakes = makes;
            lastChangeMs = nowMs;
        }
        const bool ceiling = madeSince(makes) >= FILE_RELEASE_MAKES_CEILING;
        const bool quiet = nowMs >= lastChangeMs && nowMs - lastChangeMs >= FILE_RELEASE_QUIET_MS;
        const bool longAgo = nowMs >= releasedAtMs && nowMs - releasedAtMs >= FILE_RELEASE_QUIET_MS;
        const bool isDue = ceiling || quiet || longAgo;
        if (!isDue) {
            held = false;
        }
        return isDue;
    }

    // stored makes since the last letting-go (a count under it reads as none)
    uint64_t madeSince(uint64_t makes) const { return makes >= releasedAtMakes ? makes - releasedAtMakes : 0; }

    // A due letting-go meets a make under way: hold it back (true), or has it been held back long enough to go
    // anyway (false: a forced letting-go)? The time is counted from the first look that held this one back.
    bool holdBack(uint64_t nowMs) {
        if (!held) {
            held = true;
            heldSinceMs = nowMs;
        }
        return !(nowMs >= heldSinceMs && nowMs - heldSinceMs >= FILE_RELEASE_HELD_MAX_MS);
    }

    // The files were let go, with the count as due() last saw it and the clock of that look.
    void released(uint64_t makes, uint64_t nowMs) {
        releasedAtMakes = makes;
        releasedAtMs = nowMs;
        held = false;
    }
};

// How long the thread sleeps before its next look: short while a due letting-go is held back by a make under way,
// for a bounded run of looks; else the plain period.
inline uint64_t fileReleaseSleepMs(uint32_t heldLooks) {
    return (heldLooks != 0 && heldLooks <= FILE_RELEASE_HELD_LOOKS) ? FILE_RELEASE_HELD_WAKE_MS : FILE_RELEASE_WAKE_MS;
}

// What the thread did so far (read from any thread; plain numbers)
struct FileReleaseCounts {
    uint64_t makes { 0 };              // stored makes begun
    uint64_t makesUnderWay { 0 };      // of them, not ended yet
    uint64_t releases { 0 };           // times the files were let go
    uint64_t releasesAfterMakes { 0 }; // of them, those with a make since the one before
    uint64_t heldBack { 0 };           // looks at which a due letting-go was put off for a make under way
    uint64_t forced { 0 };             // lettings-go that went with a make under way, held back long enough
    uint64_t worstUs { 0 };            // the longest letting-go, on the thread
    uint64_t armed { 0 };              // backends armed now
    uint64_t starts { 0 };             // threads started so far
    uint64_t joins { 0 };              // threads waited for and ended so far
    bool running { false };            // a thread runs (from the first arm until the last armed backend's stop)
};

// THE BACKEND'S START: `backend` is the backend's own address, used as a key only. The first armed backend starts
// the thread; one more is one more key, the same thread; the same key twice is once.
void armFileRelease(const void* backend);
// THE BACKEND'S END: takes the key out. When it was the last one: wakes the thread, waits for it and ends it. A key
// that is not armed (never armed, or stopped before) changes nothing.
void stopFileRelease(const void* backend);
// THE PRESENT THREAD'S, through StoredMakeScope alone
void beginStoredMake();
void endStoredMake();
FileReleaseCounts fileReleaseCounts();

// Around a stored make's read of its bytes: from before the first view is asked for until the last is dropped.
class StoredMakeScope {
public:
    StoredMakeScope() { beginStoredMake(); }
    ~StoredMakeScope() { end(); }
    StoredMakeScope(const StoredMakeScope&) = delete;
    StoredMakeScope& operator=(const StoredMakeScope&) = delete;
    // the read is over (the destructor does the same on a return out of the read)
    void end() {
        if (_open) {
            _open = false;
            endStoredMake();
        }
    }
private:
    bool _open { true };
};

} }

#endif
