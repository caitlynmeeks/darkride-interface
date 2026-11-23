//
//  WrittenTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "WrittenTests.h"

#include <limits>

#include <gpu/vk/VKWritten.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

QTEST_GUILESS_MAIN(WrittenTests)

using namespace gpu::vk;

void WrittenTests::testANewImageHasNoLayerWritten() {
    WrittenLayers image;
    QVERIFY(!image.written(0));          // before it is given its layers
    QVERIFY(!image.all());
    image.reset(4);
    for (uint32_t layer = 0; layer < 4; ++layer) {
        QVERIFY(!image.written(layer));
    }
    QVERIFY(!image.written(0, 4));
    QVERIFY(!image.written(4));          // past the end: never written
    QVERIFY(!image.written(0, 0));       // nothing asked for is not a yes
    QVERIFY(!image.all());
}

// door (a): the first command to a fresh target is a draw, with no clear named
void WrittenTests::testAPlainDrawFirstIsAClearNotALoad() {
    const BeginChoice choice = beginChoice(false, false, true);
    QVERIFY(choice.clearOnLoad);
    QVERIFY(choice.forced);
    QVERIFY(!choice.ownPassFirst);
}

// door (b): the first command is a clear cut by the scissor, so the pass begins with no clear named; and a pass
// whose area is smaller than the layer
void WrittenTests::testAScissoredClearFirstGetsAPassOfItsOwn() {
    const BeginChoice wholeArea = beginChoice(false, false, true);
    QVERIFY(wholeArea.clearOnLoad && wholeArea.forced && !wholeArea.ownPassFirst);
    const BeginChoice smallArea = beginChoice(false, false, false);
    QVERIFY(smallArea.ownPassFirst);
    QVERIFY(!smallArea.clearOnLoad);     // after its own pass the layer is written: a load
    const BeginChoice smallAreaNamed = beginChoice(false, true, false);
    QVERIFY(smallAreaNamed.ownPassFirst);
    QVERIFY(smallAreaNamed.clearOnLoad); // the batch's own clear still happens, in its area
    QVERIFY(!smallAreaNamed.forced);
}

void WrittenTests::testANamedClearOverTheWholeLayerIsTheBatchsOwn() {
    const BeginChoice choice = beginChoice(false, true, true);
    QVERIFY(choice.clearOnLoad);
    QVERIFY(!choice.forced);
    QVERIFY(!choice.ownPassFirst);
}

void WrittenTests::testAWrittenLayerLoadsUnlessTheBatchClears() {
    for (bool covers : { false, true }) {
        const BeginChoice load = beginChoice(true, false, covers);
        QVERIFY(!load.clearOnLoad && !load.forced && !load.ownPassFirst);
        const BeginChoice clear = beginChoice(true, true, covers);
        QVERIFY(clear.clearOnLoad && !clear.forced && !clear.ownPassFirst);
    }
}

// door (c): a copy into a region of a fresh target
void WrittenTests::testARegionCopyIntoAnUnwrittenLayerClearsFirst() {
    WrittenLayers image;
    image.reset(1);
    const bool whole = regionCoversLayer(16, 16, 64, 64, 256, 256);
    QVERIFY(!whole);
    QVERIFY(copyNeedsClearFirst(image.written(0), whole));
    image.mark(0);                        // what the pass of its own does
    QVERIFY(!copyNeedsClearFirst(image.written(0), whole));
}

void WrittenTests::testAWholeCopyNeedsNoClear() {
    WrittenLayers image;
    image.reset(1);
    const bool whole = regionCoversLayer(0, 0, 256, 256, 256, 256);
    QVERIFY(whole);
    QVERIFY(!copyNeedsClearFirst(image.written(0), whole));
}

// door (d): layer 1 of an array is begun while layer 0 never was. Layer 1's begin is a clear; layer 0 stays
// unwritten, so no view that covers it may be read and its own first begin is a clear too.
void WrittenTests::testLayerOneBegunWhileLayerZeroIsNot() {
    WrittenLayers image;
    image.reset(3);
    QVERIFY(beginChoice(image.written(1), false, true).forced);
    image.mark(1);
    QVERIFY(image.written(1));
    QVERIFY(!image.written(0));
    QVERIFY(!image.written(2));
    QVERIFY(!image.written(0, 3));        // the array view: the stand-in
    QVERIFY(!image.written(0, 1));        // the flat view of layer 0: the stand-in
    QVERIFY(!image.all());
    QVERIFY(beginChoice(image.written(0), false, true).forced);
    QVERIFY(!beginChoice(image.written(1), false, true).clearOnLoad);   // layer 1 now loads
}

