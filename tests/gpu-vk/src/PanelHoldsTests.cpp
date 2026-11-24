//
//  PanelHoldsTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "PanelHoldsTests.h"

#include <memory>
#include <thread>

#include <gpu/vk/VKPanelHolds.h>

QTEST_GUILESS_MAIN(PanelHoldsTests)

using namespace gpu::vk;

namespace {

// What the source's end saw: written by its destructor.
struct End {
    bool ended { false };
    int surfacesInside { -1 };
    std::thread::id thread;
};

// A counting stand-in for a panel's pool. A surface is "inside" while the producer has not closed, or while a hold
// of it is out; close() takes out every surface no hold has.
class CountingSource : public SharedSurfaceSource {
public:
    explicit CountingSource(End& end) : _end(end) {}
    ~CountingSource() override {
        _end.ended = true;
        _end.surfacesInside = surfacesInside();
        _end.thread = std::this_thread::get_id();
    }

    Take tryTake(uint32_t& hold, void*& ioSurface) override {
        ++takesAsked;
        if (busy) {
            return Take::Busy;
        }
        if (!pictureWaiting || closed) {
            return Take::Nothing;
        }
        pictureWaiting = false;
        hold = ++_lastHold;
        ioSurface = this;   // never read by the book: any address
        ++holdsOut;
        return Take::Picture;
    }
    bool giveBack(uint32_t hold) override {
        ++giveBacksAsked;
        if (busy) {
            return false;
        }
        lastGivenBack = hold;
        --holdsOut;
        return true;
    }
    Start startState(int&, int&) const override { return Start::Started; }

    void close() { closed = true; }
    int surfacesInside() const { return closed ? holdsOut : 3; }

    bool busy { false };
    bool pictureWaiting { false };
    bool closed { false };
    int holdsOut { 0 };
    int takesAsked { 0 };
    int giveBacksAsked { 0 };
    uint32_t lastGivenBack { 0 };

private:
    End& _end;
    uint32_t _lastHold { 100 };
};

}   // namespace

void PanelHoldsTests::testNoPictureYetDrawsTheStandIn() {
    QVERIFY(!panelPictureMayBeRead(false, 0, 0));   // a new panel: nothing copied, the stamps agree
    QVERIFY(!panelPictureMayBeRead(false, 7, 7));   // a new size whose copy was not recorded
}

void PanelHoldsTests::testAPictureOfTheSourceNamedNowIsRead() {
    QVERIFY(panelPictureMayBeRead(true, 7, 7));
}

void PanelHoldsTests::testAMovedStampDrawsTheStandIn() {
    QVERIFY(!panelPictureMayBeRead(true, 7, 8));    // the name was cleared, or another source named
    QVERIFY(!panelPictureMayBeRead(true, 8, 7));    // never "older or newer": only the same
    QVERIFY(!panelPictureMayBeRead(true, 0xFFFFFFFFu, 0));
}

void PanelHoldsTests::testNoSourceAnswersNothing() {
    PanelHolds holds;
    uint32_t hold = 55;
    void* surface = nullptr;
    QVERIFY(holds.take(nullptr, 1, hold, surface) == PanelHolds::Took::Nothing);
    QCOMPARE(hold, 55u);
    QCOMPARE(holds.out(), 0u);
}

void PanelHoldsTests::testAHoldWaitsForItsFrame() {
    End end;
    auto source = std::make_shared<CountingSource>(end);
    PanelHolds holds;
    uint32_t hold = 0;
    void* surface = nullptr;
    QVERIFY(holds.take(source, 10, hold, surface) == PanelHolds::Took::Nothing);   // no picture waiting
    source->pictureWaiting = true;
    QVERIFY(holds.take(source, 10, hold, surface) == PanelHolds::Took::Picture);
    QCOMPARE(hold, 101u);
    QVERIFY(surface != nullptr);
    QCOMPARE(holds.out(), 1u);
    QCOMPARE(holds.giveBackFinished(9), 1u);    // frame 10 is not finished: the source is not asked
    QCOMPARE(source->giveBacksAsked, 0);
    QCOMPARE(holds.giveBackFinished(10), 0u);
    QCOMPARE(source->giveBacksAsked, 1);
    QCOMPARE(source->lastGivenBack, 101u);
    QCOMPARE(holds.giveBackFinished(11), 0u);   // given back once only
    QCOMPARE(source->giveBacksAsked, 1);
    QCOMPARE(holds.counts().pictures, (uint64_t)1);
    QCOMPARE(holds.counts().givenBack, (uint64_t)1);
}

