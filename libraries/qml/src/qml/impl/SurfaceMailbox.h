//
//  SurfaceMailbox.h
//  libraries/qml/src/qml/impl
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_qml_impl_SurfaceMailbox_h
#define hifi_qml_impl_SurfaceMailbox_h

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>

// The bookkeeping of one panel's shared pictures when Qt Quick draws it with Metal and the 3D view reads it with Vulkan
// (the Mac with Qt 6 only; MetalSurfaces.mm). A panel has three shared surfaces: one being drawn, one finished and
// waiting (the mailbox: the newest finished picture replaces an older one nobody took), one held by the 3D view. No
// Metal, no Qt and no clock in here: the surface is a type the caller gives and the time is passed in, so every rule is
// tested alone (tests/surface-mailbox).
//
// THREE THREADS, and what each may do:
// - the panel's own render thread: remake, retireAll, close, acquire, unused, publish, dropUnfetched, frameEnded.
// - the 3D view's thread, at the start of a frame: tryTake and giveBack.
// - the main thread: canStartFrame and frameStarted only. It reads atomics and NEVER takes the lock.
//
// THE LOCK is held for an exchange only: a few moves and stores, never across a GPU call, a wait, an allocation or a
// release. The 3D view's thread only ever TRIES it (tryTake, giveBack): a panel's thread can lose the processor while
// it holds the lock, and the view's thread must not wait for it to come back. Nothing in here releases a surface while
// the lock is held, and giveBack and tryTake release nothing at all: a surface that leaves the mailbox is MOVED OUT to
// the caller, who lets it go where that is allowed (never on the 3D view's thread). The objects a caller passes to
// receive surfaces (`dropped`, `retired`) are EMPTY ON ENTRY; they are assigned after the lock is let go, so even a
// caller that breaks that rule has its own surface released outside the lock.
namespace hifi { namespace qml { namespace impl {

// The largest side of a panel's shared surface, in pixels. A Web entity's side is capped at 4096 times the screen's
// ratio by its renderer, but that cap lives in one caller: this one is tested where the surface is made, before
// anything is made. deviceLimit is the graphics device's own largest texture side.
const int MAX_PANEL_SURFACE_SIDE = 8192;

inline bool panelSurfaceSizeAllowed(int width, int height, int deviceLimit) {
    const int limit = deviceLimit < MAX_PANEL_SURFACE_SIDE ? deviceLimit : MAX_PANEL_SURFACE_SIDE;
    return width > 0 && height > 0 && width <= limit && height <= limit;
}

// At most one remake of a panel's surfaces per 100 ms: a panel whose size a script changes every frame would
// otherwise make three surfaces, clear them and have them imported again each frame. The last size wins: the caller
// keeps the old pictures until the floor allows, then makes surfaces once at the size the panel has by then.
class RemakeFloor {
public:
    static constexpr int64_t FLOOR_MS = 100;

    // a clock that went back never holds a remake up
    bool allows(int64_t nowMs) const { return !_made || nowMs - _lastMs >= FLOOR_MS || nowMs < _lastMs; }
    // how long until the next remake is allowed; 0 when it is
    int64_t waitMs(int64_t nowMs) const { return allows(nowMs) ? 0 : FLOOR_MS - (nowMs - _lastMs); }
    void made(int64_t nowMs) {
        _made = true;
        _lastMs = nowMs;
    }

private:
    bool _made { false };
    int64_t _lastMs { 0 };
};

// Surface: a MOVE-ONLY owner of one shared surface (copying it would let it be released twice), default-constructible
// as "none", with a copyable Surface::Handle and `Handle handle() const`: what the 3D view reads the picture through.
// The handle stays good for as long as the hold it was taken with is not given back.
// Mutex: std::mutex; a test's own to show what happens when the lock is busy.
template <class Surface, class Mutex = std::mutex>
class SurfaceMailbox {
    // move-only by the compiler's word, not by a comment: a copy of an owner would release its surface twice
    static_assert(!std::is_copy_constructible<Surface>::value && !std::is_copy_assignable<Surface>::value,
                  "SurfaceMailbox: Surface must be a move-only owner");
    static_assert(std::is_nothrow_move_constructible<Surface>::value && std::is_nothrow_move_assignable<Surface>::value,
                  "SurfaceMailbox: Surface must move without throwing");

public:
    static constexpr int COUNT = 3;
    // pictures the 3D view may hold at once, of every size this panel ever had. It holds one, and two for the moment
    // between taking a new one and giving the last one back; more than this is refused, so the list of held surfaces
    // of older sizes has a fixed length and never allocates under the lock
    static constexpr int MAX_HOLDS = 4;

