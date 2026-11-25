//
//  D3D11Surfaces.h
//  libraries/qml/src/qml/impl
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Windows with Qt 6 (master plan entry 63, row N1, the half that touches no frozen file): the Direct3D 11 device a
//  panel is drawn with for a Vulkan view, its shared textures and the wait for the GPU.
//  DO NOT copy a line of this into the Qt 6 frozen files (libraries/qml/src/qml: impl/SharedObject.cpp,
//  impl/SharedObject.h, OffscreenSurface.cpp, OffscreenSurface.h) or into any file of the frozen vehicle list
//  (VulkanDisplayPlugin.cpp/.h, the vk Swapchain). The panel's render handler (the twin of MetalRenderHandler) is NOT
//  here: it needs SharedObject's friend line, which is entry 63's frozen N5 and comes with that commit.
//

#ifndef hifi_qml_impl_D3D11Surfaces_h
#define hifi_qml_impl_D3D11Surfaces_h

#include <QtCore/QtGlobal>

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#include <cstdint>
#include <memory>

#include <QtCore/QSize>

#include <shared/SharedSurfaceSource.h>

class QQuickRenderTarget;

namespace hifi { namespace qml { namespace impl {

// The graphics card every panel's Direct3D 11 device must be on: the card of the 3D view's Vulkan device, by its id
// (entry 63's TW1). Set ONCE by the start path on the main thread, before the first panel is made, and only when
// this run's panels are drawn with Direct3D 11 for a Vulkan view. One atomic word; reads are a load.
void setPanelsAdapter(uint32_t luidLow, int32_t luidHigh);
// false: never set (no panel may start on Direct3D 11 then).
bool panelsAdapter(uint32_t& luidLow, int32_t& luidHigh);

// The panel's own Direct3D 11 objects: Qt Quick's device and immediate context for the panel's window (Qt makes them
// on the panel's render thread; this class only holds references), and the fence the panel's thread waits on.
// EVERY call is made on the PANEL'S RENDER THREAD: the device is never used by another thread while the panel lives
// (TW2). No Windows header is needed to include this file.
class D3D11PanelGpu {
public:
    D3D11PanelGpu();
    ~D3D11PanelGpu();
    D3D11PanelGpu(const D3D11PanelGpu&) = delete;
    D3D11PanelGpu& operator=(const D3D11PanelGpu&) = delete;

    // `device` is Qt's ID3D11Device* and `context` its ID3D11DeviceContext* (QSGRendererInterface's DeviceResource
    // and DeviceContextResource). Checks, in this order, and stops at the first that fails (`why` is a fixed text):
    // the device's card is read back and is panelsAdapter()'s; it is not a software card; the Direct3D 11.4 fence
    // can be made on it. Nothing is made on another card and no other card is tried.
    bool start(void* device, void* context, const char*& why);

    enum class Wait {
        Done,      // the GPU has finished everything issued on this thread so far
        TimedOut,  // not within GPU_WAIT_MS: the caller gives its frame up; nothing is waited for twice
        Failed,    // the fence refused, or the device is gone: ask deviceRemoved()
        GivenUp    // `giveUp` answered true while waiting (the panel is quitting): the caller's frame is not published
    };
    // The panel's wait for the GPU: a fence signalled after everything issued so far, and a sleep on its event. A
    // real blocking wait on the panel's own thread: no timer, no spinning. Never called by the view's or the main
    // thread. `giveUp` (may be null) is asked only when the GPU has NOT finished within GIVE_UP_SLICE_MS, and then
    // once every slice: a wait that ends in a few ms, as every healthy frame's does, never asks it and sleeps once.
    // WHY: the main thread waits for the panel's thread at a panel's end; a frame caught in its wait when the quit
    // comes must not hold the main thread for the rest of a sick driver's second (physics, 19:05 11-24).
    Wait waitForGpu(bool (*giveUp)(void* context) = nullptr, void* context = nullptr);
    static constexpr int GPU_WAIT_MS = 1000;
    static constexpr int GIVE_UP_SLICE_MS = 10;

    // true: the device has been removed (a driver update, the laptop switching cards); `reason` is the HRESULT.
    bool deviceRemoved(long& reason) const;

    // The panel is going: the fence, its event and this object's references are let go. Before Qt lets its own go.
    void stop();
    bool started() const;

