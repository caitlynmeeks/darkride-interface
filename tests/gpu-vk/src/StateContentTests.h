//
//  StateContentTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The Vulkan pipeline cache's key BY CONTENT (libraries/gpu-vk VKPipeline.h; entry 57, part 2 and 2a): a render
//  state's content as words and as a number of a bounded table, the number a gpu::Pipeline object keeps for its
//  state, the key's compare, and what a dead program takes out of a table of kept pipelines. No device is made and
//  no cache: the tables of kept pipelines here hold plain integers.
//
#ifndef hifi_StateContentTests_h
#define hifi_StateContentTests_h

#include <QtTest/QtTest>

class StateContentTests : public QObject {
    Q_OBJECT
private slots:
    // the content and its table
    void testEqualValuesAreOneContent();
    void testEachFieldInTurnIsAnotherContent();
    void testTheFloatsAreComparedByTheirBits();
    void testTheWordsOrderIsStrict();
    void testTheTableKeepsACopyByNumber();
    void testTheTableAtItsCeiling();
    // the number a Pipeline object keeps
    void testTwoPipelineObjectsWithEqualStateGetOneNumber();
    void testAnUnchangedStateDoesNotReachTheTableAgain();
    void testAStateChangedInPlaceGetsItsNewNumberAndBack();
    void testNoStateAndAForeignObjectGetNoNumber();
    // the key and a program's end
    void testTheKeyComparesProgramAndState();
    void testAProgramWithNoVertexInputIsKeyedWithoutTheFormat();
    void testOnePipelineObjectsEndRetiresNothing();
    void testEqualStateWithTwoProgramsIsTwoEntries();
    void testOneProgramWithStatesDifferingInOneFieldIsTwoEntries();
    void testAProgramsEndRetiresEveryEntryOfItOnce();
    void testADeadProgramsNumberIsNeverGivenAgain();
};

#endif // hifi_StateContentTests_h