    enum class Take {
        Picture,   // a new picture: the hold and the handle are set
        Nothing,   // none waiting, the panel has closed, or the 3D view holds MAX_HOLDS already (counted)
        Busy       // the panel's thread holds the lock this instant: skipped for this frame and counted, never waited for
    };
    enum class GiveBack {
        Free,      // a surface of the panel's present size: it can be drawn into again
        Retired,   // a surface of an older size, or of a closed panel: MOVED into `retired`, the caller lets it go
        Unknown,   // no such hold (given back twice, or never handed out): nothing changed
        Busy       // the panel's thread holds the lock this instant: nothing changed and counted; the caller keeps the
                   // hold and gives it back at its next frame's start
    };

    SurfaceMailbox() { _retired.reserve(MAX_HOLDS); }
    SurfaceMailbox(const SurfaceMailbox&) = delete;
    SurfaceMailbox& operator=(const SurfaceMailbox&) = delete;

    // ---- the panel's render thread ----

    // New surfaces at a new size. The old size's surfaces that the 3D view holds are kept until it gives them back;
    // the others, an unfetched picture among them, are moved into `dropped` for the caller to let go.
    void remake(std::array<Surface, COUNT>&& made, std::array<Surface, COUNT>& dropped) {
        std::array<Surface, COUNT> out;
        {
            std::lock_guard<Mutex> lock(_mutex);
            if (_closed.load(std::memory_order_relaxed)) {
                // a closed panel takes no surfaces in: they go straight back to the caller
                for (int i = 0; i < COUNT; ++i) {
                    out[i] = std::move(made[i]);
                }
            } else {
                retireLocked(out);
                for (int i = 0; i < COUNT; ++i) {
                    _slots[i].surface = std::move(made[i]);
                    _slots[i].state = State::Free;
                    _slots[i].hold = 0;
                }
                _freeCount.store(COUNT);
                _ready.store(true);
            }
        }
        dropped = std::move(out);
    }

    // A zero size, or surfaces that could not be made: nothing is drawn until the next remake.
    void retireAll(std::array<Surface, COUNT>& dropped) {
        std::array<Surface, COUNT> out;
        {
            std::lock_guard<Mutex> lock(_mutex);
            retireLocked(out);
        }
        dropped = std::move(out);
    }

    // The panel is going (quit, or its page was let go): as retireAll, and from here on tryTake answers Nothing and
    // no frame may start. Held surfaces still come back through giveBack.
    void close(std::array<Surface, COUNT>& dropped) {
        std::array<Surface, COUNT> out;
        {
            std::lock_guard<Mutex> lock(_mutex);
            retireLocked(out);
            _closed.store(true);
        }
        dropped = std::move(out);
    }

    // A free surface to draw into, or -1.
    int acquire() {
        std::lock_guard<Mutex> lock(_mutex);
        for (int i = 0; i < COUNT; ++i) {
            if (_slots[i].state == State::Free && _ready.load(std::memory_order_relaxed)) {
                _slots[i].state = State::Drawing;
                _freeCount.fetch_sub(1);
                return i;
            }
        }
        return -1;
    }

    // The surface being drawn into. Only this thread moves surfaces in or out of the slots, and it does not while it
    // draws, so no lock is needed to read the one it acquired.
    const Surface& drawing(int index) const { return _slots[index].surface; }

    // The frame drew nothing: the surface is free again.
    void unused(int index) {
        std::lock_guard<Mutex> lock(_mutex);
        if (_slots[index].state == State::Drawing) {
            _slots[index].state = State::Free;
            _freeCount.fetch_add(1);
        }
    }

