//
//  PanelParkedSizeTests.cpp
//  tests/surface-mailbox/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PanelParkedSizeTests.h"

#include <QtTest/QtTest>

#include "PanelParkedSize.h"

QTEST_MAIN(PanelParkedSizeTests)

using hifi::qml::impl::PanelParkedSize;
using Frame = PanelParkedSize::Frame;

namespace {

// The two threads' steps as MetalRenderHandler makes them, in one thread: the main thread's tick asks allowsFrame and
// posts a frame; the panel's thread reads the count, then the size, and asks frameArrived; a new size is tried
// (remakeNow reads the count again, then the size) and parks when nothing was made.
struct Panel {
    PanelParkedSize parked;
    int size { 0 };            // the panel's size as the main thread set it (0 = empty)
    int sizeAtHandler { -1 };  // the size the surfaces were last made, or tried, at
    bool ready { false };
    bool makeWorks { false };
    int framesPosted { 0 };
    int tries { 0 };

    void setSize(int newSize) {
        size = newSize;
        parked.sizeChanged();
    }

    void remake() {
        const uint32_t change = parked.changeNow();
        sizeAtHandler = size;
        ready = false;
        if (size == 0) {
            parked.park(PanelParkedSize::EMPTY_SIZE, change);
            return;
        }
        ++tries;
        if (makeWorks) {
            ready = true;
            parked.made();
        } else {
            parked.park(PanelParkedSize::FAILED_AT_SIZE, change);
        }
    }

    // one tick of the main thread's timer and, if it posts a frame, that frame on the panel's thread
    bool tick() {
        if (!parked.allowsFrame()) {
            return false;
        }
        ++framesPosted;
        const uint32_t change = parked.changeNow();
        const Frame frame = parked.frameArrived(change, size != sizeAtHandler, ready);
        if (frame == Frame::NewSize) {
            remake();
        }
        return true;
    }

    int ticks(int count) {
        int posted = 0;
        for (int i = 0; i < count; ++i) {
            posted += tick() ? 1 : 0;
        }
        return posted;
    }
};

}  // namespace

// a panel that works: every tick may start a frame, and the frame draws
void PanelParkedSizeTests::testWorkingPanel() {
    PanelParkedSize parked;
    QCOMPARE(parked.state(), PanelParkedSize::NOT_FAILED);
    QVERIFY(parked.allowsFrame());
    QCOMPARE(parked.frameArrived(parked.changeNow(), false, true), Frame::Draw);
    QCOMPARE(parked.frameArrived(parked.changeNow(), true, true), Frame::NewSize);
    parked.sizeChanged();
    QVERIFY(parked.allowsFrame());
    QCOMPARE(parked.changeNow(), 1u);
}

// failed for its life: no frame, whatever the size does; new surfaces "made" do not bring it back
void PanelParkedSizeTests::testFailedForLife() {
    PanelParkedSize parked;
    parked.failedForLife();
    QVERIFY(!parked.allowsFrame());
    for (int i = 0; i < 10; ++i) {
        parked.sizeChanged();
        QVERIFY(!parked.allowsFrame());
    }
    parked.made();
    QCOMPARE(parked.state(), PanelParkedSize::FAILED_FOR_LIFE);
    QVERIFY(!parked.allowsFrame());
}

// failed at a size, the size stands: the first frame tries once, then a thousand ticks post nothing
void PanelParkedSizeTests::testParkedUntilTheSizeChanges() {
    Panel panel;
    panel.setSize(640);
    QVERIFY(panel.tick());
    QCOMPARE(panel.tries, 1);
    QCOMPARE(panel.parked.state(), PanelParkedSize::FAILED_AT_SIZE);
    QCOMPARE(panel.ticks(1000), 0);
    QCOMPARE(panel.tries, 1);
}

