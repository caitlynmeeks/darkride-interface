//
//  MetalSurfacesLastReleaseTests.cpp
//  tests/metal-surfaces/src
//
//  The order at quit when a Web entity is still up: the panel goes first (its render handler closes the pool and drops
//  its reference), and the 3D side's reference to the pool, held through the entity's texture, is dropped LAST, when
//  the scene's render items go. These rows drop the references in that order on the REAL pool, with real surfaces
//  (an IOSurface, a Metal texture on it, a Qt Quick render target), and count what is released.
//
//  WHAT THE ROWS SHOW: the last reference releases what is still inside, once, without a fault, also after the test's
//  own references to the Metal device and its command queue have gone.
//  WHAT THEY DO NOT SHOW: a panel. There is no Qt Quick window, no render control and no Qt-owned Metal device here,
//  so a fault that needs Qt's own objects to have gone first (or Qt itself to be going) is not covered by a PASS.
//
//  Compiled as Objective-C++ with automatic reference counting (this folder's CMakeLists.txt). It makes a Metal
//  device: not a no-GPU test.
//
//  OPT-IN: every row is SKIPPED unless the environment variable DARKRIDE_TEST_METAL_DEVICE is exactly "1", so a run
//  of every built suite by name never asks macOS for a Metal device by itself. A skipped row makes no device, no
//  queue and no surface: the check is the row's first statement. A run with the variable set is its own ask.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#if !__has_feature(objc_arc)
#error "MetalSurfacesLastReleaseTests.cpp is compiled with -xobjective-c++ -fobjc-arc (tests/metal-surfaces/CMakeLists.txt)"
#endif

#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>

#include "MetalSurfacesLastReleaseTests.h"

#include <cstdint>
#include <memory>

#include <QtCore/QSize>
#include <QtGui/QGuiApplication>
#include <QtQuick/QQuickRenderTarget>
#include <QtTest/QtTest>

#include <qml/impl/MetalSurfaces.h>
#include <shared/SharedSurfaceSource.h>

using hifi::qml::impl::MetalSurfacePool;

namespace {

const QSize PIXEL_SIZE { 64, 64 };
const int RELEASE_WAIT_MS = 5000;   // for a release handed to a system queue; the rows wait for nothing else

// The opt-in (the file head): the name and the one value that lets a row touch a Metal device.
const char* const OPT_IN_VARIABLE = "DARKRIDE_TEST_METAL_DEVICE";
bool optedIn() { return qgetenv(OPT_IN_VARIABLE) == QByteArray("1"); }

// First statement of every row. QSKIP returns from the row, so nothing after it runs.
#define SKIP_UNLESS_OPTED_IN() \
    do { \
        if (!optedIn()) { \
            QSKIP("skipped: set DARKRIDE_TEST_METAL_DEVICE=1 to run this row (it makes a Metal device)"); \
        } \
    } while (false)

uint64_t made() { return MetalSurfacePool::surfacesMade(); }
uint64_t released() { return MetalSurfacePool::surfacesReleased(); }

// A pool as a panel's render handler has it, with its three surfaces made on a device and a queue the caller owns.
// false: this Mac gave no Metal device, or the surfaces could not be made (`why` says which).
bool makePool(std::shared_ptr<MetalSurfacePool>& pool, id<MTLDevice> device, id<MTLCommandQueue> queue, const char*& why) {
    if (!device || !queue) {
        why = "no Metal device or command queue on this Mac";
        return false;
    }
    pool = std::make_shared<MetalSurfacePool>();
    return pool->remake((__bridge void*)device, (__bridge void*)queue, PIXEL_SIZE, why);
}

// One frame as the panel's thread ends it: a surface taken, looked at, and published as a whole picture.
bool publishOnePicture(MetalSurfacePool& pool) {
    if (!pool.ready() || !pool.canStartFrame()) {
        return false;
    }
    pool.frameStarted();
    const int index = pool.acquire();
    if (index < 0) {
        pool.frameEnded();
        return false;
    }
    const bool hasTarget = !pool.target(index).isNull();
    pool.publish(index);
    pool.frameEnded();
    return hasTarget;
}

}  // namespace