    // numbers for one log line (never a name): the card's vendor and device id, the device's creation flags
    uint32_t vendorId() const;
    uint32_t deviceId() const;
    uint32_t creationFlags() const;

    struct Impl;
    Impl* impl() const { return _impl.get(); }   // for D3D11SurfacePool::remake, in the same file

private:
    const std::unique_ptr<Impl> _impl;
};

// A panel's shared pictures on Windows when the 3D view is drawn with Vulkan: Qt Quick draws the panel with Direct3D
// 11, on the panel's own thread and its own device, into one of three shared textures (NT handle, no keyed mutex,
// RGBA8, the panel's pixel size), and the 3D view reads the newest finished one. The bookkeeping and its rules are
// SurfaceMailbox.h's; this class gives it the real textures. The Windows twin of MetalSurfacePool (MetalSurfaces.h):
// the same calls, on the same threads.
//
// To the 3D side it is a SharedSurfaceSource whose take gives a `const SharedD3D11Picture*`
// (shared/SharedD3D11Picture.h).
//
// WHERE A TEXTURE IS LET GO. Never on the 3D view's thread and never under the mailbox's lock. While the panel
// lives: on the panel's own thread only (a texture the view gives back after a size change is parked, one pointer
// store, and the panel's thread lets it go at its next frame, new size or end). After the panel has closed: on a
// thread of the system's pool, one at a time.
class D3D11SurfacePool final : public SharedSurfaceSource {
public:
    D3D11SurfacePool();
    ~D3D11SurfacePool();
    D3D11SurfacePool(const D3D11SurfacePool&) = delete;
    D3D11SurfacePool& operator=(const D3D11SurfacePool&) = delete;

    // a number for log lines: never a page's address, title or name
    int serial() const;

    // ---- the 3D view's thread, at the start of a frame. Neither call waits, and neither releases a texture there ----

    // `picture` is a `const SharedD3D11Picture*`, good until `hold` is given back.
    Take tryTake(uint32_t& hold, void*& picture) override;
    bool giveBack(uint32_t hold) override;

    // ---- any thread: atomic reads only ----

    Start startState(int& failedWidth, int& failedHeight) const override;

    // ---- the main thread: loads and one store, no lock ----

    bool canStartFrame() const;
    void frameStarted();

    // ---- the panel's render thread ----

    // New textures at a new pixel size: each made shareable, cleared once, its handle made and checked; then ONE
    // wait for the GPU, here on the panel's thread, before any of them can be taken. false: nothing was made (`why`
    // is a fixed text) and the textures of the size before are still in use. After a remake whose clear did not
    // finish in time, none is tried for 5 s (counted): the caller parks the panel at that size as for any failure.
    bool remake(D3D11PanelGpu& gpu, const QSize& pixelSize, const char*& why);
    void retireAll();
    // The panel is going: as retireAll; from here on a take answers Nothing and no frame starts. Call it BEFORE
    // D3D11PanelGpu::stop() and before Qt's renderer is invalidated: the textures go while their device lives.
    void close();
    // Lets go the textures the view has given back since the last call. At each frame's start, round a new size and
    // at the end.
    void sweep();
    // The panel's thread's LAST act (after close(), D3D11PanelGpu::stop() and Qt's renderer's end): from here on
    // nothing sweeps, and a texture the view gives back is let go on the system's pool.
    void panelThreadEnded();
    bool ready() const;
    int acquire();
    const QQuickRenderTarget& target(int index) const;
    void unused(int index);
    void publish(int index);
    void dropUnfetched();
    void frameEnded();
    void setStartFailed(const QSize& size);
    void setStarted();

    // ---- any thread: counts since the start, every pool together ----

    static uint64_t texturesMade();
    static uint64_t texturesReleased();
    static uint64_t handlesClosed();
    static uint64_t releasesNotDone();   // parked places all taken, or the system's pool refused: kept, 0 wanted
    static uint64_t remakesHeldOff();    // size changes not tried within 5 s of a remake whose clear timed out

private:
    struct Impl;
    const std::unique_ptr<Impl> _impl;
};

}}}  // namespace hifi::qml::impl

#endif  // Windows with Qt 6

#endif // hifi_qml_impl_D3D11Surfaces_h
