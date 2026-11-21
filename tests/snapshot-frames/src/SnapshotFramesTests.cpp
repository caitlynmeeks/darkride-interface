//
//  SnapshotFramesTests.cpp
//  tests/snapshot-frames/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SnapshotFramesTests.h"

#include <QtTest/QtTest>

#include "ui/SnapshotFrames.h"
#include "ui/SnapshotWords.h"

QTEST_GUILESS_MAIN(SnapshotFramesTests)

static QImage picture(int width, int height) {
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(Qt::black);
    return image;
}

void SnapshotFramesTests::testAllAlike() {
    QSize size;
    const QVector<int> frames = snapshotframes::usable({ picture(720, 405), picture(720, 405), picture(720, 405) }, size);
    QCOMPARE(frames, QVector<int>({ 0, 1, 2 }));
    QCOMPARE(size, QSize(720, 405));
}

// a shorter frame, a taller one and one with no picture among good ones: only the frames of the first one's size
void SnapshotFramesTests::testOtherSizesAndEmptyFramesLeftOut() {
    QSize size;
    const QVector<QImage> captured { picture(720, 405), picture(720, 300), QImage(), picture(720, 405), picture(720, 406),
                                     picture(719, 405), picture(720, 405) };
    const QVector<int> frames = snapshotframes::usable(captured, size);
    QCOMPARE(frames, QVector<int>({ 0, 3, 6 }));
    QCOMPARE(size, QSize(720, 405));
    for (const int index : frames) {
        QCOMPARE(captured[index].size(), size);   // what the writer relies on
    }
}

void SnapshotFramesTests::testNoPictureAtAll() {
    QSize size(1, 1);
    QVERIFY(snapshotframes::usable({}, size).isEmpty());
    QVERIFY(size.isEmpty());
    QVERIFY(snapshotframes::usable({ QImage(), QImage() }, size).isEmpty());
    QVERIFY(size.isEmpty());
}

// no picture in the first frame: the first frame that holds one sets the size
void SnapshotFramesTests::testFirstFrameEmpty() {
    QSize size;
    const QVector<int> frames = snapshotframes::usable({ QImage(), picture(720, 300), picture(720, 405), picture(720, 300) },
                                                       size);
    QCOMPARE(frames, QVector<int>({ 1, 3 }));
    QCOMPARE(size, QSize(720, 300));
}

// each way a snapshot fails has one sentence, all different, a full stop at the end, and no place for a name or a
// path in it; no failure and a cancelled folder chooser say nothing
void SnapshotFramesTests::testEveryFailureHasItsSentence() {
    using snapshotwords::Failure;
    QVERIFY(snapshotwords::sentence(Failure::None).isEmpty());
    QVERIFY(snapshotwords::sentence(Failure::Cancelled).isEmpty());
    QSet<QString> seen;
    for (const Failure failure : { Failure::NoPicture, Failure::NoGifFrames, Failure::NoSecondCamera360,
                                   Failure::NoSecondCamera, Failure::DiskFull, Failure::FolderNotWritable,
                                   Failure::NotSaved }) {
        const QString line = snapshotwords::sentence(failure);
        QVERIFY(!line.isEmpty());
        QVERIFY(line.endsWith('.'));
        QVERIFY(!line.contains('%') && !line.contains('/') && !line.contains('<'));
        QVERIFY(!seen.contains(line));
        seen.insert(line);
    }
    // where the second camera has no picture, the way back is named and nobody is told to try again
    for (const Failure failure : { Failure::NoSecondCamera360, Failure::NoSecondCamera }) {
        const QString line = snapshotwords::sentence(failure);
        QVERIFY(!line.contains("Try again"));
        QVERIFY(line.contains("Developer > Render > Use Vulkan (experimental)"));
        QVERIFY(line.contains("restart Darkride"));
    }
    QCOMPARE(snapshotwords::sentence(Failure::NoPicture),
             QString("Couldn't take the snapshot: the window was changing size just then. Try again."));
}

void SnapshotFramesTests::testWhyNotSaved() {
    using snapshotwords::Failure;
    QCOMPARE(snapshotwords::whyNotSaved(1000, 8000000, true), Failure::DiskFull);
    QCOMPARE(snapshotwords::whyNotSaved(0, 8000000, false), Failure::DiskFull);   // a full disk first
    QCOMPARE(snapshotwords::whyNotSaved(9000000, 8000000, false), Failure::FolderNotWritable);
    QCOMPARE(snapshotwords::whyNotSaved(-1, 8000000, false), Failure::FolderNotWritable);   // free space not known
    QCOMPARE(snapshotwords::whyNotSaved(9000000, 8000000, true), Failure::NotSaved);
    QCOMPARE(snapshotwords::whyNotSaved(-1, 8000000, true), Failure::NotSaved);
}
