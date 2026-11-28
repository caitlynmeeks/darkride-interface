//
//  D3D11Surfaces.cpp
//  libraries/qml/src/qml/impl
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Windows with Qt 6 (master plan entry 63, row N1): the device's checks, the shared textures and their handles,
//  the panel's wait for the GPU, and the panel's render handler. Every Direct3D, DXGI and Windows call
//  below is as the lab tool made it (tools/panel-handoff-win PanelD3D11.cpp, vulkan-panel-win-lab-1 5837a8ac4e,
//  which ran on both laptop cards) or from the documentation.
//  DO NOT copy a line of this into the Qt 6 frozen files (libraries/qml/src/qml: impl/SharedObject.cpp,
//  impl/SharedObject.h, OffscreenSurface.cpp, OffscreenSurface.h) or into any file of the frozen vehicle list
//  (VulkanDisplayPlugin.cpp/.h, the vk Swapchain).
//
//  NOT IN THE PRODUCT, by entry 63's TW4: the lab's switches (the wait asked by an option, the rehearsals, the
//  clocks). The wait is the fence, the paper's first choice and the one every lab row ran with; the polled event
//  query (the second choice) is not written: a card without the fence fails the panel's start with its own words.
//

#include "D3D11Surfaces.h"

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QMutexLocker>
#include <QtCore/QString>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtQuick/QQuickGraphicsDevice>
#include <QtQuick/QQuickRenderTarget>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>

#include <SharedUtil.h>
#include <shared/SharedD3D11Picture.h>

#include "../Logging.h"
#include "RenderControl.h"
#include "RenderEventHandler.h"   // OffscreenEvent, the four events both handlers take
#include "SharedObject.h"
#include "SurfaceMailbox.h"

using Microsoft::WRL::ComPtr;
using namespace hifi::qml::impl;

namespace {

const DXGI_FORMAT PICTURE_FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM;   // one format, as the lab's rows

std::atomic<uint64_t> madeEver { 0 };
std::atomic<uint64_t> releasedEver { 0 };
std::atomic<uint64_t> handlesClosedEver { 0 };
std::atomic<uint64_t> releasesNotDoneEver { 0 };
std::atomic<uint64_t> remakesHeldOffEver { 0 };
const ULONGLONG REMAKE_RETRY_MS = 5000;   // after a remake whose clear timed out (performance's S1)
std::atomic<int> nextPoolSerial { 1 };
std::atomic<uint64_t> nextPictureSerial { 1 };   // never 0, never given twice (SharedD3D11Picture.h)

// The card the panels must be on. ORDER: the writer stores the id FIRST and the flag LAST; a reader loads the flag
// FIRST, so a reader that sees the flag sees the id stored before it.
std::atomic<uint64_t> adapterId { 0 };
std::atomic<bool> adapterSet { false };

// One shared texture: the texture on the panel's device, what the 3D view reads it through (its NT handle among it)
// and the render target Qt draws into. A MOVE-ONLY owner: it is released exactly once, where its last holder lets it
// go, and that is never under the mailbox's lock and never on the 3D view's thread (SurfaceMailbox.h).
struct SharedSurface {
    using Handle = const SharedD3D11Picture*;

    // an empty one is three null pointers: making it, moving from it and destroying it allocate and release nothing
    // (the mailbox makes and destroys empty ones on the 3D view's thread and moves them under its lock)
    SharedSurface() = default;
    // takes over one reference of `texture`, the NT handle in `picture` and `picture` itself
    SharedSurface(ComPtr<ID3D11Texture2D>&& texture, SharedD3D11Picture* picture, const QQuickRenderTarget& target) :
        _texture(std::move(texture)), _picture(picture), _target(new QQuickRenderTarget(target)) {
        madeEver.fetch_add(1, std::memory_order_relaxed);
    }
    SharedSurface(const SharedSurface&) = delete;
    SharedSurface& operator=(const SharedSurface&) = delete;
    SharedSurface(SharedSurface&& other) noexcept :
        _texture(std::move(other._texture)), _picture(other._picture), _target(other._target) {
        other._picture = nullptr;
        other._target = nullptr;
    }
    SharedSurface& operator=(SharedSurface&& other) noexcept {
        if (this != &other) {
            release();   // nothing when this one is empty
            _texture = std::move(other._texture);
            _picture = other._picture;
            _target = other._target;
            other._picture = nullptr;
            other._target = nullptr;
        }
        return *this;
    }
    ~SharedSurface() { release(); }

    Handle handle() const { return _picture; }
    const QQuickRenderTarget& target() const { return *_target; }
    explicit operator bool() const { return _picture != nullptr; }

private:
    void release() {
        if (_picture) {
            delete _target;
            _target = nullptr;
            _texture.Reset();
            // TW3: the handle is closed by the side that made it, when the texture is let go. The reader's import
            // does not own it and MAY STILL LIVE (SharedD3D11Picture.h: an import may outlive the handle; the
            // system keeps the texture's memory alive for it, and the serial is never given twice).
            if (_picture->ntHandle) {
                CloseHandle((HANDLE)_picture->ntHandle);
                handlesClosedEver.fetch_add(1, std::memory_order_relaxed);
            }
            delete _picture;
            _picture = nullptr;
            releasedEver.fetch_add(1, std::memory_order_relaxed);
        }
    }

    ComPtr<ID3D11Texture2D> _texture;          // owned
    SharedD3D11Picture* _picture { nullptr };  // owned, with its NT handle; its address is the mailbox's Handle
    QQuickRenderTarget* _target { nullptr };   // owned: a pointer, so that an empty or moved-from one holds no Qt object
};

using Mailbox = SurfaceMailbox<SharedSurface>;
using Three = std::array<SharedSurface, Mailbox::COUNT>;

// After the panel's thread has ended: a texture the 3D view gives back is let go on a thread of the system's pool,
// never on the caller's (the 3D view's, at the start of a frame) and never waited for, at quit either. ONE AT A TIME
// in the whole process: two of one device's last textures are never let go by two threads at once (TW2).
VOID CALLBACK releaseCallback(PTP_CALLBACK_INSTANCE, PVOID context) {
    static std::mutex oneAtATime;
    std::lock_guard<std::mutex> lock(oneAtATime);
    delete static_cast<SharedSurface*>(context);
}

void releaseOnSystemPool(SharedSurface* moved) {
    if (!TrySubmitThreadpoolCallback(&releaseCallback, moved, nullptr)) {
        // the system refused the work: the texture is kept, never released on this thread. Counted; 0 wanted.
        releasesNotDoneEver.fetch_add(1, std::memory_order_relaxed);
    }
}

// THE LIVE POOLS, for the mark by address (markAsWorldsPage). ONE object for the process's whole life, never
// destroyed (a leaked new behind a function-local static, so its making is thread-safe and it outlives every other
// static): a pool that ends during or after the process's exit still finds it. The mutex is held ONLY for an add, a
// remove or a walk: no call out, no log, nothing waited for under it.
struct LivePools {
    std::mutex mutex;
    std::vector<const D3D11SurfacePool*> list;
    size_t most = 0;
    size_t mostTold = 0;                      // the most a panel's end line has printed so far
    LivePools() { list.reserve(64); }         // here, once: an add allocates under the lock only at a 65th live panel
};

LivePools& livePools() {
    static LivePools* const pools = new LivePools();
    return *pools;
}

}  // namespace