void WrittenTests::testAViewNeedsEveryLayerItCovers() {
    WrittenLayers cube;
    cube.reset(6);
    for (uint32_t face = 0; face < 5; ++face) {
        cube.mark(face);
        QVERIFY(!cube.written(0, 6));
    }
    cube.mark(5);
    QVERIFY(cube.written(0, 6));
    QVERIFY(cube.all());
    cube.mark(5);                         // marked twice: still six, not seven
    QVERIFY(cube.all());
    QVERIFY(!cube.written(0, 7));         // more layers than the image has
    QVERIFY(!cube.written(6));
    WrittenLayers filled;
    filled.reset(12);
    filled.markAll();                     // the fill or the copy an image is made with
    QVERIFY(filled.written(0, 12));
    QVERIFY(filled.written(11));
}

void WrittenTests::testMarksDoNotPassToANewObject() {
    WrittenLayers before;
    before.reset(2);
    before.markAll();
    WrittenLayers after;                  // the object a resize or a second make gives
    after.reset(2);
    QVERIFY(!after.written(0));
    QVERIFY(!after.written(1));
    before.reset(2);                      // and an object given its layers again
    QVERIFY(!before.written(0, 2));
}

void WrittenTests::testRegionCoversLayer() {
    QVERIFY(regionCoversLayer(0, 0, 100, 50, 100, 50));
    QVERIFY(regionCoversLayer(100, 50, 0, 0, 100, 50));      // corners in the other order (a turned-over copy)
    QVERIFY(regionCoversLayer(0, 50, 100, 0, 100, 50));
    QVERIFY(regionCoversLayer(-4, -4, 104, 54, 100, 50));
    QVERIFY(!regionCoversLayer(0, 0, 99, 50, 100, 50));
    QVERIFY(!regionCoversLayer(1, 0, 100, 50, 100, 50));
    QVERIFY(!regionCoversLayer(0, 0, 100, 49, 100, 50));
    QVERIFY(!regionCoversLayer(0, 0, 0, 0, 100, 50));
}

void WrittenTests::testTheWayIsByUsageAlone() {
    QVERIFY(firstWayFor(true) == FirstWay::Pass);     // never the copy on an image that can be drawn into
    QVERIFY(firstWayFor(false) == FirstWay::Copy);
}

void WrittenTests::testA3DTextureWithNoTexelsIsCopied() {
    QVERIFY(!noTexelsTextureAttachmentUse(false, true));
    QVERIFY(firstWayFor(noTexelsTextureAttachmentUse(false, true)) == FirstWay::Copy);
}

void WrittenTests::testACubeTextureWithNoTexelsIsCopied() {
    QVERIFY(firstWayFor(noTexelsTextureAttachmentUse(true, false)) == FirstWay::Copy);
}

void WrittenTests::testAFlatTextureWithNoTexelsWaitsForItsFirstPass() {
    // it can be drawn into, so nothing is written when it is made: a new object has no layer written, a view of it
    // is not readable (the zeros stand-in answers), and its first begin over the whole layer is a clear, not a load
    QVERIFY(noTexelsTextureAttachmentUse(false, false));
    QVERIFY(firstWayFor(noTexelsTextureAttachmentUse(false, false)) == FirstWay::Pass);
    WrittenLayers made;
    made.reset(1);
    QVERIFY(!made.written(0, 1));
    const BeginChoice first = beginChoice(made.written(0), false, true);
    QVERIFY(first.clearOnLoad && first.forced && !first.ownPassFirst);
}

void WrittenTests::testTheColourStandInsAreCopied() {
    // flat, 1D, cube and 3D colour stand-ins of one sample: none can be drawn into
    QVERIFY(!standInAttachmentUse(false, false));
    QVERIFY(firstWayFor(standInAttachmentUse(false, false)) == FirstWay::Copy);
}

