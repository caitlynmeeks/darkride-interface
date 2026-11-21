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

// The tripwire: neither clear command is called anywhere in the client's Vulkan code. The sources are found from this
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
    const QStringList folders { "libraries/gpu-vk/src", "libraries/display-plugins-vk/src", "libraries/vk/src", "interface/src", "plugins" };
    const QByteArray colourCall = QByteArray("vkCmdClearColor") + "Image(", depthCall = QByteArray("vkCmdClearDepthStencil") + "Image(";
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
    QVERIFY2(files > 100, "too few source files were read for the answer to mean anything");
    QVERIFY2(found.isEmpty(), qPrintable("a clear command is called in: " + found.join(", ")));
}
