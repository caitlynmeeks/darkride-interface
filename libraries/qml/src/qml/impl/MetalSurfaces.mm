//
//  MetalSurfaces.mm
//  libraries/qml/src/qml/impl
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#if !__has_feature(objc_arc)
#error "MetalSurfaces.mm is compiled with -fobjc-arc (libraries/qml/CMakeLists.txt): its Metal objects are let go by scope"
#endif

#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#import <dispatch/dispatch.h>

#include "MetalSurfaces.h"

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <utility>

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QMutexLocker>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtQuick/QQuickRenderTarget>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>

#include <SharedUtil.h>

#include "../Logging.h"
#include "RenderControl.h"
#include "RenderEventHandler.h"   // OffscreenEvent, the four events both handlers take
#include "SharedObject.h"
#include "SurfaceMailbox.h"

using namespace hifi::qml::impl;

namespace {

std::atomic<uint64_t> madeEver { 0 };
std::atomic<uint64_t> releasedEver { 0 };
std::atomic<int> nextSerial { 1 };
std::atomic<uint64_t> releasesNotQueued { 0 };

// Metal has no call that answers a device's largest texture side. Apple's feature tables give 16384 for every Mac
// graphics family Metal runs on (from memory of the tables; not re-read for this file). The panel cap in
// SurfaceMailbox.h is half of it, so the cap is what decides.
const int METAL_MAX_TEXTURE_SIDE = 16384;

// One shared surface: the IOSurface, Qt's device's texture on it and the render target Qt draws into. A MOVE-ONLY
// owner: it is released exactly once, where its last holder lets it go, and that is never under the mailbox's lock
// and never on the 3D view's thread (SurfaceMailbox.h).
struct SharedSurface {
    using Handle = IOSurfaceRef;

    // an empty one is three null pointers: making it, moving from it and destroying it allocate and release nothing
    // (the mailbox makes and destroys empty ones on the 3D view's thread and moves them under its lock)
    SharedSurface() = default;
    SharedSurface(IOSurfaceRef surface, id<MTLTexture> texture, const QQuickRenderTarget& target) :
        _surface(surface), _texture(texture), _target(new QQuickRenderTarget(target)) {
        madeEver.fetch_add(1, std::memory_order_relaxed);
    }
    SharedSurface(const SharedSurface&) = delete;
    SharedSurface& operator=(const SharedSurface&) = delete;
    SharedSurface(SharedSurface&& other) noexcept :
        _surface(other._surface), _texture(other._texture), _target(other._target) {
        other.forget();
    }
    SharedSurface& operator=(SharedSurface&& other) noexcept {
        if (this != &other) {
            release();   // nothing when this one is empty
            _surface = other._surface;
            _texture = other._texture;
            _target = other._target;
            other.forget();
        }
        return *this;
    }
    ~SharedSurface() { release(); }

    Handle handle() const { return _surface; }
    const QQuickRenderTarget& target() const { return *_target; }
    explicit operator bool() const { return _surface != nullptr; }

private:
    // the source of a move owns nothing afterwards: its destructor and a move into it release nothing
    void forget() {
        _surface = nullptr;
        _texture = nil;
        _target = nullptr;
    }
    void release() {
        if (_surface) {
            delete _target;
            _target = nullptr;
            _texture = nil;
            CFRelease(_surface);
            _surface = nullptr;
            releasedEver.fetch_add(1, std::memory_order_relaxed);
        }
    }

