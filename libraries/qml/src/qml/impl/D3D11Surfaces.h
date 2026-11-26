//
//  D3D11Surfaces.h
//  libraries/qml/src/qml/impl
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Windows with Qt 6 (master plan entry 63, row N1): the Direct3D 11 device a panel is drawn with for a Vulkan view,
//  its shared textures, the wait for the GPU, and the panel's render handler.
//  DO NOT copy a line of this into the Qt 6 frozen files (libraries/qml/src/qml: impl/SharedObject.cpp,
//  impl/SharedObject.h, OffscreenSurface.cpp, OffscreenSurface.h) or into any file of the frozen vehicle list
//  (VulkanDisplayPlugin.cpp/.h, the vk Swapchain). The panel's render handler (the twin of MetalRenderHandler) reads
//  SharedObject's private members through the friend line in impl/SharedObject.h (entry 63's N5a).
//

#ifndef hifi_qml_impl_D3D11Surfaces_h
#define hifi_qml_impl_D3D11Surfaces_h

#include <QtCore/QtGlobal>

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#include <atomic>
#include <cstdint>
#include <memory>

#include <QtCore/QObject>
#include <QtCore/QSize>

#include <shared/SharedSurfaceSource.h>

#include "PanelParkedSize.h"

class QEvent;
class QQuickRenderTarget;
class QQuickWindow;
class QThread;

namespace hifi { namespace qml { namespace impl {

class SharedObject;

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

// THE MARK, BY ADDRESS. The app's own code says that the surface behind `source` shows A WORLD'S PAGE (a Web entity's
// page). One way: never unsaid. `source` is compared BY ADDRESS with the live Windows pools and never followed, cast
// or asked what it is; the caller takes it from a shared_ptr it HOLDS for the whole call (so the address is a live
// pool's), never from a kept raw pointer. Nothing a page or a script can write reaches this call, and EVERY NEW PLACE
// that shows a world-named page must call it too. An address that is no live pool: one log line, nothing else.
// Main thread.
void markAsWorldsPage(const SharedSurfaceSource* source);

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

    // ---- any thread: one atomic read ----

    // true once the app's own code has marked this panel as showing a world's page (markAsWorldsPage)
    bool worldsPage() const { return _worldsPage.load(std::memory_order_acquire); }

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
    // Lets go the textures the view has given back since the last call. At each frame's END (never while the main
    // thread stands in a sync), round a new size and at the end. ONE LOAD when nothing was given back since the
    // last call.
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
    // The main thread, for a panel's end line: the most panels alive at one time so far, ONCE for each new most
    // (0: no new most since the last call).
    static uint64_t takeNewMostAlive();

private:
    friend void markAsWorldsPage(const SharedSurfaceSource* source);
    struct Impl;
    const std::unique_ptr<Impl> _impl;
    mutable std::atomic<bool> _worldsPage { false };   // written by markAsWorldsPage only, false to true, once
};

// The app's function for "a panel's graphics device was removed", named ONCE at start on the main thread, before any
// panel. It is called at most once in the process, FROM A PANEL'S RENDER THREAD, with the reason as a number: it
// must only hand the news to the main thread (a queued call), never act there.
void setPanelDeviceRemovedHandler(void (*handler)(long reason));

// The app's function for "a panel's GPU work timed out again and again" (no removed device), named ONCE at start on
// the main thread, before any panel. Called at most once in the process, FROM A PANEL'S RENDER THREAD, and only by a
// panel that is the app's own (the 2D layer, a dock): a panel marked as showing a world's page never calls it, it
// ends alone. It must only hand the news to the main thread (a queued call), never act there.
void setPanelStoppedAnsweringHandler(void (*handler)());

// The panel's render handler on Windows when the 3D view is drawn with Vulkan: the twin of MetalRenderHandler
// (MetalSurfaces.h), the same events and the same three calls of the main thread. What is NOT the Mac's is said in
// D3D11Surfaces.cpp: the wait for the GPU is ours and comes after the main thread is let go; a wait that does not end
// gives that frame up; a removed device keeps the last picture and is reported once; the end's order.

class D3D11RenderHandler : public QObject {
public:
    D3D11RenderHandler(SharedObject* shared, QThread* targetThread);
    ~D3D11RenderHandler() override;

    // ---- the MAIN thread only ----

    // BEFORE the panel's renderer starts (called where SharedObject makes its window: a frozen line of N5b): the
    // window is told the graphics card BY THE 3D VIEW'S CARD'S ID. false: no card was named (panelsAdapter()).
    static bool prepareWindow(QQuickWindow* window);
    std::shared_ptr<SharedSurfaceSource> source() const { return _pool; }
    bool canStartFrame() const;
    void frameStarted();
    bool takeRetrySync();
    void sizeChanged() { _parked.sizeChanged(); }
    void paused();

private:
    bool event(QEvent* e) override;
    void onInitialize();
    void qmlRender(bool sceneGraphSync);
    void onQuit();
    void scheduleRemake();
    void remakeNow();
    void failForLife(const char* why);
    void stoppedAnswering();
    void deviceGone(long reason);
    void letMainGo();

    SharedObject* const _shared;
    const std::shared_ptr<D3D11SurfacePool> _pool;
    struct Impl;
    const std::unique_ptr<Impl> _impl;
    PanelParkedSize _parked;
    std::atomic<bool> _retrySync { false };
    std::atomic<bool> _holdFrames { false };
    uint64_t _framesStarted { 0 };              // the main thread's alone
    uint64_t _framesStartedWhileFailed { 0 };
};

}}}  // namespace hifi::qml::impl

#endif  // Windows with Qt 6

#endif // hifi_qml_impl_D3D11Surfaces_h