void hifi::qml::impl::setPanelsAdapter(uint32_t luidLow, int32_t luidHigh) {
    adapterId.store(((uint64_t)(uint32_t)luidHigh << 32) | luidLow, std::memory_order_relaxed);
    adapterSet.store(true, std::memory_order_release);
}

bool hifi::qml::impl::panelsAdapter(uint32_t& luidLow, int32_t& luidHigh) {
    if (!adapterSet.load(std::memory_order_acquire)) {
        return false;
    }
    const uint64_t id = adapterId.load(std::memory_order_relaxed);
    luidLow = (uint32_t)(id & 0xffffffffu);
    luidHigh = (int32_t)(uint32_t)(id >> 32);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// The panel's device and its wait
// ---------------------------------------------------------------------------------------------------------------

struct D3D11PanelGpu::Impl {
    ComPtr<ID3D11Device> device;             // Qt's own; a reference of ours
    ComPtr<ID3D11DeviceContext> context;     // Qt's own immediate context; a reference of ours
    ComPtr<ID3D11Device5> device5;
    ComPtr<ID3D11DeviceContext4> context4;
    ComPtr<ID3D11Fence> fence;
    HANDLE fenceEvent { nullptr };           // unnamed, not inheritable, auto-reset
    UINT64 fenceValue { 0 };
    LUID luid {};
    uint32_t vendorId { 0 };
    uint32_t deviceId { 0 };
    uint32_t creationFlags { 0 };
    bool started { false };
};

D3D11PanelGpu::D3D11PanelGpu() : _impl(new Impl) {}

D3D11PanelGpu::~D3D11PanelGpu() {
    stop();
}

bool D3D11PanelGpu::start(void* devicePointer, void* contextPointer, const char*& why) {
    Impl& d = *_impl;
    if (d.started) {
        return true;
    }
    uint32_t wantedLow = 0;
    int32_t wantedHigh = 0;
    if (!panelsAdapter(wantedLow, wantedHigh)) {
        why = "the 3D view's graphics card was not named before the panel started";
        return false;
    }
    if (!devicePointer || !contextPointer) {
        why = "Qt Quick gave no Direct3D 11 device or context";
        return false;
    }
    d.device = static_cast<ID3D11Device*>(devicePointer);            // AddRef
    d.context = static_cast<ID3D11DeviceContext*>(contextPointer);   // AddRef

    // The device Qt really made: its card's id must be the 3D view's, and it must be hardware. Read back and
    // compared; no other card is tried (TW1).
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter1> adapter1;
    DXGI_ADAPTER_DESC1 description {};
    if (FAILED(d.device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) || FAILED(adapter.As(&adapter1)) ||
        FAILED(adapter1->GetDesc1(&description))) {
        stop();
        why = "the graphics card of the panel's Direct3D device could not be read back";
        return false;
    }
    d.luid = description.AdapterLuid;
    d.vendorId = description.VendorId;
    d.deviceId = description.DeviceId;
    d.creationFlags = d.device->GetCreationFlags();
    if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
        stop();
        why = "the panel's Direct3D device is on a software card";
        return false;
    }
    if ((uint32_t)description.AdapterLuid.LowPart != wantedLow || (int32_t)description.AdapterLuid.HighPart != wantedHigh) {
        stop();
        why = "the panel's Direct3D device is not on the 3D view's graphics card";
        return false;
    }

    // the Direct3D 11.4 fence, on the device Qt made
    if (FAILED(d.device.As(&d.device5)) || FAILED(d.context.As(&d.context4))) {
        stop();
        why = "the panel's Direct3D device has no Direct3D 11.4 fence";
        return false;
    }
    const HRESULT made = d.device5->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(&d.fence));
    if (FAILED(made) || !d.fence) {
        stop();
        why = "the panel's Direct3D fence could not be made";
        return false;
    }
    d.fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d.fenceEvent) {
        stop();
        why = "no event for the panel's Direct3D fence";
        return false;
    }
    d.started = true;
    return true;
}

D3D11PanelGpu::Wait D3D11PanelGpu::waitForGpu(bool (*giveUp)(void* context), void* context) {
    Impl& d = *_impl;
    if (!d.started) {
        return Wait::Failed;
    }
    const UINT64 value = ++d.fenceValue;
    if (FAILED(d.context4->Signal(d.fence.Get(), value)) || FAILED(d.fence->SetEventOnCompletion(value, d.fenceEvent))) {
        return Wait::Failed;
    }
    d.context->Flush();   // the signal itself must reach the GPU
    // The event is auto-reset and ONE event serves every wait: after a wait that timed out, the event may be set
    // later for THAT older value. So a wake is believed only when the fence itself has reached this wait's value;
    // an early wake waits again inside the same time limit.
    const ULONGLONG deadline = GetTickCount64() + (ULONGLONG)GPU_WAIT_MS;
    for (;;) {
        const UINT64 reached = d.fence->GetCompletedValue();
        if (reached == UINT64_MAX) {
            return Wait::Failed;   // the device is gone (the fence answers this value then)
        }
        if (reached >= value) {
            return Wait::Done;
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            return Wait::TimedOut;
        }
        // with a `giveUp` the sleep is cut into slices, and the question is asked only after a slice that ended
        // with the GPU still busy: a healthy wait (a few ms) is one sleep and no question
        const ULONGLONG left = deadline - now;
        const DWORD slice = giveUp ? (DWORD)std::min<ULONGLONG>(left, (ULONGLONG)GIVE_UP_SLICE_MS) : (DWORD)left;
        const DWORD waited = WaitForSingleObject(d.fenceEvent, slice);
        if (waited != WAIT_OBJECT_0 && waited != WAIT_TIMEOUT) {
            return Wait::Failed;
        }
        if (waited == WAIT_TIMEOUT && giveUp && giveUp(context)) {
            return Wait::GivenUp;
        }
    }
}

bool D3D11PanelGpu::deviceRemoved(long& reason) const {
    if (!_impl->device) {
        return false;
    }
    const HRESULT removed = _impl->device->GetDeviceRemovedReason();
    reason = (long)removed;
    return removed != S_OK;
}

void D3D11PanelGpu::stop() {
    Impl& d = *_impl;
    d.started = false;
    d.fence.Reset();
    if (d.fenceEvent) {
        CloseHandle(d.fenceEvent);
        d.fenceEvent = nullptr;
    }
    d.context4.Reset();
    d.device5.Reset();
    d.context.Reset();
    d.device.Reset();
}

bool D3D11PanelGpu::started() const {
    return _impl->started;
}

uint32_t D3D11PanelGpu::vendorId() const {
    return _impl->vendorId;
}

uint32_t D3D11PanelGpu::deviceId() const {
    return _impl->deviceId;
}

uint32_t D3D11PanelGpu::creationFlags() const {
    return _impl->creationFlags;
}

// ---------------------------------------------------------------------------------------------------------------
// The pool
// ---------------------------------------------------------------------------------------------------------------

struct D3D11SurfacePool::Impl {
    Mailbox mailbox;
    const int serial { nextPoolSerial.fetch_add(1) };
    // the start state: MetalSurfacePool's rule (the size first, the state last; one word for the two sides)
    std::atomic<uint64_t> failedSize { 0 };
    std::atomic<int> start { (int)SharedSurfaceSource::Start::Starting };