    IOSurfaceRef _surface { nullptr };        // owned
    id<MTLTexture> _texture { nil };          // owned: Qt's device's view of the surface
    QQuickRenderTarget* _target { nullptr };  // owned: a pointer, so that an empty or moved-from one holds no Qt object
};

using Mailbox = SurfaceMailbox<SharedSurface>;
using Three = std::array<SharedSurface, Mailbox::COUNT>;

// A surface of an older size, or of a closed panel, that the 3D view has just given back: let go on a system queue
// of the default class. Never on the caller's thread (the 3D view's, at the start of a frame), and never waited for,
// at quit either: a block that has not run when the process ends is simply not run.
// What the caller pays: one small heap object (the surface's three pointers moved into it), one block and one
// enqueue. The surface's ownership passes exactly once, into that object; the block holds only its address and
// deletes it; nothing reads the surface after this call.
// DISPATCH_BLOCK_NO_QOS_CLASS (dispatch/block.h): the block is NOT given the class of the thread that submits it, so
// the release runs at the queue's own class and not at the 3D view's.
void releaseElsewhere(SharedSurface&& surface) {
    SharedSurface* moved = new SharedSurface(std::move(surface));
    dispatch_block_t block = dispatch_block_create(DISPATCH_BLOCK_NO_QOS_CLASS, ^{
        static std::atomic_flag said = ATOMIC_FLAG_INIT;
        if (!said.test_and_set()) {
            // once a session, from the queue's own thread: the class the releases really run at
            qCDebug(qmlLogging) << "Panel surfaces of an older size are released on a system queue of class"
                                << (int)qos_class_self() << "(default is" << (int)QOS_CLASS_DEFAULT << ")";
        }
        delete moved;
    });
    if (!block) {
        // no block could be made (out of memory): the surface is kept, never released on this thread and never
        // handed to the queue as nothing. Counted; said once at quit by the handler's own line.
        releasesNotQueued.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), block);
}

}  // namespace

struct MetalSurfacePool::Impl {
    Mailbox mailbox;
    const int serial { nextSerial.fetch_add(1) };
    // The start state. ORDER: the writer (the panel's render thread, the only one) stores the size FIRST (relaxed)
    // and the state LAST (release); a reader loads the state FIRST (acquire) and the size after it. So a reader that
    // sees Failed sees a size stored before that Failed. The two sides are ONE atomic word (width in the high half,
    // height in the low), so a reader never gets one failure's width with another's height.
    std::atomic<uint64_t> failedSize { 0 };
    std::atomic<int> start { (int)SharedSurfaceSource::Start::Starting };
};

MetalSurfacePool::MetalSurfacePool() : _impl(new Impl) {}

// Whoever drops the last reference: after close() and the 3D view's give-backs nothing is left inside, so no surface
// is released here. A surface the 3D view never gave back (it went first, at quit) is released here.
MetalSurfacePool::~MetalSurfacePool() = default;

int MetalSurfacePool::serial() const {
    return _impl->serial;
}

MetalSurfacePool::Take MetalSurfacePool::tryTake(uint32_t& hold, void*& ioSurface) {
    IOSurfaceRef surface = nullptr;
    switch (_impl->mailbox.tryTake(hold, surface)) {
        case Mailbox::Take::Picture:
            ioSurface = (void*)surface;
            return Take::Picture;
        case Mailbox::Take::Busy:
            return Take::Busy;
        case Mailbox::Take::Nothing:
            break;
    }
    return Take::Nothing;
}

bool MetalSurfacePool::giveBack(uint32_t hold) {
    SharedSurface retired;
    switch (_impl->mailbox.giveBack(hold, retired)) {
        case Mailbox::GiveBack::Busy:
            return false;
        case Mailbox::GiveBack::Retired:
            releaseElsewhere(std::move(retired));
            break;
        case Mailbox::GiveBack::Free:
        case Mailbox::GiveBack::Unknown:   // counted by the mailbox; nothing changed
            break;
    }
    return true;
}

SharedSurfaceSource::Start MetalSurfacePool::startState(int& failedWidth, int& failedHeight) const {
    const Start state = (Start)_impl->start.load(std::memory_order_acquire);
    if (state == Start::Failed) {
        const uint64_t size = _impl->failedSize.load(std::memory_order_relaxed);
        failedWidth = (int)(size >> 32);
        failedHeight = (int)(size & 0xffffffffu);
    }
    return state;
}

void MetalSurfacePool::setStartFailed(const QSize& size) {
    _impl->failedSize.store(((uint64_t)(uint32_t)size.width() << 32) | (uint32_t)size.height(), std::memory_order_relaxed);
    _impl->start.store((int)Start::Failed, std::memory_order_release);
}

void MetalSurfacePool::setStarted() {
    _impl->start.store((int)Start::Started, std::memory_order_release);
}

bool MetalSurfacePool::canStartFrame() const {
    return _impl->mailbox.canStartFrame();
}

void MetalSurfacePool::frameStarted() {
    _impl->mailbox.frameStarted();
}

