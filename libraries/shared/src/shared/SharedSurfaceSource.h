//
//  SharedSurfaceSource.h
//  libraries/shared/src/shared
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_shared_SharedSurfaceSource_h
#define hifi_shared_SharedSurfaceSource_h

#include <cstdint>

// A producer of pictures that the 3D view reads from memory both sides share, without a copy: today a panel drawn
// by Qt Quick with Metal on the Mac (libraries/qml, impl/MetalSurfaces.h), read by the Vulkan backend.
//
// The interface only: three calls and no data, in this library because the producer's library and the reader's do not
// link each other and both link this one. Plain C++ on every platform; only the Mac has an implementation.
//
// THE RULES both sides keep:
// - tryTake and giveBack are made on the 3D view's thread, at the start of a frame. Neither waits for a lock and
//   neither releases a surface on that thread.
// - startState may be asked from any thread, at any time. It reads atomics only: no lock, no wait, nothing changed.
// - `ioSurface` is an IOSurfaceRef (macOS) AND NOTHING ELSE: only an object whose class implements this interface
//   may hand one out, and only the Mac's Vulkan backend may cast it back. It is not retained for the caller: it is
//   good until the hold it came with has been given back, and a reader that keeps using the surface longer takes
//   its own retain first. On Windows (master plan entry 63) the same pointer is a `const SharedD3D11Picture*`
//   (SharedD3D11Picture.h) AND NOTHING ELSE, under the same rule: good until its hold has been given back, and only
//   Windows' Vulkan backend may cast it back.
// - A hold is given back to the SAME source it was taken from, also after the texture it was read through has been
//   pointed at another source.
// - Held by std::shared_ptr; a reader keeps its pointer for as long as it has a hold of this source out.
// - Nobody asks an object of this class what it really is (no dynamic_cast, no typeid) across libraries.
class SharedSurfaceSource {
public:
    enum class Take {
        Picture,   // a new picture: `hold` and `ioSurface` are set
        Nothing,   // none waiting, or the producer has closed: `hold` and `ioSurface` are not touched
        Busy       // the producer's thread has the lock this instant: skipped for this frame, never waited for
    };

    // How the producer has started.
    enum class Start {
        Starting,   // no answer yet
        Failed,     // it could not start, or could not make its surfaces, at the size given
        Started     // its first whole picture has been finished
    };

    virtual ~SharedSurfaceSource() = default;

    // The newest finished picture, if there is one the caller has not had.
    virtual Take tryTake(uint32_t& hold, void*& ioSurface) = 0;

    // The reads of that picture are done. false: the lock was busy and nothing changed; the caller keeps the hold
    // and gives it back at the next frame's start.
    virtual bool giveBack(uint32_t hold) = 0;

    // Any thread. `failedWidth` and `failedHeight` (the producer's own size when it failed, in its own units) are
    // written only when the answer is Failed, and are then a pair that belongs together.
    virtual Start startState(int& failedWidth, int& failedHeight) const = 0;

protected:
    SharedSurfaceSource() = default;
    SharedSurfaceSource(const SharedSurfaceSource&) = delete;
    SharedSurfaceSource& operator=(const SharedSurfaceSource&) = delete;
};

#endif