void PanelHoldsTests::testABusyTakeKeepsNoPlace() {
    End end;
    auto source = std::make_shared<CountingSource>(end);
    PanelHolds holds;
    source->pictureWaiting = true;
    source->busy = true;
    uint32_t hold = 0;
    void* surface = nullptr;
    QVERIFY(holds.take(source, 1, hold, surface) == PanelHolds::Took::Busy);
    QCOMPARE(holds.out(), 0u);
    QCOMPARE(holds.counts().takesBusy, (uint64_t)1);
    QCOMPARE(source.use_count(), 1L);   // the book kept no pointer
    source->busy = false;
    QVERIFY(holds.take(source, 2, hold, surface) == PanelHolds::Took::Picture);   // the same picture, a frame later
}

void PanelHoldsTests::testABusyGiveBackStaysInItsPlace() {
    End end;
    auto source = std::make_shared<CountingSource>(end);
    PanelHolds holds;
    source->pictureWaiting = true;
    uint32_t hold = 0;
    void* surface = nullptr;
    QVERIFY(holds.take(source, 1, hold, surface) == PanelHolds::Took::Picture);
    source->busy = true;
    for (int frame = 0; frame < 1000; ++frame) {
        QCOMPARE(holds.giveBackFinished(1), 1u);   // asked again each frame; the one place, nothing more
    }
    QCOMPARE(source->giveBacksAsked, 1000);
    QCOMPARE(holds.counts().giveBacksBusy, (uint64_t)1000);
    QCOMPARE(source.use_count(), 2L);   // one place's pointer, however often it was asked
    source->busy = false;
    QCOMPARE(holds.giveBackFinished(1), 0u);
    QCOMPARE(source->lastGivenBack, hold);
    QCOMPARE(source.use_count(), 1L);
}

void PanelHoldsTests::testNoRoomDoesNotAskTheSource() {
    End end;
    auto source = std::make_shared<CountingSource>(end);
    PanelHolds holds;
    uint32_t hold = 0;
    void* surface = nullptr;
    for (uint32_t i = 0; i < PanelHolds::PLACES; ++i) {
        source->pictureWaiting = true;
        QVERIFY(holds.take(source, 1, hold, surface) == PanelHolds::Took::Picture);
    }
    QCOMPARE(holds.out(), PanelHolds::PLACES);
    source->pictureWaiting = true;
    const int askedBefore = source->takesAsked;
    QVERIFY(holds.take(source, 1, hold, surface) == PanelHolds::Took::NoRoom);
    QCOMPARE(source->takesAsked, askedBefore);   // the picture stays with the producer
    QVERIFY(source->pictureWaiting);
    QCOMPARE(holds.counts().noRoom, (uint64_t)1);
    QCOMPARE(holds.giveBackFinished(1), 0u);
    QVERIFY(holds.take(source, 2, hold, surface) == PanelHolds::Took::Picture);
}

void PanelHoldsTests::testAHoldGoesBackToItsOwnSource() {
    End endA, endB;
    auto a = std::make_shared<CountingSource>(endA);
    auto b = std::make_shared<CountingSource>(endB);
    PanelHolds holds;
    uint32_t holdA = 0, holdB = 0;
    void* surface = nullptr;
    a->pictureWaiting = true;
    QVERIFY(holds.take(a, 1, holdA, surface) == PanelHolds::Took::Picture);
    // the texture names another source: the next picture is b's, while a's hold is still out
    b->pictureWaiting = true;
    QVERIFY(holds.take(b, 2, holdB, surface) == PanelHolds::Took::Picture);
    QCOMPARE(holds.giveBackFinished(1), 1u);
    QCOMPARE(a->giveBacksAsked, 1);
    QCOMPARE(a->lastGivenBack, holdA);
    QCOMPARE(b->giveBacksAsked, 0);
    QCOMPARE(holds.giveBackFinished(2), 0u);
    QCOMPARE(b->giveBacksAsked, 1);
    QCOMPARE(b->lastGivenBack, holdB);
    QCOMPARE(a->giveBacksAsked, 1);
}

void PanelHoldsTests::testTheMostFramesAHoldWasOut() {
    End end;
    auto source = std::make_shared<CountingSource>(end);
    PanelHolds holds;
    uint32_t hold = 0;
    void* surface = nullptr;
    source->pictureWaiting = true;
    QVERIFY(holds.take(source, 10, hold, surface) == PanelHolds::Took::Picture);
    QCOMPARE(holds.giveBackFinished(10, 11), 0u);   // taken in frame 10, back at frame 11's start
    QCOMPARE(holds.counts().mostFramesOut, (uint64_t)1);
    source->pictureWaiting = true;
    QVERIFY(holds.take(source, 12, hold, surface) == PanelHolds::Took::Picture);
    source->busy = true;
    QCOMPARE(holds.giveBackFinished(12, 13), 1u);   // busy: still out, nothing counted
    QCOMPARE(holds.counts().mostFramesOut, (uint64_t)1);
    source->busy = false;
    QCOMPARE(holds.giveBackFinished(12, 16), 0u);
    QCOMPARE(holds.counts().mostFramesOut, (uint64_t)4);
    source->pictureWaiting = true;
    QVERIFY(holds.take(source, 20, hold, surface) == PanelHolds::Took::Picture);
    QCOMPARE(holds.giveBackFinished(20), 0u);       // no frame given: the count is left alone
    QCOMPARE(holds.counts().mostFramesOut, (uint64_t)4);
}