    // The picture is complete: it waits for the 3D view. An older one that was never taken is free again.
    void publish(int index) {
        std::lock_guard<Mutex> lock(_mutex);
        if (_slots[index].state != State::Drawing) {
            return;
        }
        if (_published >= 0) {
            _slots[_published].state = State::Free;
            _freeCount.fetch_add(1);
            _replaced.fetch_add(1, std::memory_order_relaxed);
        }
        _slots[index].state = State::Published;
        _published = index;
        _unfetched.store(true);
    }

    // The panel goes back to a cache of spare panels: the picture nobody took is not shown to the next user.
    void dropUnfetched() {
        std::lock_guard<Mutex> lock(_mutex);
        if (_published >= 0) {
            _slots[_published].state = State::Free;
            _freeCount.fetch_add(1);
            _published = -1;
            _unfetched.store(false);
        }
    }

    // The frame the main thread started has ended, however it ended: the next one may start.
    void frameEnded() { _inFlight.store(false); }

    // ---- the 3D view's thread, at the start of a frame ----

    // One load when no picture waits. With one waiting: a TRY of the lock, never a wait.
    Take tryTake(uint32_t& hold, typename Surface::Handle& handle) {
        if (!_unfetched.load()) {
            return Take::Nothing;
        }
        std::unique_lock<Mutex> lock(_mutex, std::try_to_lock);
        if (!lock.owns_lock()) {
            _busy.fetch_add(1, std::memory_order_relaxed);
            return Take::Busy;
        }
        if (_published < 0 || _closed.load(std::memory_order_relaxed)) {
            return Take::Nothing;
        }
        if (_held >= MAX_HOLDS) {
            // the picture stays waiting, so this panel pays a try of the lock each frame until a hold comes back
            _refusedAtHoldLimit.fetch_add(1, std::memory_order_relaxed);
            return Take::Nothing;
        }
        Slot& slot = _slots[_published];
        slot.state = State::Held;
        slot.hold = nextHoldLocked();
        ++_held;
        hold = slot.hold;
        handle = slot.surface.handle();
        _published = -1;
        _unfetched.store(false);
        _handedOut.fetch_add(1, std::memory_order_relaxed);
        return Take::Picture;
    }

    // The 3D view's reads of a picture are done. Releases NOTHING: a surface of the present size is marked free; a
    // surface of an older size or of a closed panel is moved into `retired` (empty on entry), and the caller lets it
    // go off the 3D view's thread. A TRY of the lock, never a wait: on Busy the caller keeps the hold for its next
    // frame (a hold given back a frame late costs nothing; MAX_HOLDS has room for it).
    GiveBack giveBack(uint32_t hold, Surface& retired) {
        Surface out;
        const GiveBack result = giveBackTry(hold, out);
        if (result == GiveBack::Retired) {
            retired = std::move(out);   // after the lock is let go
        }
        return result;
    }

    // ---- the main thread: loads only, no lock ----

    // May a frame start now? Never after close, never while one is still being drawn (the two would both publish, the
    // second over the first). Before the first surfaces are made a frame may start: it is the one that makes them.
    // After that: only with a surface free and the last picture taken, so a panel nobody draws stops drawing.
    bool canStartFrame() const {
        return !_closed.load() && !_inFlight.load() && (!_ready.load() || (_freeCount.load() > 0 && !_unfetched.load()));
    }
    // As the main thread posts a frame to the panel's thread.
    void frameStarted() { _inFlight.store(true); }

    // ---- any thread: counts ----

