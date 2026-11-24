//
//  MetalSurfaces.h
//  libraries/qml/src/qml/impl
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_qml_impl_MetalSurfaces_h
#define hifi_qml_impl_MetalSurfaces_h

#include <QtCore/QtGlobal>

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#include <cstdint>
#include <memory>

#include <QtCore/QSize>

#include <shared/SharedSurfaceSource.h>

class QQuickRenderTarget;

namespace hifi { namespace qml { namespace impl {

// A panel's shared pictures on the Mac when the 3D view is drawn with Vulkan: Qt Quick draws the panel with Metal, on
// the panel's own thread, into one of three shared surfaces (IOSurfaces, BGRA8, the panel's pixel size), and the 3D
// view reads the newest finished one. The bookkeeping and its rules are SurfaceMailbox.h's; this class gives it the
// real surfaces. No Objective-C in this header: the C++ files beside it include it.
//
// Held by shared pointer: by the panel's render handler, and by the 3D side for as long as it may still take or give
// back a picture, so a panel can go while the 3D view still reads its last picture.
//
// To the 3D side it is a SharedSurfaceSource (libraries/shared): the two calls of that interface are all the 3D side
// ever sees of a panel.
class MetalSurfacePool final : public SharedSurfaceSource {
public:
    MetalSurfacePool();
    ~MetalSurfacePool();
    MetalSurfacePool(const MetalSurfacePool&) = delete;
    MetalSurfacePool& operator=(const MetalSurfacePool&) = delete;

    // a number for log lines: never a page's address, title or name
    int serial() const;

    // ---- the 3D view's thread, at the start of a frame. Neither call waits, and neither releases a surface there ----

    // (SharedSurfaceSource's two calls.)
    // The newest finished picture: `ioSurface` is an IOSurfaceRef, good until `hold` is given back. Nothing after the
    // panel has closed. Busy: the panel's thread has the lock this instant; skipped for this frame and counted.
    Take tryTake(uint32_t& hold, void*& ioSurface) override;
    // The 3D view's reads of that picture are done. false: the lock was busy and nothing changed; keep the hold and
    // give it back at the next frame's start. A surface of an older size is let go on a system queue, never here.
    bool giveBack(uint32_t hold) override;

    // ---- any thread: how the panel has started (SharedSurfaceSource's third call). Atomic reads only ----

    Start startState(int& failedWidth, int& failedHeight) const override;

    // ---- the main thread: loads and one store, no lock ----

    bool canStartFrame() const;
    void frameStarted();

    // ---- the panel's render thread (the render handler) ----

    // New surfaces at a new pixel size, each cleared once before first use, all in one command buffer that is
    // waited for HERE, on the panel's thread. `device` is Qt's own id<MTLDevice>, `commandQueue` an
    // id<MTLCommandQueue> of that device kept by the caller for the panel's life. false: nothing was made (`why` is
    // a fixed text) and the surfaces of the size before are still in use.
    bool remake(void* device, void* commandQueue, const QSize& pixelSize, const char*& why);
    // A zero size, or after a failed remake: nothing is drawn until the next remake.
    void retireAll();
    // The panel is going: as retireAll; from here on a take answers Nothing and no frame starts.
    void close();
    bool ready() const;
    int acquire();
    const QQuickRenderTarget& target(int index) const;
    void unused(int index);
    void publish(int index);
    void dropUnfetched();
    void frameEnded();
    // The panel's start, told by its render handler. Failed: at the panel's own size then (its units, not pixels);
    // a later success at another size answers Started again. Started: at the first whole picture.
    void setStartFailed(const QSize& size);
    void setStarted();

    // ---- any thread: counts since the start, every pool together ----

    static uint64_t surfacesMade();
    static uint64_t surfacesReleased();

private:
    struct Impl;
    const std::unique_ptr<Impl> _impl;
};

}}}  // namespace hifi::qml::impl

#endif  // the Mac with Qt 6

#endif // hifi_qml_impl_MetalSurfaces_h