void PanelHoldsTests::testAFramesCopiesUsedUpDoesNotAskTheNextSource() {
    // two panels, each with a picture waiting, one copy a frame: as VKExternalTexture.cpp's look asks them
    End endA, endB;
    auto a = std::make_shared<CountingSource>(endA);
    auto b = std::make_shared<CountingSource>(endB);
    PanelHolds holdsA, holdsB;
    PanelCopyAllowance allowance(1);
    uint32_t hold = 0;
    void* surface = nullptr;
    a->pictureWaiting = true;
    b->pictureWaiting = true;

    allowance.beginFrame();
    QVERIFY(allowance.room());
    QVERIFY(holdsA.take(a, 1, hold, surface) == PanelHolds::Took::Picture);
    allowance.used();
    QVERIFY(!allowance.room());              // the look stops here: b is not asked
    QCOMPARE(allowance.usedThisFrame(), 1u);
    QCOMPARE(b->takesAsked, 0);
    QVERIFY(b->pictureWaiting);              // its picture stays with it
    QCOMPARE(holdsB.out(), 0u);

    allowance.beginFrame();                  // the next frame: b's turn
    QVERIFY(allowance.room());
    QVERIFY(holdsB.take(b, 2, hold, surface) == PanelHolds::Took::Picture);
    allowance.used();
    QCOMPARE(b->takesAsked, 1);
    QVERIFY(!allowance.room());

    PanelCopyAllowance none(0);              // an allowance of none never has room
    none.beginFrame();
    QVERIFY(!none.room());
}

void PanelHoldsTests::testTheLastPointerDroppedHereFindsNoSurfaceInside() {
    // the producer closes its pool and lets its pointer go; the 3D side's is then the last and drops on "the view's
    // thread" (a thread of this test's own): the source ends there with no surface inside.
    // (The REAL mailbox's half: tests/surface-mailbox SurfaceMailboxTests testQuitWithOneHeld, testNeverGivenBack,
    // testGiveBackReleasesNothing, testSizeChangeWithOneHeld.)
    End end;
    auto source = std::make_shared<CountingSource>(end);
    std::shared_ptr<SharedSurfaceSource> viewSide = source;   // as VKExternalTexture.cpp's state keeps it
    source->close();
    source.reset();
    QVERIFY(!end.ended);
    std::thread::id viewThread;
    std::thread view([&] {
        viewThread = std::this_thread::get_id();
        viewSide.reset();
    });
    view.join();
    QVERIFY(end.ended);
    QVERIFY(end.thread == viewThread);
    QCOMPARE(end.surfacesInside, 0);
}

void PanelHoldsTests::testOneHoldOutKeepsTheSourceUntilItsGiveBack() {
    // the same with one hold still out: the place's own pointer keeps the source alive past everyone else's, the
    // surface comes out through the give-back, and only then does the source end, with no surface inside
    End end;
    auto source = std::make_shared<CountingSource>(end);
    CountingSource* const raw = source.get();
    PanelHolds holds;
    uint32_t hold = 0;
    void* surface = nullptr;
    source->pictureWaiting = true;
    QVERIFY(holds.take(source, 5, hold, surface) == PanelHolds::Took::Picture);
    std::shared_ptr<SharedSurfaceSource> viewSide = source;
    source->close();
    source.reset();      // the producer's
    viewSide.reset();    // the state's (the texture's name was cleared)
    QVERIFY(!end.ended); // the hold's place still has one
    QCOMPARE(raw->surfacesInside(), 1);
    std::thread::id viewThread;
    uint32_t outBefore = 99, outAfter = 99;
    bool endedBefore = true;
    std::thread view([&] {
        viewThread = std::this_thread::get_id();
        outBefore = holds.giveBackFinished(4);   // its frame is not finished
        endedBefore = end.ended;
        outAfter = holds.giveBackFinished(5);
    });
    view.join();
    QCOMPARE(outBefore, 1u);
    QVERIFY(!endedBefore);
    QCOMPARE(outAfter, 0u);
    QVERIFY(end.ended);
    QVERIFY(end.thread == viewThread);
    QCOMPARE(end.surfacesInside, 0);
}
