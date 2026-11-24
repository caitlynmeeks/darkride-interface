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
#include <utility>

#include <QtQuick/QQuickRenderTarget>

#include "../Logging.h"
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

#endif  // the Mac with Qt 6