    uint32_t generation { 0 };        // the panel's thread only: one more at every remake that makes textures
    // A REMAKE WHOSE CLEAR DID NOT FINISH IN TIME (a sick driver: three textures made, GPU_WAIT_MS waited, all thrown
    // away) is not tried again before this tick: without it every size tick would cost a 1 s stall of the panel's
    // thread and three creates (performance's S1). The panel's thread only.
    ULONGLONG noRemakeBefore { 0 };
    // TEXTURES THE VIEW HAS GIVEN BACK after a size change, parked for the panel's thread. The view's thread stores
    // one pointer into an empty place; the panel's thread takes every place's pointer and lets the texture go.
    // The view holds at most Mailbox::MAX_HOLDS pictures of a panel and the panel's thread sweeps at every frame and
    // every new size, so twice that many places are never all taken; if they ever are, the texture is kept (counted).
    static constexpr int PLACES = 2 * Mailbox::MAX_HOLDS;
    std::array<std::atomic<SharedSurface*>, PLACES> parked {};
    // set by the panel's thread as its LAST act (panelThreadEnded): from then on nothing sweeps, and a texture given
    // back goes to the system's pool. Both sides use the default (sequentially consistent) order: the view stores
    // its place and THEN loads this; the panel's thread stores this and THEN sweeps; so one of the two sees the other.
    std::atomic<bool> panelThreadGone { false };
    // true when a texture may sit in a parked place: set by the view's thread AFTER its pointer store, cleared by the
    // panel's thread BEFORE it walks the places (both in the default order), so a texture parked beside a walk is
    // either taken by that walk or leaves the flag set for the next. The frame's-end sweep is ONE LOAD when nothing
    // was given back (the Mac has no such step on a frame's path). The sweeps round a new size, at the close, at the
    // panel's thread's end and in the destructor walk every place whatever the flag says.
    std::atomic<bool> anyParked { false };

    void sweep() {
        for (std::atomic<SharedSurface*>& place : parked) {
            delete place.exchange(nullptr);   // delete of null is nothing
        }
    }

    // the 3D view's thread: one small heap object (the surface's pointers moved into it) and one pointer store
    void park(SharedSurface&& surface) {
        SharedSurface* moved = new SharedSurface(std::move(surface));
        if (panelThreadGone.load()) {
            releaseOnSystemPool(moved);
            return;
        }
        for (std::atomic<SharedSurface*>& place : parked) {
            SharedSurface* expected = nullptr;
            if (place.compare_exchange_strong(expected, moved)) {
                anyParked.store(true);
                if (panelThreadGone.load()) {
                    // the panel's thread ended meanwhile: it may or may not have swept this place
                    SharedSurface* still = place.exchange(nullptr);
                    if (still) {
                        releaseOnSystemPool(still);
                    }
                }
                return;
            }
        }
        // no place free (not expected): kept, never released on this thread
        releasesNotDoneEver.fetch_add(1, std::memory_order_relaxed);
    }

    ~Impl() {
        // THE THREAD: whoever drops the last reference. That is the main thread (the panel's handler is deleted
        // there, after the panel's thread has ended) or the 3D view's thread (its last hold given back after
        // that). Neither may let a texture go, so nothing is released HERE: a place still taken (a view that
        // parked in the instant the panel's thread ended and lost the race both ways cannot happen, see park();
        // this is the belt to that) is handed to the system's pool, as every release after the panel's thread's end.
        // What the MAILBOX itself still holds at this point is only a picture the view never gave back (it went
        // first, at quit): that one is released by the mailbox's own destructor on this thread, as on the Mac.
        for (std::atomic<SharedSurface*>& place : parked) {
            if (SharedSurface* left = place.exchange(nullptr)) {
                releaseOnSystemPool(left);
            }
        }
    }
};

// The main thread, where SharedObject makes the panel's handler.
D3D11SurfacePool::D3D11SurfacePool() : _impl(new Impl) {
    LivePools& pools = livePools();
    std::lock_guard<std::mutex> lock(pools.mutex);
    pools.list.push_back(this);
    pools.most = std::max(pools.most, pools.list.size());
}

// WHICH THREAD: the pool is held by shared_ptr by the handler AND by the view's side (the texture's source, the
// backend's holds), so the LAST let-go, and with it this destructor, can run on the 3D VIEW'S THREAD: that thread then
// takes the live pools' mutex ONCE in the pool's life, for a swap-and-pop, contended only by another pool's making or
// end or by a mark on the main thread.
D3D11SurfacePool::~D3D11SurfacePool() {
    LivePools& pools = livePools();
    std::lock_guard<std::mutex> lock(pools.mutex);
    const auto found = std::find(pools.list.begin(), pools.list.end(), this);
    if (found != pools.list.end()) {
        *found = pools.list.back();
        pools.list.pop_back();
    }
}

void hifi::qml::impl::markAsWorldsPage(const SharedSurfaceSource* source) {
    bool found = false;
    {
        LivePools& pools = livePools();
        std::lock_guard<std::mutex> lock(pools.mutex);
        for (const D3D11SurfacePool* pool : pools.list) {
            if (static_cast<const SharedSurfaceSource*>(pool) == source) {   // the pool's OWN upcast: addresses compared
                pool->_worldsPage.store(true, std::memory_order_release);
                found = true;
                break;
            }
        }
    }
    if (!found) {   // outside the lock
        qCWarning(qmlLogging) << "A world's page could not be marked: its surface is not a live panel's. It is treated as the app's own.";
    }
}

uint64_t D3D11SurfacePool::takeNewMostAlive() {
    LivePools& pools = livePools();
    std::lock_guard<std::mutex> lock(pools.mutex);
    if (pools.most == pools.mostTold) {
        return 0;
    }
    pools.mostTold = pools.most;
    return (uint64_t)pools.most;
}

int D3D11SurfacePool::serial() const {
    return _impl->serial;
}

D3D11SurfacePool::Take D3D11SurfacePool::tryTake(uint32_t& hold, void*& picture) {
    const SharedD3D11Picture* taken = nullptr;
    switch (_impl->mailbox.tryTake(hold, taken)) {
        case Mailbox::Take::Picture:
            picture = (void*)taken;
            return Take::Picture;
        case Mailbox::Take::Busy:
            return Take::Busy;
        case Mailbox::Take::Nothing:
            break;
    }
    return Take::Nothing;
}

bool D3D11SurfacePool::giveBack(uint32_t hold) {
    SharedSurface retired;
    switch (_impl->mailbox.giveBack(hold, retired)) {
        case Mailbox::GiveBack::Busy:
            return false;
        case Mailbox::GiveBack::Retired:
            _impl->park(std::move(retired));
            break;
        case Mailbox::GiveBack::Free:
        case Mailbox::GiveBack::Unknown:   // counted by the mailbox; nothing changed
            break;
    }
    return true;
}

SharedSurfaceSource::Start D3D11SurfacePool::startState(int& failedWidth, int& failedHeight) const {
    const Start state = (Start)_impl->start.load(std::memory_order_acquire);
    if (state == Start::Failed) {
        const uint64_t size = _impl->failedSize.load(std::memory_order_relaxed);
        failedWidth = (int)(size >> 32);
        failedHeight = (int)(size & 0xffffffffu);
    }
    return state;
}

void D3D11SurfacePool::setStartFailed(const QSize& size) {
    _impl->failedSize.store(((uint64_t)(uint32_t)size.width() << 32) | (uint32_t)size.height(), std::memory_order_relaxed);
    _impl->start.store((int)Start::Failed, std::memory_order_release);
}

void D3D11SurfacePool::setStarted() {
    _impl->start.store((int)Start::Started, std::memory_order_release);
}