void WrittenTests::testTheDepthAndSeveralSampleStandInsGetAPass() {
    QVERIFY(firstWayFor(standInAttachmentUse(true, false)) == FirstWay::Pass);
    QVERIFY(firstWayFor(standInAttachmentUse(false, true)) == FirstWay::Pass);
    QVERIFY(firstWayFor(standInAttachmentUse(true, true)) == FirstWay::Pass);
}

void WrittenTests::testTheCopyCoversEveryLevelLayerAndSlice() {
    QCOMPARE(firstCopyBytes(1, 1, 1, 1, 1, 4), (uint64_t)4);               // a flat stand-in
    QCOMPARE(firstCopyBytes(1, 1, 1, 1, 6, 4), (uint64_t)24);              // a cube stand-in: six faces
    QCOMPARE(firstCopyBytes(4, 4, 4, 3, 1, 4), (uint64_t)((64 + 8 + 1) * 4));   // a 3D image: every slice of every level
    QCOMPARE(firstCopyBytes(2, 2, 1, 2, 6, 16), (uint64_t)((4 + 1) * 6 * 16));  // a cube with a second level
    QCOMPARE(firstCopyBytes(8, 2, 1, 4, 1, 2), (uint64_t)((16 + 4 + 2 + 1) * 2));   // sides stop at 1
}

// security's MUST 1 (11-21): a mark only from a write that was recorded. A pass whose attachment view is null writes
// nothing, so its layer stays unwritten: the next begin clears again and no view of it is read.
void WrittenTests::testANullViewLeavesTheLayerUnwritten() {
    WrittenLayers image;
    image.reset(2);
    QVERIFY(!markWhenViewed(image, 0, false));
    QVERIFY(!image.written(0));
    QVERIFY(beginChoice(image.written(0), false, true).forced);   // its next begin is still a first clear
    QVERIFY(markWhenViewed(image, 0, true));
    QVERIFY(image.written(0));
    QVERIFY(!image.written(1));
    QVERIFY(!markWhenViewed(image, 1, false));
    QVERIFY(!image.written(0, 2));        // the array view: still not readable
}

// The cut of a first-contents copy from the shared zero source: every region reads no more than the source holds, and
// the regions together write every texel of every level, layer and slice EXACTLY ONCE.
static void checkCut(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t layers, uint32_t texelBytes,
                     uint64_t sourceBytes, size_t wantRegions = 0) {
    std::vector<FirstCopyRegion> regions;
    QVERIFY(firstCopyRegions(width, height, depth, levels, layers, texelBytes, sourceBytes, regions));
    if (wantRegions != 0) {
        QCOMPARE(regions.size(), wantRegions);
    }
    uint64_t bytes = 0;
    std::vector<std::vector<uint8_t>> hits(levels);
    const auto side = [](uint32_t size, uint32_t level) { return (size >> level) ? (size >> level) : 1u; };
    for (uint32_t level = 0; level < levels; ++level) {
        hits[level].assign((size_t)side(width, level) * side(height, level) * side(depth, level) * layers, 0);
    }
    for (const FirstCopyRegion& region : regions) {
        QVERIFY(region.bytes > 0 && region.bytes <= sourceBytes);                     // never read past the source's end
        QCOMPARE(region.bytes, (uint64_t)region.width * region.height * region.depth * region.layerCount * texelBytes);
        QVERIFY(region.level < levels);
        const uint32_t w = side(width, region.level), h = side(height, region.level), d = side(depth, region.level);
        QCOMPARE(region.width, w);                                                    // every column
        QVERIFY(region.y + region.height <= h && region.z + region.depth <= d);
        QVERIFY(region.firstLayer + region.layerCount <= layers);
        bytes += region.bytes;
        for (uint32_t layer = region.firstLayer; layer < region.firstLayer + region.layerCount; ++layer) {
            for (uint32_t z = region.z; z < region.z + region.depth; ++z) {
                for (uint32_t y = region.y; y < region.y + region.height; ++y) {
                    for (uint32_t x = 0; x < w; ++x) {
                        ++hits[region.level][(((size_t)layer * d + z) * h + y) * w + x];
                    }
                }
            }
        }
    }
    QCOMPARE(bytes, firstCopyBytes(width, height, depth, levels, layers, texelBytes));
    for (uint32_t level = 0; level < levels; ++level) {
        for (uint8_t hit : hits[level]) {
            if (hit != 1) {
                QFAIL("a texel is written by no region, or by more than one");
            }
        }
    }
}

