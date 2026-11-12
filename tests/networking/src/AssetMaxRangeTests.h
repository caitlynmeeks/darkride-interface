//
//  AssetMaxRangeTests.h
//
//  Created by servers on 2026-11-12.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_AssetMaxRangeTests_h
#define hifi_AssetMaxRangeTests_h

#include <QtTest/QtTest>

// A download with a size limit asks a world's asset server for at most the limit and one byte (ByteRange::upTo):
// the asset server's own answer to that range, as it has been since 2017, gives the whole file when the file fits
// and the limit and one byte when it doesn't, never more.
class AssetMaxRangeTests : public QObject {
    Q_OBJECT

private slots:
    void rangeIsOneTheServerTakes();
    void everySizeNearTheLimit();
    void realLimitsAndLargeFiles_data();
    void realLimitsAndLargeFiles();
    void wholeFileAsBeforeWithoutALimit();
    void anOverFileIsAnnouncedPastTheLimit();
};

#endif // hifi_AssetMaxRangeTests_h