bool D3D11SurfacePool::canStartFrame() const {
    return _impl->mailbox.canStartFrame();
}

void D3D11SurfacePool::frameStarted() {
    _impl->mailbox.frameStarted();
}

bool D3D11SurfacePool::remake(D3D11PanelGpu& gpu, const QSize& pixelSize, const char*& why) {
    // the size is tested before anything is made: a side over the cap or the device's limit makes nothing
    if (!panelSurfaceSizeAllowed(pixelSize.width(), pixelSize.height(), D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)) {
        why = "the panel's size is zero or over the largest a panel may have";
        return false;
    }
    D3D11PanelGpu::Impl& d = *gpu.impl();
    if (!d.started) {
        why = "the panel's Direct3D device has not started";
        return false;
    }
    _impl->sweep();   // what the view gave back of an older size goes first
    if (_impl->noRemakeBefore != 0 && GetTickCount64() < _impl->noRemakeBefore) {
        remakesHeldOffEver.fetch_add(1, std::memory_order_relaxed);
        why = "a clear of new shared textures did not finish lately; not tried again yet";
        return false;
    }
    const uint32_t generation = _impl->generation + 1;

    // If anything below fails, `made` goes out of scope and what was made so far is released (its handles closed),
    // here on the panel's thread; the mailbox is not touched.
    Three made;
    for (int i = 0; i < Mailbox::COUNT; ++i) {
        D3D11_TEXTURE2D_DESC description {};
        description.Width = (UINT)pixelSize.width();
        description.Height = (UINT)pixelSize.height();
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = PICTURE_FORMAT;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        // shared by an NT handle, and NO keyed mutex (the paper's choice; both laptop cards took the pair in the lab)
        description.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(d.device->CreateTexture2D(&description, nullptr, &texture)) || !texture) {
            why = "a shared texture could not be made";
            return false;
        }
        // each new texture gets its first contents from one clear, before anything draws into it, copies from it or
        // shows it: never per frame, never per reuse
        {
            ComPtr<ID3D11RenderTargetView> view;
            if (FAILED(d.device->CreateRenderTargetView(texture.Get(), nullptr, &view)) || !view) {
                why = "a new shared texture could not be cleared";
                return false;
            }
            const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            d.context->ClearRenderTargetView(view.Get(), clear);
        }
        // its handle: no name, no security attributes (so not inheritable), read access first
        ComPtr<IDXGIResource1> resource;
        if (FAILED(texture.As(&resource))) {
            why = "a shared texture gave no handle";
            return false;
        }
        HANDLE handle = nullptr;
        HRESULT shared = resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ, nullptr, &handle);
        if (FAILED(shared) || !handle) {
            // security's ruling for the lab, kept: read + write is accepted when read-only is refused
            handle = nullptr;
            shared = resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &handle);
        }
        if (FAILED(shared) || !handle) {
            why = "a shared texture gave no handle";
            return false;
        }
        // from here the handle has an owner on every path: the picture, then the surface
        SharedD3D11Picture* picture = new SharedD3D11Picture;
        picture->ntHandle = (void*)handle;
        picture->serial = nextPictureSerial.fetch_add(1, std::memory_order_relaxed);
        picture->generation = generation;
        picture->width = (uint32_t)pixelSize.width();
        picture->height = (uint32_t)pixelSize.height();
        picture->dxgiFormat = (uint32_t)PICTURE_FORMAT;
        picture->adapterLuidLow = (uint32_t)d.luid.LowPart;
        picture->adapterLuidHigh = (int32_t)d.luid.HighPart;
        // the render target names the texture (Qt takes no reference of its own): made before the texture's one
        // reference moves into the surface, which then keeps it alive for as long as the target is used
        const QQuickRenderTarget target = QQuickRenderTarget::fromD3D11Texture(texture.Get(), (uint)PICTURE_FORMAT, pixelSize, 1);
        made[i] = SharedSurface(std::move(texture), picture, target);
        // every handle is held to the rule, not the first only: readable flags, and NOT inheritable
        DWORD flags = 0;
        if (!GetHandleInformation(handle, &flags) || (flags & HANDLE_FLAG_INHERIT)) {
            why = "a shared texture's handle is inheritable or could not be read";
            return false;
        }
        // security's MUST 1 for the lab, kept: a texture shared by NT handle must have NO legacy (global) share
        // handle beside it. The older call is asked only to read its answer: refused or null is the wanted answer.
        // A real one is never used and never closed (it is not a kernel handle of this process).
        HANDLE legacy = nullptr;
        if (SUCCEEDED(resource->GetSharedHandle(&legacy)) && legacy) {
            why = "a shared texture also has a legacy share handle";
            return false;
        }
    }
    // the three textures and their clears reach the GPU, with ONE wait on the panel's own thread, before another
    // device can open a handle (the wait's own Flush, after its fence signal, carries them: no second Flush here)
    if (gpu.waitForGpu() != D3D11PanelGpu::Wait::Done) {
        // textures whose clear did not finish are never used; and no remake is tried for REMAKE_RETRY_MS
        _impl->noRemakeBefore = GetTickCount64() + REMAKE_RETRY_MS;
        why = "the new shared textures' clear did not finish";
        return false;
    }
    _impl->noRemakeBefore = 0;
    _impl->generation = generation;   // only a set that was made and cleared counts as a generation

    Three dropped;
    _impl->mailbox.remake(std::move(made), dropped);
    if (_impl->mailbox.closed()) {
        // the panel was closed meanwhile: the mailbox took nothing in, and `dropped` holds the new three
        why = "the panel has closed";
        return false;
    }
    return true;   // `dropped` (the size before, but for what the 3D view holds) is released here, on the panel's thread
}

void D3D11SurfacePool::retireAll() {
    Three dropped;
    _impl->mailbox.retireAll(dropped);
    _impl->sweep();
}

void D3D11SurfacePool::close() {
    Three dropped;
    _impl->mailbox.close(dropped);
    _impl->sweep();
}

void D3D11SurfacePool::sweep() {
    if (!_impl->anyParked.load()) {
        return;
    }
    _impl->anyParked.store(false);   // BEFORE the walk (see anyParked)
    _impl->sweep();
}

void D3D11SurfacePool::panelThreadEnded() {
    _impl->panelThreadGone.store(true);
    _impl->sweep();
}

bool D3D11SurfacePool::ready() const {
    return _impl->mailbox.ready();
}

int D3D11SurfacePool::acquire() {
    return _impl->mailbox.acquire();
}

const QQuickRenderTarget& D3D11SurfacePool::target(int index) const {
    return _impl->mailbox.drawing(index).target();
}

void D3D11SurfacePool::unused(int index) {
    _impl->mailbox.unused(index);
}

void D3D11SurfacePool::publish(int index) {
    _impl->mailbox.publish(index);
}

// (the panel's thread: its handler calls this when the panel is paused or goes back to the spare panels.) Also lets
// go what the view gave back of an older size: a spare panel holds no old-size texture (performance's S2).
void D3D11SurfacePool::dropUnfetched() {
    _impl->mailbox.dropUnfetched();
    _impl->sweep();
}

void D3D11SurfacePool::frameEnded() {
    _impl->mailbox.frameEnded();
}

uint64_t D3D11SurfacePool::texturesMade() {
    return madeEver.load(std::memory_order_relaxed);
}

uint64_t D3D11SurfacePool::texturesReleased() {
    return releasedEver.load(std::memory_order_relaxed);
}