bool MetalSurfacePool::remake(void* devicePointer, void* queuePointer, const QSize& pixelSize, const char*& why) {
    // the size is tested before anything is made: a side over the cap or the device's limit makes nothing
    if (!panelSurfaceSizeAllowed(pixelSize.width(), pixelSize.height(), METAL_MAX_TEXTURE_SIDE)) {
        why = "the panel's size is zero or over the largest a panel may have";
        return false;
    }
    id<MTLDevice> device = (__bridge id<MTLDevice>)devicePointer;
    id<MTLCommandQueue> commandQueue = (__bridge id<MTLCommandQueue>)queuePointer;
    if (!device || !commandQueue) {
        why = "no Metal device or command queue";
        return false;
    }
    const NSUInteger width = (NSUInteger)pixelSize.width();
    const NSUInteger height = (NSUInteger)pixelSize.height();
    const NSUInteger alignment =
        std::max<NSUInteger>(64, [device minimumLinearTextureAlignmentForPixelFormat:MTLPixelFormatBGRA8Unorm]);
    const size_t bytesPerRow =
        IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, ((width * 4 + alignment - 1) / alignment) * alignment);

    // If anything below fails, `made` goes out of scope and what was made so far is released, here on the panel's
    // thread; the mailbox is not touched.
    Three made;
    id<MTLCommandBuffer> commands = [commandQueue commandBuffer];
    if (!commands) {
        why = "no Metal command buffer for the new surfaces' clear";
        return false;
    }
    for (int i = 0; i < Mailbox::COUNT; ++i) {
        NSDictionary* properties = @{
            (id)kIOSurfaceWidth : @(width),
            (id)kIOSurfaceHeight : @(height),
            (id)kIOSurfaceBytesPerElement : @4,
            (id)kIOSurfaceBytesPerRow : @(bytesPerRow),
            (id)kIOSurfacePixelFormat : @((uint32_t)'BGRA'),
        };
        IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)properties);
        if (!surface) {
            why = "a shared surface could not be made";
            return false;
        }
        MTLTextureDescriptor* descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                              width:width
                                                                                             height:height
                                                                                          mipmapped:NO];
        descriptor.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        // a Mac whose graphics memory is not shared with the processor's (an Intel Mac with its own graphics card)
        // takes the managed mode; no test leg has run on such a Mac
        descriptor.storageMode = device.hasUnifiedMemory ? MTLStorageModeShared : MTLStorageModeManaged;
        id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor iosurface:surface plane:0];
        if (!texture) {
            CFRelease(surface);
            why = "no Metal texture could be made on a shared surface";
            return false;
        }
        made[i] = SharedSurface(surface, texture,
                                QQuickRenderTarget::fromMetalTexture((MTLTexture*)(id)texture, (uint)MTLPixelFormatBGRA8Unorm, pixelSize));

        // each new surface gets its first contents from one render pass's clear, before anything draws into it,
        // copies from it or shows it: never per frame, never per reuse
        MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = texture;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        pass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
        id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
        if (!encoder) {
            why = "a new shared surface could not be cleared";
            return false;
        }
        [encoder endEncoding];
    }
    // the three clears in one command buffer, with one wait, on the panel's own thread
    [commands commit];
    [commands waitUntilCompleted];
    if (commands.status != MTLCommandBufferStatusCompleted) {
        // surfaces whose clear did not complete are never used
        why = "the new shared surfaces' clear did not complete";
        return false;
    }

    Three dropped;
    _impl->mailbox.remake(std::move(made), dropped);
    if (_impl->mailbox.closed()) {
        // the panel was closed meanwhile: the mailbox took nothing in, and `dropped` holds the new three
        why = "the panel has closed";
        return false;
    }
    return true;   // `dropped` (the size before, but for what the 3D view holds) is released here, on the panel's thread
}

void MetalSurfacePool::retireAll() {
    Three dropped;
    _impl->mailbox.retireAll(dropped);
}

void MetalSurfacePool::close() {
    Three dropped;
    _impl->mailbox.close(dropped);
}

bool MetalSurfacePool::ready() const {
    return _impl->mailbox.ready();
}

int MetalSurfacePool::acquire() {
    return _impl->mailbox.acquire();
}

const QQuickRenderTarget& MetalSurfacePool::target(int index) const {
    return _impl->mailbox.drawing(index).target();
}

