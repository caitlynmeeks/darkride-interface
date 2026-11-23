//
//  FrameStampTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The rule the Vulkan backend's deferred destruction rests on (libraries/gpu-vk VKLive.h): what died in a frame is
//  destroyed only once that frame is KNOWN finished. The last finished frame only rises; neither emptying frees an
//  entry above it, whatever its argument; a round with nothing ready runs nothing. And the pipeline cache's test
//  for a retired pipeline or layout (retiredReady, VKPipeline.h). No device is made: the destroys are counters.
//
#ifndef hifi_FrameStampTests_h
#define hifi_FrameStampTests_h

#include <QtTest/QtTest>

class FrameStampTests : public QObject {
    Q_OBJECT
private slots:
    void testNotLiveDestroysAtOnce();
    void testTheLastFinishedFrameOnlyRises();
    void testRecycleFreesOnlyAtOrUnderTheFinishedFrame();
    void testAFrameNeverFinishedIsCoveredByALaterOne();
    void testEmptyTrashCannotPassTheFinishedFrame();
    void testEmptyTrashLeavesWhatDiedAboveItsArgument();
    void testARoundWithNothingReadyRunsNothing();
    void testTheKeptOnesKeepTheirOrder();
    void testRetiredReady();
};

#endif // hifi_FrameStampTests_h
