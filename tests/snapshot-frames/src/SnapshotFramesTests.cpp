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