void MetalSurfacePool::unused(int index) {
    _impl->mailbox.unused(index);
}

void MetalSurfacePool::publish(int index) {
    _impl->mailbox.publish(index);
}

void MetalSurfacePool::dropUnfetched() {
    _impl->mailbox.dropUnfetched();
}

void MetalSurfacePool::frameEnded() {
    _impl->mailbox.frameEnded();
}

uint64_t MetalSurfacePool::surfacesMade() {
    return madeEver.load(std::memory_order_relaxed);
}

uint64_t MetalSurfacePool::surfacesReleased() {
    return releasedEver.load(std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------------------------------------------
// The render handler
// ---------------------------------------------------------------------------------------------------------------

namespace {
// one more event than OffscreenEvent's four, this handler's own: "drop the picture nobody fetched" (paused())
const QEvent::Type DROP_UNFETCHED_EVENT = static_cast<QEvent::Type>(OffscreenEvent::Quit + 1);
}

struct MetalRenderHandler::Impl {
    void* device { nullptr };                    // id<MTLDevice>: Qt's own, from the window's renderer interface; not retained
    void* commandQueue { nullptr };              // id<MTLCommandQueue>: Qt's own for this panel's window (no second queue
                                                 // a panel); used only for the new surfaces' clears, on this thread,
                                                 // between Qt's frames; not retained, forgotten before Qt lets it go
    QSize pixelSize;                             // the size the surfaces were last made, or tried, at
    RemakeFloor floor;
    QElapsedTimer clock;
    bool initialized { false };
    bool wakePending { false };
    bool closed { false };
    bool firstPicture { false };
    uint64_t framesDrawn { 0 };
    uint64_t framesGivenUp { 0 };
    uint64_t sizesTried { 0 };
    uint64_t sizesFailed { 0 };   // tries that made no surfaces; the first is logged, the rest only counted here
};

MetalRenderHandler::MetalRenderHandler(SharedObject* shared, QThread* targetThread) :
    _shared(shared), _pool(std::make_shared<MetalSurfacePool>()), _impl(new Impl) {
    _impl->clock.start();
    moveToThread(targetThread);
}

// The main thread, after the panel's thread has ended (SharedObject::destroy waits for it), so the panel's thread's
// counts are read here without a race. One line a panel, behind the developer log switch; numbers only.
MetalRenderHandler::~MetalRenderHandler() {
    qCDebug(qmlLogging).nospace() << "Panel " << _pool->serial() << " at its end: frames started " << _framesStarted
                                  << ", started while failed " << _framesStartedWhileFailed << ", drawn "
                                  << _impl->framesDrawn << ", given up " << _impl->framesGivenUp << ", sizes tried "
                                  << _impl->sizesTried << ", sizes with no surfaces " << _impl->sizesFailed
                                  << ", surface releases not queued "
                                  << releasesNotQueued.load(std::memory_order_relaxed) << " (all panels)";
}

bool MetalRenderHandler::canStartFrame() const {
    // failed for life: never. Failed (or empty) at a size: nothing until the size changes; then ONE frame
    if (!_parked.allowsFrame()) {
        return false;
    }
    if (_holdFrames.load(std::memory_order_acquire)) {
        return false;
    }
    return _pool->canStartFrame();
}

void MetalRenderHandler::frameStarted() {
    _pool->frameStarted();
    ++_framesStarted;
    const PanelParkedSize::State failed = _parked.state();
    if (failed == PanelParkedSize::FAILED_FOR_LIFE || failed == PanelParkedSize::FAILED_AT_SIZE) {
        ++_framesStartedWhileFailed;   // expected: one for each size change of a panel that failed at a size
    }
}

bool MetalRenderHandler::takeRetrySync() {
    return _retrySync.load(std::memory_order_acquire) && _retrySync.exchange(false);
}

void MetalRenderHandler::paused() {
    QCoreApplication::postEvent(this, new QEvent(DROP_UNFETCHED_EVENT));
}

bool MetalRenderHandler::event(QEvent* e) {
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
                _pool->dropUnfetched();
            }
            return true;
        default:
            break;
    }
    return QObject::event(e);
}

// The main thread waits on the sync's condition holding the panel's lock until it waits; taking the lock first means
// it IS waiting, so the wake cannot come too early and be lost.
void MetalRenderHandler::letMainGo() {
    QMutexLocker lock(&_shared->_mutex);
    _shared->wake();
}

