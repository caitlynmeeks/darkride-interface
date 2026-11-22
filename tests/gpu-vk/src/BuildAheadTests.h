//
//  BuildAheadTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The batch command that asks a backend to have a drawing pipeline ready before its first draw (entry 57 commit 3;
//  gpu/Batch.h buildPipelineAhead): its number and its saved-frame name, what a batch records for it, and, read
//  from the sources, that saved frames never hold it, that OpenGL does nothing for it and that the Vulkan backend
//  builds a pipeline's key in ONE place. No device is made; the command has no caller yet.
//
#ifndef hifi_BuildAheadTests_h
#define hifi_BuildAheadTests_h

#include <QtTest/QtTest>

class BuildAheadTests : public QObject {
    Q_OBJECT
private slots:
    void testTheCommandIsLastAndNoEarlierNumberMoved();
    void testItsSavedFrameNameIsInTheSamePlace();
    void testABatchRecordsThePipelineTheFormatThePrimitiveAndTheStrides();
    void testNoStridesGivenIsAllZero();
    void testItChangesNoOtherCommandOfTheBatch();
    void testSavedFramesNeverHoldItAndAnUnknownNameIsRefused();
    void testOpenGLDoesNothingAndVulkanHasItsHandler();
    void testTheVulkanKeyIsBuiltInOnePlace();
    void testTheHandlerAnswersTheListOnceAndTheBudgetIsAskedInOnePlace();
    void testTheListsTablesGetTheirRoomOutsideAnAnswer();
    void testTheBudgetsFrameBeginsOnlyWithSomethingOpen();
    void testTheDrainJobSitsBetweenTheFramebufferAndItsFirstClearOnlyWhereTheBackendBuildsAhead();
    void testTheDrainJobLooksBeforeItLocksAndNeverSetsAPipeline();
    void testAnswerAndRefuseHaveOneCallerEach();
    void testTheDrainsShadowFormatsAndStateAreTheShadowTasks();
    void testALostDeviceStopsTheList();
    void testTheApplicationNamesTheDrainStartsTheTimerAndEndsBothInOrder();
    void testAModelPartAsksOnceAKeyFromTheOnePlaceItsKeyIsSet();
};

#endif // hifi_BuildAheadTests_h
