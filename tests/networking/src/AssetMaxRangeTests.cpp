//
//  AssetMaxRangeTests.cpp
//
//  Created by servers on 2026-11-12.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "AssetMaxRangeTests.h"

#include <cstdint>

#include <ByteRange.h>
#include <ResourceSizeLimit.h>

QTEST_MAIN(AssetMaxRangeTests)

namespace {

// What the asset server sends for a range of a file of fileSize bytes: SendAssetTask::run's steps, line for line
// (assignment-client/src/assets/SendAssetTask.cpp, unchanged since 2017-04, so the same on every asset server a
// visitor may meet). Returns false for its InvalidByteRange answer; otherwise the offset and length it reads.
struct Reply {
    bool invalid { true };
    int64_t offset { 0 };
    int64_t length { 0 };
};

Reply serverReply(ByteRange byteRange, int64_t fileSize) {
    Reply reply;
    if (!byteRange.isValid()) {
        return reply;
    }
    byteRange.fixupRange(fileSize);
    if (fileSize < byteRange.fromInclusive || fileSize < byteRange.toExclusive) {
        return reply;
    }
    reply.invalid = false;
    reply.length = byteRange.size();
    reply.offset = byteRange.fromInclusive >= 0 ? byteRange.fromInclusive : fileSize + byteRange.fromInclusive;
    return reply;
}

// The asker's reading of a reply (AssetRequest with setMaxSize): at most maxSize bytes is the whole file
bool replyIsWholeFile(const Reply& reply, int64_t maxSize) {
    return !reply.invalid && reply.length <= maxSize;
}

}

void AssetMaxRangeTests::rangeIsOneTheServerTakes() {
    const ByteRange range = ByteRange::upTo(16);
    QCOMPARE(range.fromInclusive, int64_t(-17));
    QCOMPARE(range.toExclusive, int64_t(0));
    QVERIFY(range.isSet());     // so it is sent as asked, and never mistaken for "no range"
    ByteRange copy = range;
    QVERIFY(copy.isValid());
}

void AssetMaxRangeTests::everySizeNearTheLimit() {
    // every file size from empty to three times a small limit: the whole file when it fits, the limit and one byte
    // (the file's end) when it doesn't, and the asker's reading always right
    for (int64_t maxSize : { int64_t(1), int64_t(2), int64_t(10), int64_t(64) }) {
        for (int64_t fileSize = 0; fileSize <= 3 * maxSize + 3; ++fileSize) {
            const Reply reply = serverReply(ByteRange::upTo(maxSize), fileSize);
            const QByteArray where = QString("limit %1, file %2").arg(maxSize).arg(fileSize).toLatin1();
            QVERIFY2(!reply.invalid, where);
            QVERIFY2(reply.length <= maxSize + 1, where);
            if (fileSize <= maxSize + 1) {
                QVERIFY2(reply.offset == 0 && reply.length == fileSize, where);
            } else {
                QVERIFY2(reply.offset == fileSize - (maxSize + 1) && reply.length == maxSize + 1, where);
            }
            QVERIFY2(replyIsWholeFile(reply, maxSize) == (fileSize <= maxSize), where);
        }
    }
}

void AssetMaxRangeTests::realLimitsAndLargeFiles_data() {
    QTest::addColumn<qint64>("maxSize");
    QTest::addColumn<qint64>("fileSize");
    QTest::addColumn<bool>("fits");
    const qint64 mib = ResourceSizeLimit::MIB;
    const qint64 gib = 1024 * mib;
    const qint64 script = ResourceSizeLimit::SCRIPT;
    const qint64 collision = ResourceSizeLimit::COLLISION;
    const qint64 other = ResourceSizeLimit::OTHER;
    QTest::newRow("script, empty file") << script << qint64(0) << true;
    QTest::newRow("script, a small file") << script << qint64(1024) << true;
    QTest::newRow("script, just under") << script << script - 1 << true;
    QTest::newRow("script, exactly the limit") << script << script << true;
    QTest::newRow("script, one byte over") << script << script + 1 << false;
    QTest::newRow("script, two bytes over") << script << script + 2 << false;
    QTest::newRow("script, a 100 MB file") << script << 100 * mib << false;
    QTest::newRow("collision, exactly the limit") << collision << collision << true;
    QTest::newRow("collision, 1 GB") << collision << gib << false;
    QTest::newRow("other, exactly the limit") << other << other << true;
    QTest::newRow("other, 1 GB (the upload ceiling)") << other << gib << false;
    QTest::newRow("other, 40 GB") << other << 40 * gib << false;
}

void AssetMaxRangeTests::realLimitsAndLargeFiles() {
    QFETCH(qint64, maxSize);
    QFETCH(qint64, fileSize);
    QFETCH(bool, fits);
    const Reply reply = serverReply(ByteRange::upTo(maxSize), fileSize);
    QVERIFY(!reply.invalid);
    QCOMPARE(replyIsWholeFile(reply, maxSize), fits);
    // what the server sends: never more than the limit and one byte, whatever the file
    QCOMPARE(reply.length, fits ? fileSize : maxSize + 1);
    if (fits) {
        QCOMPARE(reply.offset, qint64(0));   // from the start: the asker's hash check sees the whole file
    }
}

void AssetMaxRangeTests::wholeFileAsBeforeWithoutALimit() {
    // no limit (and the domain server's backups, which set none): the range is unset and the whole file comes, as
    // before
    for (int64_t fileSize : { int64_t(0), int64_t(1), int64_t(17), int64_t(ResourceSizeLimit::OTHER) + 1 }) {
        const Reply reply = serverReply(ByteRange(), fileSize);
        QVERIFY(!reply.invalid);
        QCOMPARE(reply.offset, int64_t(0));
        QCOMPARE(reply.length, fileSize);
    }
    // the plain range [0, limit + 1) that is NOT used: every asset server refuses it for a smaller file
    QVERIFY(serverReply(ByteRange { 0, 17 }, 10).invalid);
}

void AssetMaxRangeTests::anOverFileIsAnnouncedPastTheLimit() {
    // The early stop stays the second line (AssetResourceRequest::onDownloadProgress, and the script paths' own):
    // it gives a transfer up at the first progress report when the announced total is past the limit, so nothing of
    // an over-limit file is held while the rest of it arrives. With the range, an over-limit file is announced as
    // limit + 1 bytes, which that check must keep refusing (a check that trusted "total <= limit + 1" would buffer
    // the whole limit first). The check, as those callers make it:
    const auto stoppedAtFirstReport = [](int64_t announced, int64_t maxSize) { return announced > maxSize; };
    for (int64_t maxSize : { int64_t(ResourceSizeLimit::SCRIPT), int64_t(ResourceSizeLimit::SOUND), int64_t(ResourceSizeLimit::OTHER) }) {
        const Reply over = serverReply(ByteRange::upTo(maxSize), 2 * maxSize);
        QCOMPARE(over.length, maxSize + 1);
        QVERIFY(stoppedAtFirstReport(over.length, maxSize));
        const Reply fits = serverReply(ByteRange::upTo(maxSize), maxSize);
        QVERIFY(!stoppedAtFirstReport(fits.length, maxSize));
    }
}