void MetalRenderHandler::failForLife(const char* why) {
    // the size first, the state after it (the pool's order); then this handler's own state for the tick
    _pool->setStartFailed(_shared->getSize());
    _parked.failedForLife();
    qCWarning(qmlLogging).nospace() << "Panel " << _pool->serial() << " could not start: " << why << ". It draws nothing.";
}

void MetalRenderHandler::onInitialize() {
    if (_shared->isQuit()) {
        return;
    }
    // no graphics device is given: Qt makes its own Metal device and command queue, here on the panel's thread
    if (!_shared->_renderControl->initialize()) {
        failForLife("Qt Quick did not start");
        return;
    }
    QSGRendererInterface* renderer = _shared->_quickWindow->rendererInterface();
    if (!renderer || renderer->graphicsApi() != QSGRendererInterface::Metal) {
        failForLife("Qt Quick is not drawing with Metal");
        return;
    }
    // the surfaces' textures must be made on Qt's own device: a texture of another device is refused
    _impl->device = renderer->getResource(_shared->_quickWindow, QSGRendererInterface::DeviceResource);
    if (!_impl->device) {
        failForLife("Qt Quick gave no Metal device");
        return;
    }
    // Qt's own command queue too: the clears of new surfaces are committed and waited for on this thread between
    // Qt's frames, so they need no queue of their own (one Metal queue a panel, not two)
    _impl->commandQueue = renderer->getResource(_shared->_quickWindow, QSGRendererInterface::CommandQueueResource);
    if (!_impl->commandQueue) {
        failForLife("Qt Quick gave no Metal command queue");
        return;
    }
    _impl->initialized = true;
}

// A new size. The frame that found it has already let the main thread go and holds frames off (_holdFrames).
// New surfaces are made at most once in RemakeFloor::FLOOR_MS; a size that arrives sooner waits for ONE single-shot
// timer on this thread (nothing polls), and the surfaces are then made at the size the panel has at that moment.
void MetalRenderHandler::scheduleRemake() {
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
        if (!_impl->closed) {   // after onQuit this object lives on the main thread: nothing is made there
            remakeNow();
        }
    });
}

void MetalRenderHandler::remakeNow() {
    @autoreleasepool {
        // The count of size changes is read BEFORE the sizes: if the size moves between these reads, a failure is
        // parked at the older count, the main thread's tick sees a newer one and one more try is made.
        const uint32_t change = _parked.changeNow();
        const QSize size = _shared->getSize();
        const QSize pixelSize = _shared->getPixelSize();
        // Qt's window keeps a copy of the last render target, which names a surface's Metal texture: it is taken off
        // the window before any surface is let go
        _shared->_quickWindow->setRenderTarget(QQuickRenderTarget());
        // the size before goes FIRST (its free surfaces and a picture nobody fetched; what the 3D view holds stays
        // until it gives it back), so the old three and the new three are never all alive at once
        _pool->retireAll();
        _impl->pixelSize = pixelSize;
        if (pixelSize.isEmpty()) {
            // nothing to draw into, and nothing failed: no frame is started until the size changes
            _parked.park(PanelParkedSize::EMPTY_SIZE, change);
        } else {
            ++_impl->sizesTried;
            const char* why = "";
            const bool made = _pool->remake(_impl->device, _impl->commandQueue, pixelSize, why);
            _impl->floor.made(_impl->clock.elapsed());
            if (made) {
                _parked.made();
                _retrySync.store(true, std::memory_order_release);   // the first frame at the new size syncs
            } else {
                // tried ONCE at this size; the next size change tries again. No sync is asked: nothing is posted for
                // a failed panel.
                _impl->firstPicture = false;
                _pool->setStartFailed(size);
                _parked.park(PanelParkedSize::FAILED_AT_SIZE, change);
                // ONCE a panel: a size that keeps moving (a script animating an over-size panel) fails at every
                // try, up to ten times a second; the later ones are counted into the line at the panel's end
                if (++_impl->sizesFailed == 1) {
                    qCWarning(qmlLogging).nospace()
                        << "Panel " << _pool->serial() << " has no shared surfaces at " << pixelSize.width() << "x"
                        << pixelSize.height() << ": " << why << ". Later sizes that fail are counted, not logged.";
                }
            }
        }
    }
    _holdFrames.store(false, std::memory_order_release);   // LAST: the states above are in place when a tick may pass
}