// a new size: ONE frame and ONE try, then parked again; a size that works ends the park
void PanelParkedSizeTests::testNewSizeTriedOnce() {
    Panel panel;
    panel.setSize(640);
    panel.tick();
    panel.setSize(800);
    QCOMPARE(panel.ticks(1000), 1);
    QCOMPARE(panel.tries, 2);
    // an empty size is parked too, and is not a try
    panel.setSize(0);
    QCOMPARE(panel.ticks(1000), 1);
    QCOMPARE(panel.tries, 2);
    QCOMPARE(panel.parked.state(), PanelParkedSize::EMPTY_SIZE);
    panel.makeWorks = true;
    panel.setSize(1024);
    QCOMPARE(panel.ticks(1000), 1000);
    QCOMPARE(panel.tries, 3);
    QCOMPARE(panel.parked.state(), PanelParkedSize::NOT_FAILED);
}

void PanelParkedSizeTests::testSizeAwayAndBackInOneTurn_data() {
    QTest::addColumn<int>("parkedSize");
    QTest::newRow("failed at a size") << 640;
    QTest::newRow("empty size") << 0;
}

// physics' T11 (12:13 11-24). A parked panel's size goes to another size and back in one main-thread turn, so no frame
// ran in between: the count has moved by two, the size the handler compares has not. The tick lets ONE frame through;
// that frame finds the same size and nothing to draw into, and must park the panel at the count it read. RED WITHOUT
// THE STORE in PanelParkedSize::frameArrived: every one of the thousand ticks would post a frame (1000, not 1).
void PanelParkedSizeTests::testSizeAwayAndBackInOneTurn() {
    QFETCH(int, parkedSize);
    Panel panel;
    panel.setSize(parkedSize);
    QVERIFY(panel.tick());
    const int triesBefore = panel.tries;
    QCOMPARE(panel.ticks(10), 0);

    panel.setSize(800);
    panel.setSize(parkedSize);
    QVERIFY(panel.parked.allowsFrame());      // the count moved: one frame is owed
    QCOMPARE(panel.ticks(1000), 1);           // one, and the panel is parked again
    QCOMPARE(panel.tries, triesBefore);       // the same size is not tried again
    QVERIFY(!panel.parked.allowsFrame());

    // and again, three times in a row: one frame each
    for (int i = 0; i < 3; ++i) {
        panel.setSize(800);
        panel.setSize(parkedSize);
        QCOMPARE(panel.ticks(1000), 1);
    }
    // a size change that stays is still tried
    panel.setSize(1024);
    QCOMPARE(panel.ticks(1000), 1);
    QCOMPARE(panel.tries, triesBefore + 1);
}

// The count is read BEFORE the size. If the size moves after the frame read the count, the frame parks at the older
// count, so the tick sees a newer one and one more frame is let through: a size change is never lost.
void PanelParkedSizeTests::testSizeMovesAfterTheCountIsRead() {
    PanelParkedSize parked;
    parked.sizeChanged();
    parked.park(PanelParkedSize::FAILED_AT_SIZE, parked.changeNow());
    QVERIFY(!parked.allowsFrame());
    parked.sizeChanged();                         // away
    parked.sizeChanged();                         // and back
    const uint32_t change = parked.changeNow();   // the frame reads the count ...
    parked.sizeChanged();                         // ... and the main thread changes the size once more
    QCOMPARE(parked.frameArrived(change, false, false), Frame::Nothing);
    QVERIFY(parked.allowsFrame());                // the later change still gets its frame
    QCOMPARE(parked.frameArrived(parked.changeNow(), true, false), Frame::NewSize);
}

// a frame posted just before new surfaces were made finds them ready: it draws, and nothing is parked
void PanelParkedSizeTests::testMadeAfterParked() {
    PanelParkedSize parked;
    parked.park(PanelParkedSize::FAILED_AT_SIZE, parked.changeNow());
    parked.sizeChanged();
    parked.made();
    QCOMPARE(parked.frameArrived(parked.changeNow(), false, true), Frame::Draw);
    QVERIFY(parked.allowsFrame());
    // a working panel between surfaces (not parked): the frame ends, and nothing is parked by it
    QCOMPARE(parked.frameArrived(parked.changeNow(), false, false), Frame::Nothing);
    QVERIFY(parked.allowsFrame());
}
