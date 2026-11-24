//
//  PanelParkedSize.h
//  libraries/qml/src/qml/impl
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_qml_impl_PanelParkedSize_h
#define hifi_qml_impl_PanelParkedSize_h

#include <atomic>
#include <cstdint>

// What the render handler of a panel drawn with Metal (MetalSurfaces.mm) remembers about a panel that has nothing to
// draw into: it could not start at all, its surfaces could not be made at a size, or its size is empty. No Metal, no
// Qt and no clock in here, so every rule is tested alone (tests/surface-mailbox, PanelParkedSizeTests).
//
// THE RULE. A panel that failed (or is empty) at a size is PARKED at the count of size changes read for that try: the
// main thread's tick starts no frame for it while the count stands. A later count lets ONE frame through. That frame
// either finds another size (new surfaces are tried, and the try parks again if it fails), or finds the SAME size
// (the size went away and came back before the frame ran): then it parks the panel again at the count IT read. So
// whatever the sizes do, one count of size changes costs a parked panel one frame at most.
//
// TWO THREADS:
// - the main thread: sizeChanged (from the panel's setSize) and allowsFrame (the timer's tick). Atomics only.
// - the panel's own render thread: everything else.
// The count is always read BEFORE the size it goes with (changeNow, then the caller's own read of the size): if the
// size moves between the two reads, the panel is parked at the older count, the tick sees a newer one and one more
// frame is let through.
namespace hifi { namespace qml { namespace impl {

class PanelParkedSize {
public:
    enum State : int { NOT_FAILED = 0, FAILED_FOR_LIFE, FAILED_AT_SIZE, EMPTY_SIZE };

    // what a frame that reached the panel's thread is to do
    enum class Frame {
        NewSize,   // the size is not the one the surfaces were last made, or tried, at: try that size
        Nothing,   // the same size and nothing to draw into: the frame ends here (the panel is parked again)
        Draw
    };

    // ---- the main thread ----

    void sizeChanged() { _sizeChanges.fetch_add(1, std::memory_order_release); }

    // The tick's first question. One load for a panel that works or failed for its life; three for one parked at a
    // size (the state, the count of size changes, the count it is parked at).
    bool allowsFrame() const {
        const int state = _state.load(std::memory_order_acquire);
        if (state == NOT_FAILED) {
            return true;
        }
        if (state == FAILED_FOR_LIFE) {
            return false;
        }
        return _sizeChanges.load(std::memory_order_acquire) != _parkedAtChange.load(std::memory_order_acquire);
    }

    // ---- either thread ----

    State state() const { return static_cast<State>(_state.load(std::memory_order_acquire)); }

    // ---- the panel's thread ----

    // read BEFORE the panel's size
    uint32_t changeNow() const { return _sizeChanges.load(std::memory_order_acquire); }

    void failedForLife() { _state.store(FAILED_FOR_LIFE, std::memory_order_release); }

    // New surfaces were made. A panel that failed for its life stays failed.
    void made() {
        if (_state.load(std::memory_order_relaxed) != FAILED_FOR_LIFE) {
            _state.store(NOT_FAILED, std::memory_order_release);
        }
    }

    // The try at the size read after `change` made nothing (FAILED_AT_SIZE), or that size is empty (EMPTY_SIZE). The
    // count first, the state after it: a tick that sees the state sees its count.
    void park(State why, uint32_t change) {
        _parkedAtChange.store(change, std::memory_order_release);
        _state.store(why, std::memory_order_release);
    }

    // A frame has reached the panel's thread. `change` is changeNow() read before the size; `sizeIsNew` is that size
    // against the one last made or tried; `ready` is whether there are surfaces to draw into.
    Frame frameArrived(uint32_t change, bool sizeIsNew, bool ready) {
        if (sizeIsNew) {
            return Frame::NewSize;
        }
        if (ready) {
            return Frame::Draw;
        }
        // The same size, nothing to draw into. The tick let this frame through because the count had moved: the size
        // changed and changed back before the frame ran. Without this store the count would differ from the parked
        // one for ever, and every tick would post a frame (and every sync would make the main thread wait).
        const int state = _state.load(std::memory_order_relaxed);
        if (state == FAILED_AT_SIZE || state == EMPTY_SIZE) {
            _parkedAtChange.store(change, std::memory_order_release);
        }
        return Frame::Nothing;
    }

private:
    // written by the panel's thread, read by the main thread's tick
    std::atomic<int> _state { NOT_FAILED };
    std::atomic<uint32_t> _parkedAtChange { 0 };
    // written by the main thread (setSize), read by both
    std::atomic<uint32_t> _sizeChanges { 0 };
};

}}}  // namespace hifi::qml::impl

#endif  // hifi_qml_impl_PanelParkedSize_h