void MetalRenderHandler::qmlRender(bool sceneGraphSync) {
    // however this frame ends (published, nothing to draw, given up, a new size), the main thread may start the next
    struct FrameEnd {
        MetalSurfacePool& pool;
        ~FrameEnd() { pool.frameEnded(); }
    } frameEnd { *_pool };
    if (_shared->isQuit()) {
        return;
    }
    if (!_impl->initialized) {
        if (sceneGraphSync) {
            letMainGo();
        }
        return;
    }
    // The count of size changes is read BEFORE the size (as in remakeNow): a frame that finds the same size and
    // nothing to draw into parks the panel again at this count (PanelParkedSize::frameArrived).
    const uint32_t change = _parked.changeNow();
    const bool sizeIsNew = _shared->getPixelSize() != _impl->pixelSize;
    const PanelParkedSize::Frame frame = _parked.frameArrived(change, sizeIsNew, _pool->ready());
    if (frame == PanelParkedSize::Frame::NewSize) {
        // A NEW SIZE. Frames and syncs are held off FIRST, then the main thread is let go, and only then is anything
        // let go or made: the main thread's wait here is no longer than an ordinary sync's, and it never waits for
        // the new surfaces or their clear. The sync this frame came with is asked again when the surfaces are there.
        _holdFrames.store(true, std::memory_order_release);
        if (sceneGraphSync) {
            letMainGo();
        }
        scheduleRemake();
        return;
    }
    if (frame == PanelParkedSize::Frame::Nothing) {
        // failed or empty at this size: a frame posted just before the panel was parked, or the ONE frame the tick
        // lets through after the size went away and came back (the panel is parked again, at this frame's count)
        if (sceneGraphSync) {
            letMainGo();
        }
        return;
    }
    @autoreleasepool {
        const int index = _pool->acquire();
        if (index < 0) {
            // the main thread starts a frame only with a surface free, and only this thread takes one, so this should
            // not happen; if it does the frame is given up, never waited for, and its sync asked again
            ++_impl->framesGivenUp;
            if (sceneGraphSync) {
                _retrySync.store(true, std::memory_order_release);
                letMainGo();
            }
            return;
        }
        // `index` is acquire()'s own answer, on this thread, and only this thread remakes or retires: the slot is
        // the same one until publish or unused below
        _shared->_quickWindow->setRenderTarget(_pool->target(index));
        _shared->_renderControl->beginFrame();
        const bool rendered = _shared->preRender(sceneGraphSync);   // the sync, and the main thread's wake, as with OpenGL
        if (rendered) {
            // one panel renders at a time, as the OpenGL handler's lock round render() (kept from the lab's tested
            // default); panels' threads wait for each other here, the main and the view's threads never
            static std::mutex oneAtATime;
            std::lock_guard<std::mutex> lock(oneAtATime);
            _shared->_renderControl->render();
        }
        // returns once the GPU has finished the frame (an offscreen frame's end commits and waits): from here the
        // surface holds the whole picture
        _shared->_renderControl->endFrame();
        if (!rendered) {
            _pool->unused(index);
            return;
        }
        _shared->_lastRenderTime = usecTimestampNow();
        _pool->publish(index);
        ++_impl->framesDrawn;
        if (!_impl->firstPicture) {
            _impl->firstPicture = true;
            _pool->setStarted();
        }
    }
}

void MetalRenderHandler::onQuit() {
    _impl->closed = true;
    _impl->commandQueue = nullptr;   // Qt's, not ours: forgotten BEFORE Qt lets its Metal objects go below
    if (_impl->initialized) {
        @autoreleasepool {
            _shared->_quickWindow->setRenderTarget(QQuickRenderTarget());   // before the surfaces go (as in remakeNow)
            _shared->_renderControl->invalidate();
        }
    }
    // from here a take answers Nothing and no frame starts; what the 3D view still holds comes back through its
    // give-back and is released on the system queue
    _pool->close();
    letMainGo();
    moveToThread(qApp->thread());
    QThread::currentThread()->quit();
}

#endif  // the Mac with Qt 6