void WrittenTests::testTheCutWritesEveryTexelOnceWithinTheSource() {
    checkCut(1, 1, 1, 1, 1, 4, ZERO_SOURCE_BYTES, 1);          // a flat zeros stand-in
    checkCut(1, 1, 1, 1, 6, 4, ZERO_SOURCE_BYTES, 1);          // a cube zeros stand-in: six faces in one region
    checkCut(1, 9, 1, 1, 1, 8, ZERO_SOURCE_BYTES, 1);          // 'no probe volume' (1 x 9 x 1, 16-bit float RGBA)
    // a 3D level into depth ranges with a last partial range: slices of 8 x 8 x 4 = 256 bytes, a source of 3 slices,
    // 8 slices = 3 + 3 + 2; then 4 x 4 x 4 (64 bytes a slice: all 4 in one), 2 x 2 x 2, and the 1-texel level
    checkCut(8, 8, 8, 4, 1, 4, 768, 3 + 1 + 1 + 1);
    checkCut(8, 8, 8, 4, 1, 4, 256, 8 + 1 + 1 + 1);            // a source of exactly one slice
    // a cube with levels, a source of 2 faces of level 0 (16 x 16 x 8 = 2048 bytes a face): 3 regions, then whole levels
    checkCut(16, 16, 1, 5, 6, 8, 4096, 3 + 1 + 1 + 1 + 1);
    // a slice larger than the source: rows. 16 x 10 x 4 = 640 bytes a slice, a source of 200 bytes = 3 rows of 64:
    // 10 rows = 3 + 3 + 3 + 1, for each of 2 layers
    checkCut(16, 10, 1, 1, 2, 4, 200, 8);
    checkCut(16, 10, 3, 2, 1, 4, 200);                         // the same in a 3D image with a second level
    checkCut(5, 3, 7, 3, 1, 2, 16);                            // odd sizes, a source of one row and a bit
    checkCut(64, 64, 64, 7, 1, 8, ZERO_SOURCE_BYTES);          // a probe volume's order of size at the real source
    // a 64 MB image at the real source (the refuse line's largest): 2048 x 2048 x 4 a layer x 4 layers; bytes only
    std::vector<FirstCopyRegion> big;
    QVERIFY(firstCopyRegions(2048, 2048, 1, 1, 4, 4, ZERO_SOURCE_BYTES, big));
    QCOMPARE(big.size(), (size_t)16);
    for (const FirstCopyRegion& region : big) {
        QVERIFY(region.bytes <= ZERO_SOURCE_BYTES);
    }
}

void WrittenTests::testACutThatCannotFitIsRefusedWhole() {
    std::vector<FirstCopyRegion> regions;
    QVERIFY(!firstCopyRegions(16, 4, 1, 1, 1, 4, 63, regions));     // one row is 64 bytes
    QVERIFY(regions.empty());
    QVERIFY(!firstCopyRegions(16, 4, 1, 3, 1, 4, 16, regions));     // the later levels would fit; level 0 does not
    QVERIFY(regions.empty());                                       // nothing half-recorded
    QVERIFY(!firstCopyRegions(0, 4, 1, 1, 1, 4, 1024, regions));
    QVERIFY(!firstCopyRegions(4, 4, 1, 1, 1, 0, 1024, regions));    // a format with no plain texel size
    QVERIFY(!firstCopyRegions(4, 4, 1, 1, 1, 4, 0, regions));       // no source
}

void WrittenTests::testTheFramesAllowanceOfCopyBytes() {
    QVERIFY(firstCopyFitsFrame(0, FIRST_COPY_REFUSE_BYTES));        // the first of a frame always goes
    QVERIFY(firstCopyFitsFrame(1, FIRST_COPY_BYTES_A_FRAME - 1));
    QVERIFY(!firstCopyFitsFrame(1, FIRST_COPY_BYTES_A_FRAME));      // the rest wait a frame
    QVERIFY(!firstCopyFitsFrame(FIRST_COPY_BYTES_A_FRAME, 1));
    QVERIFY(ZERO_SOURCE_BYTES <= FIRST_COPY_BYTES_A_FRAME && FIRST_COPY_BYTES_A_FRAME <= FIRST_COPY_REFUSE_BYTES);
}