    bool ready() const { return _ready.load(); }
    bool closed() const { return _closed.load(); }
    bool pictureWaiting() const { return _unfetched.load(); }
    uint64_t handedOut() const { return _handedOut.load(std::memory_order_relaxed); }
    uint64_t givenBack() const { return _givenBack.load(std::memory_order_relaxed); }
    uint64_t replacedUnfetched() const { return _replaced.load(std::memory_order_relaxed); }
    uint64_t skippedBusy() const { return _busy.load(std::memory_order_relaxed); }
    uint64_t giveBacksBusy() const { return _giveBackBusy.load(std::memory_order_relaxed); }
    uint64_t refusedAtHoldLimit() const { return _refusedAtHoldLimit.load(std::memory_order_relaxed); }
    uint64_t unknownGiveBacks() const { return _unknown.load(std::memory_order_relaxed); }

private:
    enum class State { Free, Drawing, Published, Held };
    struct Slot {
        Surface surface;
        State state { State::Free };
        uint32_t hold { 0 };
    };
    struct Retired {
        Surface surface;
        uint32_t hold { 0 };
    };

    GiveBack giveBackTry(uint32_t hold, Surface& retired) {
        if (hold == 0) {
            _unknown.fetch_add(1, std::memory_order_relaxed);
            return GiveBack::Unknown;
        }
        std::unique_lock<Mutex> lock(_mutex, std::try_to_lock);
        if (!lock.owns_lock()) {
            _giveBackBusy.fetch_add(1, std::memory_order_relaxed);
            return GiveBack::Busy;
        }
        for (int i = 0; i < COUNT; ++i) {
            Slot& slot = _slots[i];
            if (slot.state == State::Held && slot.hold == hold) {
                slot.state = State::Free;
                slot.hold = 0;
                --_held;
                _freeCount.fetch_add(1);
                _givenBack.fetch_add(1, std::memory_order_relaxed);
                return GiveBack::Free;
            }
        }
        for (size_t i = 0; i < _retired.size(); ++i) {
            if (_retired[i].hold == hold) {
                retired = std::move(_retired[i].surface);   // into the caller's empty local
                if (i + 1 != _retired.size()) {
                    _retired[i] = std::move(_retired.back());
                }
                _retired.pop_back();   // the moved-from entry: nothing is released here
                --_held;
                _givenBack.fetch_add(1, std::memory_order_relaxed);
                return GiveBack::Retired;
            }
        }
        _unknown.fetch_add(1, std::memory_order_relaxed);
        return GiveBack::Unknown;
    }

    // held surfaces move to the fixed-length retired list (at most MAX_HOLDS, reserved at the start: no allocation),
    // the others move out to the caller
    void retireLocked(std::array<Surface, COUNT>& dropped) {
        for (int i = 0; i < COUNT; ++i) {
            Slot& slot = _slots[i];
            if (slot.state == State::Held) {
                _retired.push_back(Retired { std::move(slot.surface), slot.hold });
            } else {
                dropped[i] = std::move(slot.surface);
            }
            slot.state = State::Free;
            slot.hold = 0;
        }
        _published = -1;
        _unfetched.store(false);
        _freeCount.store(0);
        _ready.store(false);
    }

    // a new number for every picture handed out, never 0: a late second give-back of an old hold names nothing
    uint32_t nextHoldLocked() {
        if (++_lastHold == 0) {
            ++_lastHold;
        }
        return _lastHold;
    }

    // the panel's thread and the 3D view's thread; never the main thread
    Mutex _mutex;
    std::array<Slot, COUNT> _slots;
    std::vector<Retired> _retired;   // surfaces of older sizes the 3D view still holds
    int _published { -1 };
    int _held { 0 };
    uint32_t _lastHold { 0 };

    // written under the lock (or by the one thread named above), read without it
    std::atomic<int> _freeCount { 0 };
    std::atomic<bool> _unfetched { false };
    std::atomic<bool> _ready { false };
    std::atomic<bool> _closed { false };
    std::atomic<bool> _inFlight { false };

    std::atomic<uint64_t> _handedOut { 0 };
    std::atomic<uint64_t> _givenBack { 0 };
    std::atomic<uint64_t> _replaced { 0 };
    std::atomic<uint64_t> _busy { 0 };
    std::atomic<uint64_t> _giveBackBusy { 0 };
    std::atomic<uint64_t> _refusedAtHoldLimit { 0 };
    std::atomic<uint64_t> _unknown { 0 };
};

}}}  // namespace hifi::qml::impl

#endif // hifi_qml_impl_SurfaceMailbox_h
