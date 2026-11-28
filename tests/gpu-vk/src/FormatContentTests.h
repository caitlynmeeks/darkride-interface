//
//  FormatContentTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-26.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The Vulkan backend's table of vertex-format contents (libraries/gpu-vk VKPipeline.h, FormatContentTable; security's
//  S5, 11-26): formats built from a mesh's attribute list (every mesh a script makes or changes) share a budget of
//  their own, so a world's script can never take the places the engine's and the models' formats need. Tables of
//  their own here (not the process's), real gpu::Stream::Format objects, no device and no cache.
//
#ifndef hifi_FormatContentTests_h
#define hifi_FormatContentTests_h

#include <QtTest/QtTest>

class FormatContentTests : public QObject {
    Q_OBJECT
private slots:
    // the table
    void testTheProcessCeilings();
    void testTheMeshesShareEndsAtItsCeilingAndTheRestStillNumbers();
    void testOneLayoutIsOneNumberWhicheverOriginAsks();
    void testAKnownLayoutIsFoundAfterTheMeshesShareIsUsed();
    void testTheWholeTableAtItsCeiling();
    void testAContentTooLongGetsNoNumber();
    // real formats
    void testAFormatIsMadeFromCodeUnlessSaidOtherwise();
    void testTheWalkLeavesTheOriginOut();
    void testAMeshFormatMadeAgainAndAgainCountsEachNewLayout();
    // the app's source
    void testTheOneMakerMarksItsFormatsBySource();
    void testARefusedFormatKeepsItsRefusalBySource();
};

#endif // hifi_FormatContentTests_h