// The tripwire: neither clear command is NAMED anywhere in the client's code (the bare name, so a call through a
// pointer or with a space before its bracket is found too; a comment that names one fails as well: say "a clear
// command" in comments). The sources are found from this
// test's own folder upward (the test runs where it was built); when they are not there the test is skipped.
void WrittenTests::testNoClearCommandIsLeftInTheSources() {
    // (the compiler is given this file by a path relative to the build folder, so the tree is looked for upward from
    // the test's own folder: a build folder inside the source tree, as every build of ours is)
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists("libraries/gpu-vk/src/gpu/vk/VKWritten.h") && root.exists("tests/gpu-vk/src/WrittenTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    if (!there) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // all of libraries/ (security, 11-21), the app and the plugins
    const QStringList folders { "libraries", "interface/src", "plugins" };
    const QByteArray colourCall = QByteArray("vkCmdClearColor") + "Image", depthCall = QByteArray("vkCmdClearDepthStencil") + "Image";
    int files = 0;
    QStringList found;
    for (const QString& folder : folders) {
        QDirIterator walk(root.filePath(folder), { "*.cpp", "*.h", "*.mm", "*.c" }, QDir::Files, QDirIterator::Subdirectories);
        while (walk.hasNext()) {
            QFile file(walk.next());
            if (!file.open(QIODevice::ReadOnly)) {
                continue;
            }
            ++files;
            const QByteArray text = file.readAll();
            if (text.contains(colourCall) || text.contains(depthCall)) {
                found << file.fileName();
            }
        }
    }
    QVERIFY2(files > 1000, "too few source files were read for the answer to mean anything");
    QVERIFY2(found.isEmpty(), qPrintable("a clear command is called in: " + found.join(", ")));
}

namespace {
// a side: samples, the image's size, the rectangle
DepthBlitSide side(uint32_t samples, uint32_t width, uint32_t height, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    DepthBlitSide made;
    made.samples = samples;
    made.width = width;
    made.height = height;
    made.x0 = x0; made.y0 = y0; made.x1 = x1; made.y1 = y1;
    return made;
}
}

void WrittenTests::testADepthBlitFromSeveralSamplesIsAResolve() {
    // the forward frame's depth: four samples into one, whole image to whole image
    QVERIFY(depthBlitWay(side(4, 1920, 1080, 0, 0, 1920, 1080), side(1, 1920, 1080, 0, 0, 1920, 1080), true, true, false) == DepthBlitWay::Resolve);
    QVERIFY(depthBlitWay(side(4, 1920, 1080, 0, 0, 1920, 1080), side(1, 1920, 1080, 0, 0, 1920, 1080), true, true, true) == DepthBlitWay::Resolve);   // stencil too, as before
    QVERIFY(depthBlitWay(side(2, 64, 64, 0, 0, 64, 64), side(1, 64, 64, 0, 0, 64, 64), true, true, false) == DepthBlitWay::Resolve);
    // the resolve never looked at the rectangles (it writes the whole layer): it still does not
    QVERIFY(depthBlitWay(side(4, 64, 64, 0, 0, 0, 0), side(1, 64, 64, 9, 9, 3, 3), true, true, false) == DepthBlitWay::Resolve);
    // the two extents must be equal
    QVERIFY(depthBlitWay(side(4, 64, 64, 0, 0, 64, 64), side(1, 32, 64, 0, 0, 32, 64), true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(side(4, 64, 64, 0, 0, 64, 64), side(1, 64, 32, 0, 0, 64, 32), true, true, false) == DepthBlitWay::Refused);
}

void WrittenTests::testADepthBlitFromOneSampleIsACopyOfTheRectangle() {
    // a spot light's tile of 1024 in an atlas of 4096: the same rectangle in the static atlas and the working one
    QVERIFY(depthBlitWay(side(1, 4096, 4096, 1024, 2048, 2048, 3072), side(1, 4096, 4096, 1024, 2048, 2048, 3072), true, true, false) == DepthBlitWay::Copy);
    // another place in the destination, the same size
    QVERIFY(depthBlitWay(side(1, 4096, 4096, 0, 0, 512, 512), side(1, 2048, 2048, 1536, 1536, 2048, 2048), true, true, false) == DepthBlitWay::Copy);
    // the whole layer, and one texel
    QVERIFY(depthBlitWay(side(1, 512, 512, 0, 0, 512, 512), side(1, 512, 512, 0, 0, 512, 512), true, true, false) == DepthBlitWay::Copy);
    QVERIFY(depthBlitWay(side(1, 512, 512, 511, 511, 512, 512), side(1, 512, 512, 0, 0, 1, 1), true, true, false) == DepthBlitWay::Copy);
}

void WrittenTests::testADepthCopyCannotScaleTurnOverOrLeaveItsImage() {
    const DepthBlitSide good = side(1, 1024, 1024, 0, 0, 512, 512);
    QVERIFY(depthBlitWay(good, good, true, true, false) == DepthBlitWay::Copy);
    // another size (a blit could scale; a copy cannot)
    QVERIFY(depthBlitWay(good, side(1, 1024, 1024, 0, 0, 256, 512), true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(good, side(1, 1024, 1024, 0, 0, 512, 1024), true, true, false) == DepthBlitWay::Refused);
    // corners in the other order (a turned-over blit), either side, either axis
    QVERIFY(depthBlitWay(side(1, 1024, 1024, 512, 0, 0, 512), good, true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(good, side(1, 1024, 1024, 0, 512, 512, 0), true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(side(1, 1024, 1024, 512, 512, 0, 0), side(1, 1024, 1024, 512, 512, 0, 0), true, true, false) == DepthBlitWay::Refused);
    // empty
    QVERIFY(depthBlitWay(side(1, 1024, 1024, 5, 5, 5, 9), side(1, 1024, 1024, 5, 5, 5, 9), true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(side(1, 1024, 1024, 5, 5, 9, 5), side(1, 1024, 1024, 5, 5, 9, 5), true, true, false) == DepthBlitWay::Refused);
    // outside its image: a negative corner, past the right edge, past the top, on either side
    QVERIFY(depthBlitWay(side(1, 1024, 1024, -1, 0, 511, 512), good, true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(side(1, 1024, 1024, 0, -1, 512, 511), good, true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(good, side(1, 1024, 1024, 513, 0, 1025, 512), true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(good, side(1, 1024, 1024, 0, 513, 512, 1025), true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(side(1, 256, 256, 0, 0, 512, 512), good, true, true, false) == DepthBlitWay::Refused);
    // an image of no size, and the largest corners (no overflow in the size compare)
    QVERIFY(depthBlitWay(side(1, 0, 0, 0, 0, 1, 1), good, true, true, false) == DepthBlitWay::Refused);
    const int32_t most = std::numeric_limits<int32_t>::max(), least = std::numeric_limits<int32_t>::min();
    QVERIFY(depthBlitWay(side(1, 1024, 1024, least, least, most, most), side(1, 1024, 1024, least, least, most, most), true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(side(1, 0xFFFFFFFFu, 0xFFFFFFFFu, 0, 0, most, most), side(1, 1024, 1024, 0, 0, 512, 512), true, true, false) == DepthBlitWay::Refused);
    // exactly to the edges is inside
    QVERIFY(depthBlitWay(side(1, 1024, 1024, 512, 512, 1024, 1024), side(1, 512, 512, 0, 0, 512, 512), true, true, false) == DepthBlitWay::Copy);
}

void WrittenTests::testADepthBlitIsRefusedForFormatsSamplesAndStencil() {
    const DepthBlitSide one = side(1, 512, 512, 0, 0, 512, 512), four = side(4, 512, 512, 0, 0, 512, 512);
    // formats differ; no depth aspect
    QVERIFY(depthBlitWay(one, one, false, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(four, one, false, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(one, one, true, false, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(four, one, true, false, false) == DepthBlitWay::Refused);
    // a destination of several samples, from either kind of source
    QVERIFY(depthBlitWay(one, four, true, true, false) == DepthBlitWay::Refused);
    QVERIFY(depthBlitWay(four, four, true, true, false) == DepthBlitWay::Refused);
    // a ONE-sample copy of a format with stencil: refused (depth alone would be written; the layer could not be marked)
    QVERIFY(depthBlitWay(one, one, true, true, true) == DepthBlitWay::Refused);
    // a sample count of 0 is no image
    QVERIFY(depthBlitWay(side(0, 512, 512, 0, 0, 512, 512), one, true, true, false) == DepthBlitWay::Refused);
}

void WrittenTests::testTheTwoShadowAtlasesAreToldByTheirExactNames() {
    QVERIFY(shadowAtlasOf("Local shadow atlas") == ShadowAtlas::Working);
    QVERIFY(shadowAtlasOf("Local shadow static atlas") == ShadowAtlas::Static);
    // exact names only: no prefix, no other case, no other framebuffer of the shadow code
    QVERIFY(shadowAtlasOf("") == ShadowAtlas::None);
    QVERIFY(shadowAtlasOf("Local shadow atlas ") == ShadowAtlas::None);
    QVERIFY(shadowAtlasOf("local shadow atlas") == ShadowAtlas::None);
    QVERIFY(shadowAtlasOf("Local shadow") == ShadowAtlas::None);
    QVERIFY(shadowAtlasOf("Light cookie") == ShadowAtlas::None);
    QVERIFY(shadowAtlasOf("Shadowmap Cascade 0") == ShadowAtlas::None);
}

void WrittenTests::testTheAtlasNamesAreTheOnesRenderUtilsMakes() {
    // the names are render-utils' own (no file of it changes for the count): if one is renamed there, this row fails
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists("libraries/render-utils/src/RenderLocalShadowTask.cpp") && root.exists("tests/gpu-vk/src/WrittenTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    if (!there) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    QFile file(root.filePath("libraries/render-utils/src/RenderLocalShadowTask.cpp"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray text = file.readAll();
    QCOMPARE(text.count("Framebuffer::create(\"Local shadow atlas\")"), 1);
    QCOMPARE(text.count("Framebuffer::create(\"Local shadow static atlas\")"), 1);
    // and the tile's start from its static tile is a blit from the static framebuffer to the working one
    QVERIFY(text.contains("batch.blit(_staticFramebuffer, rect, _framebuffer, rect)"));
}

void WrittenTests::testACountKeepsItsMostInOneFrame() {
    CountWithMostAFrame count;
    QCOMPARE(count.total, uint64_t(0));
    QCOMPARE(count.mostAFrame, 0u);
    count.newFrame();
    count.add(); count.add(); count.add();
    QCOMPARE(count.mostAFrame, 3u);
    count.newFrame();          // a frame with fewer: the most stays
    count.add();
    QCOMPARE(count.mostAFrame, 3u);
    QCOMPARE(count.total, uint64_t(4));
    count.newFrame();          // a frame with none
    count.newFrame();
    for (int i = 0; i < 7; ++i) {
        count.add();
    }
    QCOMPARE(count.mostAFrame, 7u);
    QCOMPARE(count.total, uint64_t(11));
    // adds before any newFrame (a tool that never begins a new frame) count as one frame
    CountWithMostAFrame tool;
    tool.add(); tool.add();
    QCOMPARE(tool.mostAFrame, 2u);
}

void WrittenTests::testALineIsSaidAtMostSoManyTimes() {
    SaidAtMost lines;
    int said = 0;
    for (int i = 0; i < 1000; ++i) {
        said += lines.again(8) ? 1 : 0;
    }
    QCOMPARE(said, 8);
    QCOMPARE(lines.said, 8u);   // the count stops at the cap: it cannot wrap however often it is asked
    SaidAtMost never;
    QVERIFY(!never.again(0));
    QCOMPARE(never.said, 0u);
}


void WrittenTests::testAValueIsMadeOnceForAnObject() {
    KeptByObject<std::string, int> kept(8);
    int makes = 0;
    const auto length = [&](const std::string& text) { ++makes; return (int)text.size(); };
    const auto one = std::make_shared<std::string>("Local shadow atlas"), two = std::make_shared<std::string>("x");
    QCOMPARE(kept.get(one, length), 18);
    QCOMPARE(kept.get(two, length), 1);
    for (int i = 0; i < 100; ++i) {
        QCOMPARE(kept.get(one, length), 18);
        QCOMPARE(kept.get(two, length), 1);
    }
    QCOMPARE(makes, 2);
    QCOMPARE(kept.made, uint64_t(2));
    // a second reference to the same object is the same object; the ask touches no count
    const std::shared_ptr<std::string> again = one;
    const long uses = one.use_count();
    QCOMPARE(kept.get(again, length), 18);
    QCOMPARE(makes, 2);
    QCOMPARE(one.use_count(), uses);
    // the table holds no strong reference: the object ends when its owners let go
    QCOMPARE(two.use_count(), 1L);
}

void WrittenTests::testAnotherObjectAtADeadOnesAddressGetsItsOwnValue() {
    // two owners of ONE address (the second owns nothing and only names the first's object: an aliasing pointer with
    // another control block), as a new object made where a dead one lay
    KeptByObject<std::string, int> kept(8);
    int makes = 0;
    auto text = std::make_shared<std::string>("first");
    const auto length = [&](const std::string& value) { ++makes; return (int)value.size(); };
    QCOMPARE(kept.get(text, length), 5);
    const auto otherOwner = std::make_shared<int>(0);
    const std::shared_ptr<std::string> sameAddress(otherOwner, text.get());
    *text = "now longer";
    QCOMPARE(kept.get(sameAddress, length), 10);   // not the kept 5: the owner is another
    QCOMPARE(makes, 2);
    QCOMPARE(kept.size(), size_t(1));              // the entry was written again, not added
    QCOMPARE(kept.get(sameAddress, length), 10);
    QCOMPARE(makes, 2);
}

void WrittenTests::testAFullTableDropsTheDeadAndElseKeepsNothing() {
    KeptByObject<std::string, int> kept(4);
    const auto length = [](const std::string& value) { return (int)value.size(); };
    std::vector<std::shared_ptr<std::string>> alive;
    for (int i = 0; i < 4; ++i) {
        alive.push_back(std::make_shared<std::string>(std::string((size_t)i + 1, 'a')));
        QCOMPARE(kept.get(alive.back(), length), i + 1);
    }
    // full of living objects: a fifth is answered and not kept
    const auto fifth = std::make_shared<std::string>("fifth");
    QCOMPARE(kept.get(fifth, length), 5);
    QCOMPARE(kept.size(), size_t(4));
    QCOMPARE(kept.notKept, uint64_t(1));
    // two die. The table was just walked and found full, so the next 4 asks ('most') for an unkept object are
    // answered without a walk; the ask after them walks, drops the two dead and keeps the object
    alive.resize(2);
    for (int i = 0; i < 4; ++i) {
        QCOMPARE(kept.get(fifth, length), 5);
    }
    QCOMPARE(kept.size(), size_t(4));
    QCOMPARE(kept.notKept, uint64_t(5));
    QCOMPARE(kept.walks, uint64_t(1));
    QCOMPARE(kept.get(fifth, length), 5);
    QCOMPARE(kept.size(), size_t(3));
    QCOMPARE(kept.notKept, uint64_t(5));
    QCOMPARE(kept.walks, uint64_t(2));
    QCOMPARE(kept.made, uint64_t(5));
}

void WrittenTests::testAnEmptyPointerMakesAndKeepsNothing() {
    KeptByObject<std::string, int> kept(4);
    int makes = 0;
    const auto length = [&](const std::string& value) { ++makes; return (int)value.size(); };
    QCOMPARE(kept.get(std::shared_ptr<std::string>(), length), 0);
    QCOMPARE(makes, 0);
    QCOMPARE(kept.size(), size_t(0));
    QCOMPARE(kept.made, uint64_t(0));
    QCOMPARE(kept.notKept, uint64_t(0));
}

void WrittenTests::testAFullTableIsWalkedOnceForManyAsks() {
    KeptByObject<std::string, int> kept(8);
    const auto length = [](const std::string& value) { return (int)value.size(); };
    std::vector<std::shared_ptr<std::string>> alive;
    for (int i = 0; i < 8; ++i) {
        alive.push_back(std::make_shared<std::string>("x"));
        (void)kept.get(alive.back(), length);
    }
    QCOMPARE(kept.walks, uint64_t(0));
    // 1000 asks for objects the full table cannot keep: a walk, then 8 asks without one, and so on
    const auto more = std::make_shared<std::string>("more");
    for (int i = 0; i < 1000; ++i) {
        QCOMPARE(kept.get(more, length), 4);
    }
    QCOMPARE(kept.notKept, uint64_t(1000));
    QCOMPARE(kept.walks, uint64_t(112));   // 1000 asks in runs of 9 (a walk, then 8 without): 111 whole runs and one more walk
    // the kept ones are found without a walk, whatever the table's state
    QCOMPARE(kept.get(alive[3], length), 1);
    QCOMPARE(kept.walks, uint64_t(112));
}