// The quit order with a Web entity still up, and the 3D view never gave its picture back: the panel closes its pool
// (two surfaces go there, on the panel's side), the handler's reference goes, the device's and queue's references the
// test holds go, and the 3D side's reference goes LAST. The held surface is released there, once.
void MetalSurfacesLastReleaseTests::testTheHeldPictureGoesWithTheLastReference() {
    SKIP_UNLESS_OPTED_IN();
    const uint64_t madeBefore = made();
    const uint64_t releasedBefore = released();
    std::shared_ptr<SharedSurfaceSource> textureSide;
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [device newCommandQueue];
        std::shared_ptr<MetalSurfacePool> handlerSide;
        const char* why = "";
        QVERIFY2(makePool(handlerSide, device, queue, why), why);
        QCOMPARE(made(), madeBefore + 3);
        textureSide = handlerSide;
        QVERIFY(publishOnePicture(*handlerSide));

        // the 3D view takes the picture and keeps it
        uint32_t hold = 0;
        void* ioSurface = nullptr;
        QCOMPARE(textureSide->tryTake(hold, ioSurface), SharedSurfaceSource::Take::Picture);
        QVERIFY(ioSurface != nullptr);
        QCOMPARE((int)IOSurfaceGetWidth((IOSurfaceRef)ioSurface), PIXEL_SIZE.width());

        // the panel goes: what the 3D view does not hold is released here, on the panel's side
        handlerSide->close();
        QCOMPARE(released(), releasedBefore + 2);
        handlerSide.reset();
        QCOMPARE(released(), releasedBefore + 2);
        queue = nil;
        device = nil;
    }
    // the last reference, with the held surface still inside and never given back
    QCOMPARE(textureSide.use_count(), 1L);
    textureSide.reset();
    QCOMPARE(released(), releasedBefore + 3);
    QCOMPARE(made(), madeBefore + 3);
}

// The same order, but the 3D view gives its picture back after the panel has gone: the surface of a closed panel is
// let go on a system queue (never on the caller's thread), and the last reference then has nothing left to release.
void MetalSurfacesLastReleaseTests::testAGiveBackAfterThePanelHasGone() {
    SKIP_UNLESS_OPTED_IN();
    const uint64_t madeBefore = made();
    const uint64_t releasedBefore = released();
    std::shared_ptr<SharedSurfaceSource> textureSide;
    uint32_t hold = 0;
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [device newCommandQueue];
        std::shared_ptr<MetalSurfacePool> handlerSide;
        const char* why = "";
        QVERIFY2(makePool(handlerSide, device, queue, why), why);
        textureSide = handlerSide;
        QVERIFY(publishOnePicture(*handlerSide));
        void* ioSurface = nullptr;
        QCOMPARE(textureSide->tryTake(hold, ioSurface), SharedSurfaceSource::Take::Picture);
        handlerSide->close();
        handlerSide.reset();
        queue = nil;
        device = nil;
    }
    QCOMPARE(released(), releasedBefore + 2);
    // nobody else has the lock here, so the give-back is not Busy
    QVERIFY(textureSide->giveBack(hold));
    QTRY_COMPARE_WITH_TIMEOUT(released(), releasedBefore + 3, RELEASE_WAIT_MS);
    // a closed panel has no picture for a later take
    void* ioSurface = nullptr;
    uint32_t again = 0;
    QCOMPARE(textureSide->tryTake(again, ioSurface), SharedSurfaceSource::Take::Nothing);
    textureSide.reset();
    QCOMPARE(released(), releasedBefore + 3);
    QCOMPARE(made(), madeBefore + 3);
}

// The panel's reference goes WITHOUT a close (its thread never ran its quit): all three surfaces are still inside,
// one of them held, when the 3D side's reference goes last. All three are released there, once each.
void MetalSurfacesLastReleaseTests::testAPanelThatNeverClosed() {
    SKIP_UNLESS_OPTED_IN();
    const uint64_t madeBefore = made();
    const uint64_t releasedBefore = released();
    std::shared_ptr<SharedSurfaceSource> textureSide;
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [device newCommandQueue];
        std::shared_ptr<MetalSurfacePool> handlerSide;
        const char* why = "";
        QVERIFY2(makePool(handlerSide, device, queue, why), why);
        textureSide = handlerSide;
        QVERIFY(publishOnePicture(*handlerSide));
        uint32_t hold = 0;
        void* ioSurface = nullptr;
        QCOMPARE(textureSide->tryTake(hold, ioSurface), SharedSurfaceSource::Take::Picture);
        handlerSide.reset();
        queue = nil;
        device = nil;
    }
    QCOMPARE(released(), releasedBefore);
    textureSide.reset();
    QCOMPARE(released(), releasedBefore + 3);
    QCOMPARE(made(), madeBefore + 3);
}

int main(int argc, char* argv[]) {
    // no window: the offscreen platform, as tests/qml
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    MetalSurfacesLastReleaseTests tests;
    return QTest::qExec(&tests, argc, argv);
}
