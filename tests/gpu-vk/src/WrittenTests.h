//
//  WrittenTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  First contents of a drawn-into image (libraries/gpu-vk VKWritten.h): which layers count as written, and what the
//  first use of a layer that is not written must do. One test per way in: a pass begun by a plain draw, by a clear
//  cut by the scissor, a copy into a region, and a second layer of an array while the first is not written. Each
//  asserts the choice made (the load operation, the pass of its own, the stand-in), not a picture. No device is made.
//
#ifndef hifi_WrittenTests_h
#define hifi_WrittenTests_h

#include <QtTest/QtTest>

class WrittenTests : public QObject {
    Q_OBJECT
private slots:
    void testANewImageHasNoLayerWritten();
    void testAPlainDrawFirstIsAClearNotALoad();
    void testAScissoredClearFirstGetsAPassOfItsOwn();
    void testANamedClearOverTheWholeLayerIsTheBatchsOwn();
    void testAWrittenLayerLoadsUnlessTheBatchClears();
    void testARegionCopyIntoAnUnwrittenLayerClearsFirst();
    void testAWholeCopyNeedsNoClear();
    void testLayerOneBegunWhileLayerZeroIsNot();
    void testAViewNeedsEveryLayerItCovers();
    void testMarksDoNotPassToANewObject();
    void testRegionCoversLayer();
    // whole new images (11-21): the way by usage alone, one row a door, the copy's size, and no clear command left
    void testTheWayIsByUsageAlone();
    void testA3DTextureWithNoTexelsIsCopied();
    void testACubeTextureWithNoTexelsIsCopied();
    void testAFlatTextureWithNoTexelsWaitsForItsFirstPass();
    void testTheColourStandInsAreCopied();
    void testTheDepthAndSeveralSampleStandInsGetAPass();
    void testTheCopyCoversEveryLevelLayerAndSlice();
    // commit 19 (11-21): no mark from a null view; the cut of a zeros copy from the shared source; the frame's allowance
    void testANullViewLeavesTheLayerUnwritten();
    void testTheCutWritesEveryTexelOnceWithinTheSource();
    void testACutThatCannotFitIsRefusedWhole();
    void testTheFramesAllowanceOfCopyBytes();
    void testNoClearCommandIsLeftInTheSources();
    // #262 (11-22): a depth blit's way, from plain values
    void testADepthBlitFromSeveralSamplesIsAResolve();
    void testADepthBlitFromOneSampleIsACopyOfTheRectangle();
    void testADepthCopyCannotScaleTurnOverOrLeaveItsImage();
    void testADepthBlitIsRefusedForFormatsSamplesAndStencil();
    // seam commit 24 (11-22): the two shadow atlases by name, the count with its most in one frame, the capped lines
    void testTheTwoShadowAtlasesAreToldByTheirExactNames();
    void testTheAtlasNamesAreTheOnesRenderUtilsMakes();
    void testACountKeepsItsMostInOneFrame();
    void testALineIsSaidAtMostSoManyTimes();
    // seam commit 26 (11-22): a value kept by an object, off the object
    void testAValueIsMadeOnceForAnObject();
    void testAnotherObjectAtADeadOnesAddressGetsItsOwnValue();
    void testAFullTableDropsTheDeadAndElseKeepsNothing();
    // seam commit 27 (11-22): an empty pointer; a full table is not walked at every ask
    void testAnEmptyPointerMakesAndKeepsNothing();
    void testAFullTableIsWalkedOnceForManyAsks();
};

#endif // hifi_WrittenTests_h
