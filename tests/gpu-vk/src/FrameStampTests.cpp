//
//  FrameStampTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "FrameStampTests.h"

#include <vector>

#include <gpu/vk/VKLive.h>
#include <gpu/vk/VKPipeline.h>

QTEST_GUILESS_MAIN(FrameStampTests)

using namespace gpu::vk;

namespace {
// The frame numbers and the last finished frame are the process's and only rise, so every row begins a frame of
// its own and reads the numbers it works with; no row leans on another's.
uint64_t beginAFrame() {
    noteFrameBegun();
    return frameNumber();
}
}

void FrameStampTests::testNotLiveDestroysAtOnce() {
    setLive(false);
    int destroyed = 0;
    destroyLater([&destroyed] { ++destroyed; });
    QCOMPARE(destroyed, 1);
}

void FrameStampTests::testTheLastFinishedFrameOnlyRises() {
    setLive(true);
    const uint64_t frame = beginAFrame();
    noteFrameFinished(frame);
    QCOMPARE(lastFinishedFrame(), frame);
    noteFrameFinished(frame - 1);   // a smaller number is ignored
    QCOMPARE(lastFinishedFrame(), frame);
    noteFrameFinished(0);
    QCOMPARE(lastFinishedFrame(), frame);
    const uint64_t next = beginAFrame();
    QCOMPARE(lastFinishedFrame(), frame);   // beginning a frame finishes none
    noteFrameFinished(next);
    QCOMPARE(lastFinishedFrame(), next);
    setLive(false);
}

void FrameStampTests::testRecycleFreesOnlyAtOrUnderTheFinishedFrame() {
    setLive(true);
    const uint64_t first = beginAFrame();
    noteFrameFinished(first - 1);
    int early = 0, late = 0;
    destroyLater([&early] { ++early; });    // died in `first`
    const uint64_t second = beginAFrame();
    destroyLater([&late] { ++late; });      // died in `second`
    recycleFinished();                       // neither frame is finished
    QCOMPARE(early, 0);
    QCOMPARE(late, 0);
    noteFrameFinished(first);
    recycleFinished();
    QCOMPARE(early, 1);
    QCOMPARE(late, 0);
    recycleFinished();                       // nothing is destroyed twice
    QCOMPARE(early, 1);
    noteFrameFinished(second);
    recycleFinished();
    QCOMPARE(early, 1);
    QCOMPARE(late, 1);
    setLive(false);
}

void FrameStampTests::testAFrameNeverFinishedIsCoveredByALaterOne() {
    // a frame whose submit failed is never noted finished: what died in it goes when a later frame has finished
    setLive(true);
    const uint64_t failed = beginAFrame();
    noteFrameFinished(failed - 1);
    int destroyed = 0;
    destroyLater([&destroyed] { ++destroyed; });
    recycleFinished();
    QCOMPARE(destroyed, 0);
    const uint64_t next = beginAFrame();
    recycleFinished();
    QCOMPARE(destroyed, 0);
    noteFrameFinished(next);
    recycleFinished();
    QCOMPARE(destroyed, 1);
    setLive(false);
}

void FrameStampTests::testEmptyTrashCannotPassTheFinishedFrame() {
    setLive(true);
    const uint64_t frame = beginAFrame();
    noteFrameFinished(frame - 1);
    int destroyed = 0;
    destroyLater([&destroyed] { ++destroyed; });
    emptyTrash(frame);            // the argument says finished, the display path never noted it
    QCOMPARE(destroyed, 0);
    emptyTrash(~uint64_t(0));
    QCOMPARE(destroyed, 0);
    QCOMPARE(lastFinishedFrame(), frame - 1);   // emptyTrash does not raise it
    noteFrameFinished(frame);
    emptyTrash(frame);
    QCOMPARE(destroyed, 1);
    setLive(false);
}

void FrameStampTests::testEmptyTrashLeavesWhatDiedAboveItsArgument() {
    setLive(true);
    const uint64_t first = beginAFrame();
    int early = 0, late = 0;
    destroyLater([&early] { ++early; });
    const uint64_t second = beginAFrame();
    destroyLater([&late] { ++late; });
    noteFrameFinished(second);
    emptyTrash(first);
    QCOMPARE(early, 1);
    QCOMPARE(late, 0);
    emptyTrash(second);
    QCOMPARE(late, 1);
    setLive(false);
}

void FrameStampTests::testARoundWithNothingReadyRunsNothing() {
    setLive(true);
    const uint64_t frame = beginAFrame();
    noteFrameFinished(frame - 1);
    recycleFinished();            // whatever earlier rows left is gone now
    int destroyed = 0;
    destroyLater([&destroyed] { ++destroyed; });
    const uint64_t runs = trashRuns();
    const uint64_t emptied = trashEmptied();
    recycleFinished();
    QCOMPARE(destroyed, 0);
    QCOMPARE(trashRuns(), runs + 1);
    QCOMPARE(trashEmptied(), emptied);
    QCOMPARE(lastTrashRun().objects, 0u);
    QCOMPARE(lastTrashRun().ns, uint64_t(0));
    noteFrameFinished(frame);
    recycleFinished();
    QCOMPARE(destroyed, 1);
    QCOMPARE(trashEmptied(), emptied + 1);
    QCOMPARE(lastTrashRun().objects, 1u);
    setLive(false);
}

void FrameStampTests::testTheKeptOnesKeepTheirOrder() {
    // entries of three frames, put in out of order of readiness: each goes with its own frame, in the order it died
    setLive(true);
    std::vector<int> order;
    const uint64_t a = beginAFrame();
    noteFrameFinished(a - 1);
    destroyLater([&order] { order.push_back(1); });
    const uint64_t b = beginAFrame();
    destroyLater([&order] { order.push_back(2); });
    destroyLater([&order] { order.push_back(3); });
    const uint64_t c = beginAFrame();
    destroyLater([&order] { order.push_back(4); });
    noteFrameFinished(a);
    recycleFinished();
    QCOMPARE(order, (std::vector<int> { 1 }));
    noteFrameFinished(b);
    recycleFinished();
    QCOMPARE(order, (std::vector<int> { 1, 2, 3 }));
    noteFrameFinished(c);
    recycleFinished();
    QCOMPARE(order, (std::vector<int> { 1, 2, 3, 4 }));
    setLive(false);
}

void FrameStampTests::testRetiredReady() {
    QVERIFY(!retiredReady(5, 4));            // retired in frame 5, frame 4 finished: frame 5 may name it
    QVERIFY(retiredReady(5, 5));             // frame 5 itself finished
    QVERIFY(retiredReady(5, 6));
    QVERIFY(!retiredReady(1, 0));            // nothing finished yet
    QVERIFY(retiredReady(0, 0));             // retired before any frame began: no frame can name it
    QVERIFY(!retiredReady(~uint64_t(0), ~uint64_t(0) - 1));
}
