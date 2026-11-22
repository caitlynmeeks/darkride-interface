//
//  SnapshotFramesTests.h
//  tests/snapshot-frames/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SnapshotFramesTests_h
#define hifi_SnapshotFramesTests_h

#include <QtCore/QObject>

class SnapshotFramesTests : public QObject {
    Q_OBJECT
private slots:
    void testAllAlike();
    void testOtherSizesAndEmptyFramesLeftOut();
    void testNoPictureAtAll();
    void testFirstFrameEmpty();
    void testEveryFailureHasItsSentence();
    void testWhyNotSaved();
};

#endif // hifi_SnapshotFramesTests_h