uint64_t D3D11SurfacePool::handlesClosed() {
    return handlesClosedEver.load(std::memory_order_relaxed);
}

uint64_t D3D11SurfacePool::releasesNotDone() {
    return releasesNotDoneEver.load(std::memory_order_relaxed);
}

uint64_t D3D11SurfacePool::remakesHeldOff() {
    return remakesHeldOffEver.load(std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------------------------------------------
// The panel's render handler (the twin of MetalRenderHandler, MetalSurfaces.mm)
// ---------------------------------------------------------------------------------------------------------------
//
// THE SAME AS THE MAC'S: the four events and the fifth (drop the picture nobody fetched); the main thread's three
// calls (canStartFrame, frameStarted, takeRetrySync: loads and one store, no lock); the frame-in-flight gate (the
// mailbox's); a new size: frames held off FIRST, the main thread let go, then the remake, at most one in 100 ms
// (RemakeFloor); the parked sizes (PanelParkedSize); the one-at-a-time lock round render(); failForLife's line.
// NOT THE SAME, four things:
//   (1) THE WAIT FOR THE GPU IS OURS. Qt's Direct3D end-of-frame flushes and does not wait, so after endFrame() the
//       panel's thread waits on its fence (D3D11PanelGpu::waitForGpu, at most GPU_WAIT_MS) and publishes only then.
//       THE SYNC IS LET GO BEFORE THAT WAIT: the main thread is woken inside preRender(), as on the Mac and with
//       OpenGL, and render(), endFrame() and the wait all come after it. Nothing of SharedObject's is held across
//       the wait: not its mutex, not the one-at-a-time lock.
//   (2) A WAIT THAT DOES NOT END gives that frame up (the picture is not published, the texture goes back as unused,
//       counted). The next frame draws over it. Nothing waits twice.
//   (3) THE DEVICE REMOVED (a driver update, the laptop switching cards): the panel draws no more frames and KEEPS
//       ITS LAST PICTURE (its start state is not changed to Failed, its pool is not closed), one log line, and the
//       process is told ONCE through a function the app names at start. What the app does then is not in this file.
//   (4) THE END, on the panel's own thread, in this order: one last wait for the GPU when work may still be on it;
//       the render target taken off Qt's window; the pool closed (its textures let go while the device lives); our
//       references to Qt's device let go; Qt's renderer invalidated; and LAST the pool is told the panel's thread
//       has ended (from then a texture the view gives back goes to the system's pool).
// PER FRAME of a panel, on the panel's own thread, more than the Mac has: the fence wait, and AT THE FRAME'S END one
// sweep of the parked places (one load when nothing is parked). The sweep is NEVER made while the main thread stands
// in a sync: it runs after frameEnded(), on every way out of the frame, when the main thread has long been let go.
// On the main thread's timer and at the view's frame start: NOTHING new.

namespace {
const int WAIT_TIMEOUTS_IN_A_ROW = 3;      // a sick driver: one drawn-and-thrown-away frame a second for good otherwise
const qint64 HOLD_AFTER_TIMEOUTS_MS = 5000;
// one more event than OffscreenEvent's four, this handler's own: "drop the picture nobody fetched" (paused())
const QEvent::Type DROP_UNFETCHED_EVENT = static_cast<QEvent::Type>(OffscreenEvent::Quit + 1);
std::atomic<void (*)(long)> deviceRemovedHandler { nullptr };
std::atomic_flag deviceRemovedTold = ATOMIC_FLAG_INIT;
// the hold begun this many times with no picture published between: the waiting ends (stoppedAnswering)
const int HOLDS_WITH_NO_PICTURE_BEFORE_THE_END = 2;
std::atomic<void (*)()> stoppedAnsweringHandler { nullptr };
std::atomic_flag stoppedAnsweringTold = ATOMIC_FLAG_INIT;
}

void hifi::qml::impl::setPanelStoppedAnsweringHandler(void (*handler)()) {
    stoppedAnsweringHandler.store(handler);
}

void hifi::qml::impl::setPanelDeviceRemovedHandler(void (*handler)(long reason)) {
    deviceRemovedHandler.store(handler);
}

struct D3D11RenderHandler::Impl {
    D3D11PanelGpu gpu;                 // the panel's thread's alone
    QSize pixelSize;                   // the size the textures were last made, or tried, at
    RemakeFloor floor;
    QElapsedTimer clock;
    bool initialized { false };
    bool wakePending { false };
    bool closed { false };
    bool firstPicture { false };
    bool deviceGone { false };
    bool stoppedAnswering { false };   // the waiting was ended; no frame is drawn any more
    int holdsWithNoPicture { 0 };      // holds begun since the last published picture
    // THE GPU IS KNOWN IDLE: set when a wait ended Done (a published frame, a made set of textures), cleared where
    // work is issued (a frame's begin, a remake's start). The quit skips its wait when it is set (performance's H1).
    bool gpuIdle { false };
    qint64 quitWaitNs { -1 };          // -1: the quit's wait was not made; else how long it took (nanoseconds)
    const char* quitWaitWhy { "idle" }; // why it was not made: idle | the device is gone | the last wait timed out
    qint64 quitToEndNs { -1 };         // from the Quit event's arrival to this thread's last line (the main thread
                                       // stands in SharedObject::destroy's wait for all of it)
    bool lastWaitTimedOut { false };   // the newest GPU wait did not end in GPU_WAIT_MS
    int waitTimeoutsInARow { 0 };
    qint64 holdFramesUntilMs { 0 };    // after WAIT_TIMEOUTS_IN_A_ROW time-outs: no frame is drawn before this clock time
    bool heldSyncOwed { false };       // a frame with a sync arrived while held: asked again when the hold ends
    uint64_t framesHeldAfterTimeouts { 0 };
    uint64_t framesDrawn { 0 };
    uint64_t framesGivenUp { 0 };
    uint64_t gpuWaitsTimedOut { 0 };   // frames given up because the fence did not come in GPU_WAIT_MS
    uint64_t sizesTried { 0 };
    uint64_t sizesFailed { 0 };
};

D3D11RenderHandler::D3D11RenderHandler(SharedObject* shared, QThread* targetThread) :
    _shared(shared), _pool(std::make_shared<D3D11SurfacePool>()), _impl(new Impl) {
    _impl->clock.start();
    moveToThread(targetThread);
}

// The main thread, after the panel's thread has ended (SharedObject::destroy waits for it). One line a panel, behind
// the developer log switch; numbers only, and whose page it was: 'a world's page' or 'the app's own' (the mark, seen).
D3D11RenderHandler::~D3D11RenderHandler() {
    const uint64_t mostAlive = D3D11SurfacePool::takeNewMostAlive();
    qCDebug(qmlLogging).nospace() << "Panel " << _pool->serial()
                                  << (_pool->worldsPage() ? " (a world's page)" : " (the app's own)")
                                  << " at its end: frames started " << _framesStarted
                                  << ", started while failed " << _framesStartedWhileFailed << ", drawn "
                                  << _impl->framesDrawn << ", given up " << _impl->framesGivenUp << " (of them "
                                  << _impl->gpuWaitsTimedOut << " at the GPU wait), sizes tried " << _impl->sizesTried
                                  << ", sizes with no textures " << _impl->sizesFailed << ", remakes held off "
                                  << D3D11SurfacePool::remakesHeldOff() << ", releases not done "
                                  << D3D11SurfacePool::releasesNotDone() << " (all panels); frames held after GPU-wait "
                                  << "time-outs " << _impl->framesHeldAfterTimeouts << "; the end's GPU wait "
                                  << (_impl->quitWaitNs < 0 ? QStringLiteral("skipped (") + QLatin1String(_impl->quitWaitWhy) + QStringLiteral(")")
                                                            : QString::number(_impl->quitWaitNs / 1.0e6, 'f', 2) + QStringLiteral(" ms"))
                                  << "; Quit to the thread's end " << QString::number(_impl->quitToEndNs / 1.0e6, 'f', 2) << " ms"
                                  << (mostAlive ? QStringLiteral("; most panels alive at one time so far ") + QString::number(mostAlive)
                                                : QString());
}

bool D3D11RenderHandler::prepareWindow(QQuickWindow* window) {
    uint32_t low = 0;
    int32_t high = 0;
    if (!window || !panelsAdapter(low, high)) {
        return false;
    }
    // Qt makes the device itself, on the panel's thread, at initialize(); here it is only told WHICH card
    window->setGraphicsDevice(QQuickGraphicsDevice::fromAdapter(low, high));
    return true;
}

bool D3D11RenderHandler::canStartFrame() const {
    if (!_parked.allowsFrame()) {
        return false;
    }
    if (_holdFrames.load(std::memory_order_acquire)) {
        return false;
    }
    return _pool->canStartFrame();
}

void D3D11RenderHandler::frameStarted() {
    _pool->frameStarted();
    ++_framesStarted;
    const PanelParkedSize::State failed = _parked.state();
    if (failed == PanelParkedSize::FAILED_FOR_LIFE || failed == PanelParkedSize::FAILED_AT_SIZE) {
        ++_framesStartedWhileFailed;
    }
}

bool D3D11RenderHandler::takeRetrySync() {
    return _retrySync.load(std::memory_order_acquire) && _retrySync.exchange(false);
}

void D3D11RenderHandler::paused() {
    QCoreApplication::postEvent(this, new QEvent(DROP_UNFETCHED_EVENT));
}

bool D3D11RenderHandler::event(QEvent* e) {
    switch (static_cast<int>(e->type())) {
        case OffscreenEvent::Initialize:
            onInitialize();
            return true;
        case OffscreenEvent::Render:
            qmlRender(false);
            return true;
        case OffscreenEvent::RenderSync:
            qmlRender(true);
            return true;
        case OffscreenEvent::Quit:
            onQuit();
            return true;
        case DROP_UNFETCHED_EVENT:
            if (!_impl->closed) {
                _pool->dropUnfetched();   // also lets go what the view gave back of an older size
            }
            return true;
        default:
            break;
    }
    return QObject::event(e);
}

void D3D11RenderHandler::letMainGo() {
    QMutexLocker lock(&_shared->_mutex);
    _shared->wake();
}

void D3D11RenderHandler::failForLife(const char* why) {
    _pool->setStartFailed(_shared->getSize());
    _parked.failedForLife();
    qCWarning(qmlLogging).nospace() << "Panel " << _pool->serial() << " could not start: " << why << ". It draws nothing.";
}

// The panel's Direct3D device was removed AFTER the panel had started: no more frames, the last picture stays.
void D3D11RenderHandler::deviceGone(long reason) {
    if (_impl->deviceGone) {
        return;
    }
    _impl->deviceGone = true;
    _parked.failedForLife();   // the tick's one load: no frame is started any more. The start state is NOT changed.
    qCWarning(qmlLogging).nospace() << "Panel " << _pool->serial() << " lost its graphics device (reason 0x"
                                    << Qt::hex << (quint32)reason << Qt::dec << "). It keeps its last picture.";
    if (!deviceRemovedTold.test_and_set()) {
        if (void (*told)(long) = deviceRemovedHandler.load()) {
            told(reason);
        }
    }
}

// The hold after time-outs has begun a second time with no picture published between: this panel's GPU work
// does not come back. No more frames here either way (the tick's one load, as for a removed device).
//   A PANEL MARKED AS A WORLD'S PAGE ENDS ALONE: its start state becomes Failed, so the 3D side shows the card it
//   has for a panel that could not start, in place of a page that looks alive and is not; one line; nobody is told.
//   The mark is read HERE, at the end, so a mark set any time before it counts.
//   ANY OTHER PANEL is the app's own: its last picture stays and the app is told, once a process.
void D3D11RenderHandler::stoppedAnswering() {
    if (_impl->stoppedAnswering || _impl->deviceGone) {
        return;
    }
    _impl->stoppedAnswering = true;
    _parked.failedForLife();
    if (_pool->worldsPage()) {
        _impl->firstPicture = false;
        _pool->setStartFailed(_shared->getSize());
        qCWarning(qmlLogging).nospace() << "Panel " << _pool->serial() << " (a world's page) stopped answering: its "
                                        << "graphics work timed out again and again. It is closed; nothing else is.";
        return;
    }
    qCWarning(qmlLogging).nospace() << "Panel " << _pool->serial() << " stopped answering: its graphics work timed "
                                    << "out again and again. It keeps its last picture.";
    if (!stoppedAnsweringTold.test_and_set()) {
        if (void (*told)() = stoppedAnsweringHandler.load()) {
            told();
        }
    }
}

void D3D11RenderHandler::onInitialize() {
    if (_shared->isQuit()) {
        return;
    }
    // the window was told its card on the main thread (prepareWindow); Qt makes its Direct3D 11 device here
    if (!_shared->_renderControl->initialize()) {
        failForLife("Qt Quick did not start");
        return;
    }
    QSGRendererInterface* renderer = _shared->_quickWindow->rendererInterface();
    if (!renderer || renderer->graphicsApi() != QSGRendererInterface::Direct3D11) {
        failForLife("Qt Quick is not drawing with Direct3D 11");
        return;
    }
    const char* why = "";
    if (!_impl->gpu.start(renderer->getResource(_shared->_quickWindow, QSGRendererInterface::DeviceResource),
                          renderer->getResource(_shared->_quickWindow, QSGRendererInterface::DeviceContextResource), why)) {
        failForLife(why);
        return;
    }
    // once a panel, behind the developer log switch: numbers only, never the card's name
    qCDebug(qmlLogging).nospace() << "Panel " << _pool->serial() << " draws with Direct3D 11 on card vendor 0x" << Qt::hex
                                  << _impl->gpu.vendorId() << " device 0x" << _impl->gpu.deviceId() << ", creation flags 0x"
                                  << _impl->gpu.creationFlags() << Qt::dec;
    _impl->initialized = true;
}

void D3D11RenderHandler::scheduleRemake() {
    const qint64 wait = _impl->floor.waitMs(_impl->clock.elapsed());
    if (wait <= 0) {
        remakeNow();
        return;
    }
    if (_impl->wakePending) {
        return;
    }
    _impl->wakePending = true;
    QTimer::singleShot((int)wait, Qt::PreciseTimer, this, [this] {
        _impl->wakePending = false;
        if (!_impl->closed) {
            remakeNow();
        }
    });
}

void D3D11RenderHandler::remakeNow() {
    const uint32_t change = _parked.changeNow();   // BEFORE the sizes, as on the Mac
    const QSize size = _shared->getSize();
    const QSize pixelSize = _shared->getPixelSize();
    _shared->_quickWindow->setRenderTarget(QQuickRenderTarget());   // before any texture is let go
    _pool->retireAll();                                             // the size before goes FIRST
    _impl->pixelSize = pixelSize;
    if (pixelSize.isEmpty()) {
        _parked.park(PanelParkedSize::EMPTY_SIZE, change);
    } else {
        ++_impl->sizesTried;
        const char* why = "";
        _impl->gpuIdle = false;
        const bool made = _pool->remake(_impl->gpu, pixelSize, why);   // its one GPU wait is here, on this thread
        _impl->gpuIdle = made;   // a made set was waited for (Done); a failed one may have left work issued
        _impl->floor.made(_impl->clock.elapsed());
        if (made) {
            _parked.made();
            _retrySync.store(true, std::memory_order_release);
        } else {
            _impl->firstPicture = false;
            _pool->setStartFailed(size);
            _parked.park(PanelParkedSize::FAILED_AT_SIZE, change);
            if (++_impl->sizesFailed == 1) {
                qCWarning(qmlLogging).nospace()
                    << "Panel " << _pool->serial() << " has no shared surfaces at " << pixelSize.width() << "x"
                    << pixelSize.height() << ": " << why << ". Later sizes that fail are counted, not logged.";
            }
            long reason = 0;
            if (_impl->gpu.deviceRemoved(reason)) {
                deviceGone(reason);
            }
        }
    }
    _holdFrames.store(false, std::memory_order_release);   // LAST
}

// THE WAKE, PATH BY PATH (physics' MUST). The main thread posts a RenderSync HOLDING the panel's lock and
// then waits on it with no time limit (SharedObject::onRender); every wake below is made under that same lock
// (letMainGo, SharedObject::preRender), so a wake cannot come before the wait and be lost. A frame that came with a
// sync wakes the main thread on EVERY way through this function, and always BEFORE any wait for the GPU:
//   after Quit ......................... the first return below
//   not started / device lost / the waiting was ended ('stopped answering') ... the second return
//   a new size: new surfaces are to be made ... woken BEFORE the re-make is scheduled; while they are made the tick
//                                        posts nothing (canStartFrame answers false while _holdFrames), and a sync
//                                        already queued is handled, and woken, when the re-make returns
//   nothing to draw (parked) ........... woken, return
//   held after GPU-wait time-outs ...... woken, the sync is owed and asked again when the hold ends
//   no free surface .................... woken, the sync is asked again
//   a frame is drawn ................... SharedObject::preRender wakes: at once when the panel is paused, else
//                                        right after Qt's sync; the draw and OUR wait for the GPU come after it
// What stays untimed, said so: the time from the post to this function's start (this thread ending an earlier
// frame: at most one GPU wait, GPU_WAIT_MS, or one re-make of the surfaces), and Qt's own sync.
void D3D11RenderHandler::qmlRender(bool sceneGraphSync) {
    // however this frame ends, the main thread may start the next; and only THEN, with the main thread let go on
    // every path (the sync's wake or letMainGo came before any return), what the view gave back of an older size
    // is let go
    struct FrameEnd {
        D3D11SurfacePool& pool;
        bool sweepToo { false };
        ~FrameEnd() {
            pool.frameEnded();
            if (sweepToo) {
                pool.sweep();
            }
        }
    } frameEnd { *_pool };
    if (_shared->isQuit()) {
        // NO SWEEP on this way out: after onQuit this object lives on the MAIN thread, and a Render event still
        // queued then is delivered there. No texture is ever let go on the main thread, by this line and not only
        // by the pool holding nothing parked then.
        // A frame that came with a sync wakes the main thread on this way out too. By reading it has no
        // waiter here (the quit flag is set only in SharedObject::destroy, under the panel's lock, on the thread
        // that would be waiting), and a wake with no waiter does nothing; the line makes 'every path wakes' true
        // without that argument. The panel's lock is still alive here: isQuit() above has just taken it.
        if (sceneGraphSync) {
            letMainGo();
        }
        return;
    }
    frameEnd.sweepToo = true;   // from here this call is on the panel's own thread, with its device alive
    if (!_impl->initialized || _impl->deviceGone || _impl->stoppedAnswering) {
        if (sceneGraphSync) {
            letMainGo();
        }
        return;
    }
    const uint32_t change = _parked.changeNow();
    const bool sizeIsNew = _shared->getPixelSize() != _impl->pixelSize;
    const PanelParkedSize::Frame frame = _parked.frameArrived(change, sizeIsNew, _pool->ready());
    if (frame == PanelParkedSize::Frame::NewSize) {
        _holdFrames.store(true, std::memory_order_release);
        if (sceneGraphSync) {
            letMainGo();
        }
        scheduleRemake();
        return;
    }
    if (frame == PanelParkedSize::Frame::Nothing) {
        if (sceneGraphSync) {
            letMainGo();
        }
        return;
    }
    if (_impl->holdFramesUntilMs != 0) {
        // held after GPU-wait time-outs in a row: nothing is drawn; a sync that came with this frame is asked again
        // when the hold ends (the single-shot timer set where the hold began)
        if (_impl->clock.elapsed() < _impl->holdFramesUntilMs) {
            ++_impl->framesHeldAfterTimeouts;
            _shared->_lastRenderTime = usecTimestampNow();   // a held frame is paced at the panel's cap
            if (sceneGraphSync) {
                _impl->heldSyncOwed = true;
                letMainGo();
            }
            return;
        }
        _impl->holdFramesUntilMs = 0;
    }
    const int index = _pool->acquire();
    if (index < 0) {
        ++_impl->framesGivenUp;
        if (sceneGraphSync) {
            _retrySync.store(true, std::memory_order_release);
            letMainGo();
        }
        return;
    }
    // The rate gate's stamp is the frame's START time, taken here and assigned only once the draw has
    // happened (below), never after the GPU wait
    const quint64 frameStartUsec = usecTimestampNow();
    _shared->_quickWindow->setRenderTarget(_pool->target(index));
    const bool idleBefore = _impl->gpuIdle;
    _impl->gpuIdle = false;   // work is issued from here
    _shared->_renderControl->beginFrame();
    // THE SYNC, and the main thread's wake inside it, as with OpenGL and on the Mac. FROM HERE the main thread is
    // free: everything below (the draw, Qt's flush, OUR WAIT FOR THE GPU) is this thread's alone.
    const bool rendered = _shared->preRender(sceneGraphSync);
    if (rendered) {
        static std::mutex oneAtATime;   // one panel renders at a time, as the OpenGL handler's lock round render()
        std::lock_guard<std::mutex> lock(oneAtATime);
        _shared->_renderControl->render();
    }
    _shared->_renderControl->endFrame();   // Qt flushes here and does NOT wait
    if (!rendered) {
        _pool->unused(index);
        // NOTHING WAS DRAWN. preRender answers false in two cases (SharedObject.cpp:452-474): the panel is PAUSED
        // (no sync was run, nothing was issued: an empty frame began and ended), or a sync ran and said no (it may
        // have issued uploads). In the paused case the flag goes back to what it was before this frame: a paused
        // or spare panel is exactly the one that gets closed, and its close must not make a GPU wait on the main
        // thread's time (performance's H1-b). Paused is known for sure when the frame came with no sync; with a
        // sync it is read under the panel's lock (if the pause came just after a sync that said no, the flag is
        // put back with a few uploads still in flight: the quit's wait is then skipped, which costs nothing but
        // the wait: Direct3D lets objects go with work in flight by itself).
        bool paused = !sceneGraphSync;
        if (!paused) {
            QMutexLocker lock(&_shared->_mutex);
            paused = _shared->_paused;
        }
        if (paused) {
            _impl->gpuIdle = idleBefore;
        }
        return;
    }
    // The draw happened: the rate gate measures from this frame's start, whatever the wait below does
    // (a frame given up at the wait has moved the stamp, as the OpenGL handler's frame with a slow fence does)
    _shared->_lastRenderTime = frameStartUsec;
    // nothing is published before the whole draw has finished on the GPU: the wait is ours, outside every lock
    // THE QUIT IS NOTICED INSIDE THE WAIT (asked only after 10 ms with the GPU still busy, then every 10 ms): the main
    // thread stands in SharedObject::destroy's wait for this thread once it has asked the panel to quit, and the time
    // BEFORE the Quit event is handled is the main thread's too (physics, 19:05 11-24)
    const D3D11PanelGpu::Wait waited = _impl->gpu.waitForGpu(
        [](void* shared) { return static_cast<SharedObject*>(shared)->isQuit(); }, _shared);
    if (waited == D3D11PanelGpu::Wait::GivenUp) {
        _pool->unused(index);            // the panel is going: not published, nothing counted as a fault
        _impl->lastWaitTimedOut = true;  // the end must not wait for the same work again
        return;
    }
    if (waited != D3D11PanelGpu::Wait::Done) {
        _pool->unused(index);            // not published; a later frame draws over it
        ++_impl->framesGivenUp;
        _impl->lastWaitTimedOut = waited == D3D11PanelGpu::Wait::TimedOut;
        if (waited == D3D11PanelGpu::Wait::TimedOut) {
            ++_impl->gpuWaitsTimedOut;
            if (++_impl->waitTimeoutsInARow >= WAIT_TIMEOUTS_IN_A_ROW) {
                // no frame for HOLD_AFTER_TIMEOUTS_MS; ONE single-shot timer on this thread ends the hold's debt
                _impl->waitTimeoutsInARow = 0;
                if (++_impl->holdsWithNoPicture >= HOLDS_WITH_NO_PICTURE_BEFORE_THE_END) {
                    // Six time-outs and a 5 s hold with nothing published: the waiting ends. No hold,
                    // no retry: the panel draws no more frames. (Not when the device is gone: that is the card's
                    // own report, made below as before.)
                    long gone = 0;
                    if (_impl->gpu.deviceRemoved(gone)) {
                        deviceGone(gone);
                    } else {
                        stoppedAnswering();
                    }
                    return;
                }
                _impl->holdFramesUntilMs = _impl->clock.elapsed() + HOLD_AFTER_TIMEOUTS_MS;
                QTimer::singleShot((int)HOLD_AFTER_TIMEOUTS_MS, Qt::CoarseTimer, this, [this] {
                    if (!_impl->closed && _impl->heldSyncOwed) {
                        _impl->heldSyncOwed = false;
                        _retrySync.store(true, std::memory_order_release);
                    }
                });
            }
        }
        long reason = 0;
        if (_impl->gpu.deviceRemoved(reason)) {
            deviceGone(reason);
        } else if (sceneGraphSync) {
            // the scene was synced but its picture never published: a STILL panel gets no next frame by itself, so
            // the sync is asked again (physics, 18:58 11-24). Not after a removed device: no frame starts then.
            _retrySync.store(true, std::memory_order_release);
        }
        return;
    }
    _impl->gpuIdle = true;            // everything issued so far has finished
    _impl->lastWaitTimedOut = false;
    _impl->waitTimeoutsInARow = 0;
    _impl->holdsWithNoPicture = 0;    // a picture was published
    _pool->publish(index);            // (the rate gate's stamp was assigned after the draw)
    ++_impl->framesDrawn;
    if (!_impl->firstPicture) {
        _impl->firstPicture = true;
        _pool->setStarted();
    }
}

// THE END. The MAIN thread stands in SharedObject::destroy's wait for this thread through ALL of it (SharedObject.cpp
// 266-270 at 5a204944d3), so everything here is the main thread's time too, mid-ride as well. WHAT IS DRIVER WORK
// HERE, against the Mac's handler at the same place:
//   the Mac's end: the render target taken off Qt's window; Qt's renderer invalidated (its Metal objects let go);
//                  the pool closed (up to three shared surfaces let go).
//   Windows, THE SAME IN KIND: the render target off; the pool closed (up to three shared textures let go); Qt's
//                  renderer invalidated (its Direct3D objects let go).
//   Windows, MORE THAN THE MAC: (1) the GPU wait, ONLY when the GPU is not known idle (H1: skipped after a published
//                  frame, a made set, a paused panel's empty frame, a removed device or a timed-out wait; when
//                  made it is clocked and printed, at most GPU_WAIT_MS); (2) up to three NT
//                  handles and the fence's event closed, the fence let go (kernel calls, no GPU work); (3) one last
//                  sweep of what the view gave back of an older size (usually nothing: the frame's end swept it).
// The time from the Quit event to the last line is clocked (one read at each end, nanoseconds) and printed in the panel's
// end line as INFO. THE JUDGED NUMBER of entry 63's close row is the MAIN thread's time of the frame that holds the
// close, read from the frame trace on both sides (performance, 19:03 11-24): the OpenGL handler prints no such time
// and no clock is added to the frozen SharedObject.cpp for it. (The OpenGL handler's end on Windows, for the
// comparison: its context made current, Qt's renderer invalidated, its textures let go: the same in kind.)
void D3D11RenderHandler::onQuit() {
    QElapsedTimer quitClock;
    quitClock.start();
    _impl->closed = true;
    if (_impl->initialized) {
        // THE MAIN THREAD WAITS FOR THIS THREAD at a panel's end (SharedObject::destroy), so this wait is the main
        // thread's too: it is made ONLY when work may still be on the GPU. Every published frame and every made set
        // of textures has waited already (gpuIdle); then nothing is signalled, flushed or waited for here.
        // WHAT THE WAIT BUYS: an orderly end only (the last frame's work finished before its target is let go).
        // Direct3D lets objects go with work in flight by itself, so nothing breaks without it; and after a removed
        // device or a wait that just timed out it cannot help anyone and would cost the main thread up to a second:
        // it is NOT made then (physics' point 3).
        if (_impl->deviceGone) {
            _impl->quitWaitWhy = "the device is gone";
        } else if (_impl->lastWaitTimedOut || _impl->stoppedAnswering) {   // nor after the waiting was ended
            _impl->quitWaitWhy = "the last wait timed out";
        } else if (!_impl->gpuIdle) {
            QElapsedTimer quitWait;
            quitWait.start();
            _impl->gpu.waitForGpu();   // its answer is not used: the end goes on
            _impl->quitWaitNs = quitWait.nsecsElapsed();
        }
        _shared->_quickWindow->setRenderTarget(QQuickRenderTarget());
    }
    // from here a take answers Nothing and no frame starts; the textures go while their device lives
    _pool->close();
    _impl->gpu.stop();             // our references to Qt's device and context, and the fence, BEFORE Qt lets its own go
    if (_impl->initialized) {
        _shared->_renderControl->invalidate();
    }
    _pool->panelThreadEnded();     // LAST of the panel's Direct3D work: later give-backs go to the system's pool
    _impl->quitToEndNs = quitClock.nsecsElapsed();   // read by the destructor on the main thread, after this thread ended
    letMainGo();
    moveToThread(qApp->thread());
    QThread::currentThread()->quit();
}

#endif  // Windows with Qt 6
