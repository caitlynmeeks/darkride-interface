//
//  ResoruceTests.cpp
//
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//


#include "FileCacheTests.h"

#include <algorithm>
#include <memory>
#include <vector>

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QStorageInfo>

#include <shared/FileCache.h>
#include <shared/Storage.h>

QTEST_GUILESS_MAIN(FileCacheTests)

using namespace cache;

// Limit the file size to 10 MB
static const size_t MAX_UNUSED_SIZE { 1024 * 1024 * 10 };
static const QByteArray TEST_DATA { 1024 * 1024, '0' };

static std::string getFileKey(int i) {
    return QString(QByteArray { 1, (char)i }.toHex()).toStdString();
}

size_t FileCacheTests::getCacheDirectorySize() const {
    size_t result = 0;
    QDir dir(_testDir.path());
    for (const auto& file : dir.entryList({ "*.tmp" })) {
        result += QFileInfo(dir.absoluteFilePath(file)).size();
    }
    return result;
}

FileCachePointer makeFileCache(QString location) {
    auto result = std::make_shared<FileCache>(location.toStdString(), "tmp");
    result->initialize();
    result->setMaxSize(MAX_UNUSED_SIZE);
    return result;
}

void FileCacheTests::initTestCase() {
}

void FileCacheTests::testUnusedFiles() {
    auto cache = makeFileCache(_testDir.path());
    std::list<FilePointer> inUseFiles;

    {
        for (int i = 0; i < 100; ++i) {
            std::string key = getFileKey(i);
            auto file = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()));
            QVERIFY(file->_locked);
            inUseFiles.push_back(file);

            QThread::msleep(10);
        }
        QCOMPARE(cache->getNumCachedFiles(), (size_t)0);
        QCOMPARE(cache->getNumTotalFiles(), (size_t)100);
        // Release the in-use files
        inUseFiles.clear();
        QCOMPARE(cache->getNumCachedFiles(), (size_t)10);
        QCOMPARE(cache->getNumTotalFiles(), (size_t)10);
        QVERIFY(getCacheDirectorySize() <= MAX_UNUSED_SIZE);
    }

    // Check behavior when destroying the cache BEFORE releasing the files
    cache = makeFileCache(_testDir.path());
    {
        auto directorySize = getCacheDirectorySize();

        // Test files 90 to 99 are present
        for (int i = 90; i < 100; ++i) {
            std::string key = getFileKey(i);
            auto file = cache->getFile(key);
            QVERIFY(file.get());
            inUseFiles.push_back(file);
        }
        cache.reset();
        inUseFiles.clear();
        QCOMPARE(getCacheDirectorySize(), directorySize);
    }

    // Reset the cache
    cache = makeFileCache(_testDir.path());
    {
        // Test files 0 to 89 are missing, because the LRU algorithm deleted them when we released the files
        for (int i = 0; i < 90; ++i) {
            std::string key = getFileKey(i);
            auto file = cache->getFile(key);
            QVERIFY(!file.get());
        }

        // Test files 90 to 99 are present
        for (int i = 90; i < 100; ++i) {
            std::string key = getFileKey(i);
            auto file = cache->getFile(key);
            QVERIFY(file.get());
            inUseFiles.push_back(file);

            if (i == 94) {
                // Each access touches the file, so we need to sleep here to ensure that the the last 5 files
                // have later times for cache ejection priority, otherwise the test runs too fast to reliably
                // differentiate
                QThread::msleep(1000);
            }
        }

        QCOMPARE(cache->getNumCachedFiles(), (size_t)0);
        QCOMPARE(cache->getNumTotalFiles(), (size_t)10);
        inUseFiles.clear();
        QCOMPARE(cache->getNumCachedFiles(), (size_t)10);
        QCOMPARE(cache->getNumTotalFiles(), (size_t)10);
    }
}

size_t FileCacheTests::getFreeSpace() const {
    return QStorageInfo(_testDir.path()).bytesFree();
}

// FIXME if something else is changing the amount of free space on the target drive concurrently with this test
// running, then it may fail
void FileCacheTests::testFreeSpacePreservation() {
    QCOMPARE(getCacheDirectorySize(), MAX_UNUSED_SIZE);
    // Set the target free space to slightly above whatever the current free space is...
    size_t targetFreeSpace = getFreeSpace() + MAX_UNUSED_SIZE / 2;

    // Reset the cache
    auto cache = makeFileCache(_testDir.path());
    // Setting the min free space causes it to eject the oldest files that cause the cache to exceed the minimum space
    cache->setMinFreeSize(targetFreeSpace);
    QCOMPARE(cache->getNumCachedFiles(), (size_t)5);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)5);
    QVERIFY(getFreeSpace() >= targetFreeSpace);
    for (int i = 0; i < 95; ++i) {
        std::string key = getFileKey(i);
        auto file = cache->getFile(key);
        QVERIFY(!file.get());
    }
    for (int i = 95; i < 100; ++i) {
        std::string key = getFileKey(i);
        auto file = cache->getFile(key);
        QVERIFY(file.get());
    }
}

void FileCacheTests::testWipe() {
    // Reset the cache
    auto cache = makeFileCache(_testDir.path());
    QCOMPARE(cache->getNumCachedFiles(), (size_t)5);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)5);
    cache->wipe();
    QCOMPARE(cache->getNumCachedFiles(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)0);
    QCOMPARE(getCacheDirectorySize(), (size_t)0);
}

static const size_t ONE_MB { 1024 * 1024 };

static size_t directorySize(const QString& folder) {
    size_t result = 0;
    QDir dir(folder);
    for (const auto& file : dir.entryList({ "*.tmp" }, QDir::Files)) {
        result += QFileInfo(dir.absoluteFilePath(file)).size();
    }
    return result;
}

static QString cacheFilePath(const QString& folder, int i) {
    return QDir(folder).absoluteFilePath(QString::fromStdString(getFileKey(i)) + ".tmp");
}

// Takes away the rights a delete needs in a folder, the folder's write right and each file's own (systems differ in
// which one a delete checks), and puts them back in lift() or when it goes. works() says whether a delete really fails
// then: it doesn't for a user the system lets delete anything.
class DeleteBlock {
public:
    DeleteBlock(const QString& folder) : _folder(folder) {
        QDir dir(folder);
        _probe = dir.absoluteFilePath("delete-probe.check");
        QFile probe(_probe);
        if (probe.open(QIODevice::WriteOnly)) {
            probe.write("x");
            probe.close();
        }
        _files << _probe;
        for (const auto& file : dir.entryList({ "*.tmp" }, QDir::Files)) {
            _files << dir.absoluteFilePath(file);
        }
        for (const auto& file : _files) {
            _filePermissions << QFile::permissions(file);
            QFile::setPermissions(file, QFileDevice::ReadOwner | QFileDevice::ReadUser);
        }
        _folderPermissions = QFile::permissions(folder);
        QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner | QFileDevice::ReadUser | QFileDevice::ExeUser);
        _works = QFile::exists(_probe) && !QFile::remove(_probe);
    }
    ~DeleteBlock() { lift(); }
    bool works() const { return _works; }
    void lift() {
        if (_lifted) {
            return;
        }
        _lifted = true;
        QFile::setPermissions(_folder, _folderPermissions);
        for (int i = 0; i < _files.size(); ++i) {
            if (QFile::exists(_files[i])) {
                QFile::setPermissions(_files[i], _filePermissions[i]);
            }
        }
        QFile::remove(_probe);
    }

private:
    QString _folder;
    QString _probe;
    QStringList _files;
    QList<QFileDevice::Permissions> _filePermissions;
    QFileDevice::Permissions _folderPermissions;
    bool _works { false };
    bool _lifted { false };
};

// The start of each undeleted-file row: three 1 MB files written and in use, no free-space floor (the rows don't depend
// on the disk), a budget of 2 MB (over it, but every file is in use, so nothing goes), the delete rights taken away,
// and the first file let go: it is evicted, and its delete fails. Skips the row where a delete can't be made to fail.
#define MAKE_AN_UNDELETED_FILE(folder, cache, held, block) \
    QTemporaryDir folder; \
    auto cache = makeFileCache(folder.path()); \
    std::vector<FilePointer> held; \
    for (int i = 0; i < 3; ++i) { \
        held.push_back(cache->writeFile(TEST_DATA.data(), FileCache::Metadata(getFileKey(i), TEST_DATA.size()))); \
        QVERIFY(held.back()); \
    } \
    cache->setMinFreeSize(0); \
    cache->setMaxSize(2 * ONE_MB); \
    QCOMPARE(cache->getNumTotalFiles(), (size_t)3); \
    DeleteBlock block(folder.path()); \
    if (!block.works()) { \
        QSKIP("a delete doesn't fail here even without the rights it needs"); \
    } \
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Couldn't delete 00\\.tmp: .*It still counts toward the cache's size")); \
    held[0].reset(); \
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)1)

void FileCacheTests::testAFileWhoseDeleteFailsStaysCounted() {
    MAKE_AN_UNDELETED_FILE(folder, cache, held, block);

    // The file is still on the disk, so it is still in the cache's count and size, though no longer a cached file
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->getNumTotalFiles(), (size_t)3);
    QCOMPARE(cache->getSizeTotalFiles(), 3 * ONE_MB);
    QCOMPARE(cache->getNumCachedFiles(), (size_t)0);
    QCOMPARE(cache->getSizeCachedFiles(), (size_t)0);
    block.lift();
    QCOMPARE(directorySize(folder.path()), cache->getSizeTotalFiles());
}

void FileCacheTests::testAnUndeletedFileIsTriedAgainWhenTheCacheNeedsTheSpace() {
    MAKE_AN_UNDELETED_FILE(folder, cache, held, block);
    block.lift();

    // Before its retry is due, the undeleted file isn't tried: the next unused file is evicted instead
    cache->_nextUndeletedRetry = FileCache::Clock::now() + std::chrono::hours(1);
    held[1].reset();
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QVERIFY(!QFile::exists(cacheFilePath(folder.path(), 1)));
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)1);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)2);
    QCOMPARE(cache->getSizeTotalFiles(), 2 * ONE_MB);

    // Once it is due, the next clean over budget deletes it first, and that is enough: nothing else is evicted
    cache->_nextUndeletedRetry = FileCache::Clock::time_point();
    cache->setMaxSize(ONE_MB);
    QVERIFY(!QFile::exists(cacheFilePath(folder.path(), 0)));
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 2)));
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)1);
    QCOMPARE(cache->getSizeTotalFiles(), ONE_MB);
    QCOMPARE(directorySize(folder.path()), cache->getSizeTotalFiles());
}

void FileCacheTests::testANewFileAtTheSamePathTakesTheUndeletedOnesPlace() {
    MAKE_AN_UNDELETED_FILE(folder, cache, held, block);
    block.lift();

    // Writing the same key again puts new bytes at that path: the cache counts them once, as a file in use
    auto again = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(getFileKey(0), TEST_DATA.size()));
    QVERIFY(again);
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)3);
    QCOMPARE(cache->getSizeTotalFiles(), 3 * ONE_MB);
    QCOMPARE(directorySize(folder.path()), cache->getSizeTotalFiles());

    // and a later clean over budget, with a retry due, leaves the file in use at that path alone
    cache->_nextUndeletedRetry = FileCache::Clock::time_point();
    cache->setMaxSize(ONE_MB);
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->getNumTotalFiles(), (size_t)3);
}

void FileCacheTests::testWipeTriesTheUndeletedFilesToo() {
    MAKE_AN_UNDELETED_FILE(folder, cache, held, block);
    block.lift();

    cache->_nextUndeletedRetry = FileCache::Clock::now() + std::chrono::hours(1);
    held.clear();
    cache->wipe();
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)0);
    QCOMPARE(cache->getSizeTotalFiles(), (size_t)0);
    QCOMPARE(directorySize(folder.path()), (size_t)0);
}

void FileCacheTests::testOneCleanEvictsOnlyWhatItNeedsWhenDeletesFail() {
    QTemporaryDir folder;
    auto cache = makeFileCache(folder.path());
    cache->setMinFreeSize(0);
    {
        std::vector<FilePointer> held;
        for (int i = 0; i < 4; ++i) {
            held.push_back(cache->writeFile(TEST_DATA.data(), FileCache::Metadata(getFileKey(i), TEST_DATA.size())));
            QVERIFY(held.back());
            QThread::msleep(10);
        }
    }
    QCOMPARE(cache->getNumCachedFiles(), (size_t)4);

    DeleteBlock block(folder.path());
    if (!block.works()) {
        QSKIP("a delete doesn't fail here even without the rights it needs");
    }
    // Over budget by one file: one file is evicted, its delete fails, and that is the end of this clean. A delete
    // that fails doesn't make the cache evict the next file and the next: the bytes stay counted, and a later clean
    // goes on at the same pace
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Couldn't delete 0[0-3]\\.tmp: .*It still counts toward the cache's size"));
    cache->setMaxSize(3 * ONE_MB);
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)1);
    QCOMPARE(cache->getNumCachedFiles(), (size_t)3);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)4);
    QCOMPARE(cache->getSizeTotalFiles(), 4 * ONE_MB);
    block.lift();
    QCOMPARE(directorySize(folder.path()), cache->getSizeTotalFiles());
}

void FileCacheTests::testAnOverwriteTakesTheOldEntryOutWithoutDeletingTheNewFile() {
    QTemporaryDir folder;
    auto cache = makeFileCache(folder.path());
    cache->setMinFreeSize(0);
    const auto key = getFileKey(0);
    {
        auto first = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()));
        QVERIFY(first);
    }
    QCOMPARE(cache->getNumCachedFiles(), (size_t)1);

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Overwriting 00$"));
    auto again = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()), true);
    QVERIFY(again);
    // One entry under the key, in use: the old one is out of the cache, and its bytes were replaced, not counted twice
    QCOMPARE(cache->getNumTotalFiles(), (size_t)1);
    QCOMPARE(cache->getNumCachedFiles(), (size_t)0);
    QCOMPARE(cache->getSizeTotalFiles(), ONE_MB);

    // A clean over budget has no old entry to evict, so the new file's bytes and entry stay
    cache->setMaxSize(ONE_MB / 2);
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QVERIFY(cache->getFile(key));
    QCOMPARE(directorySize(folder.path()), cache->getSizeTotalFiles());
}

void FileCacheTests::testAFailedOverwriteKeepsTheOldBytesCountedUntilTheyGo() {
    QTemporaryDir folder;
    auto cache = makeFileCache(folder.path());
    cache->setMinFreeSize(0);
    const auto key = getFileKey(0);
    {
        auto first = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()));
        QVERIFY(first);
    }

    DeleteBlock block(folder.path());
    if (!block.works()) {
        QSKIP("a delete doesn't fail here even without the rights it needs");
    }
    // Without the rights the new bytes can't be written: the old entry stays as it was, an unused file, counted
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Overwriting 00$"));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Failed to write 00$"));
    auto again = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()), true);
    QVERIFY(!again);
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)1);
    QCOMPARE(cache->getSizeTotalFiles(), ONE_MB);
    QCOMPARE(cache->getNumCachedFiles(), (size_t)1);

    // and it goes like any unused file when the cache needs the space
    block.lift();
    cache->setMaxSize(ONE_MB / 2);
    QVERIFY(!QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->getNumTotalFiles(), (size_t)0);
    QCOMPARE(cache->getSizeTotalFiles(), (size_t)0);
}

void FileCacheTests::testAFailedOverwriteLeavesASecondHoldersFileAlone() {
    QTemporaryDir folder;
    auto cache = makeFileCache(folder.path());
    cache->setMinFreeSize(0);
    const auto key = getFileKey(0);
    auto holder = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()));
    QVERIFY(holder);

    DeleteBlock block(folder.path());
    if (!block.works()) {
        QSKIP("a delete doesn't fail here even without the rights it needs");
    }
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Overwriting 00$"));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Failed to write 00$"));
    auto again = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()), true);
    QVERIFY(!again);
    block.lift();

    // The file someone still holds keeps its path, also through a due retry while the cache is over budget
    cache->_nextUndeletedRetry = FileCache::Clock::time_point();
    cache->setMaxSize(ONE_MB / 2);
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)1);
    QVERIFY(cache->getFile(key) == holder);
}

void FileCacheTests::testAnOverwriteWhileTheOldFileIsHeldKeepsTheNewOne() {
    QTemporaryDir folder;
    auto cache = makeFileCache(folder.path());
    cache->setMinFreeSize(0);
    const auto key = getFileKey(0);
    auto holder = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()));
    QVERIFY(holder);

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Overwriting 00$"));
    auto again = cache->writeFile(TEST_DATA.data(), FileCache::Metadata(key, TEST_DATA.size()), true);
    QVERIFY(again);
    QVERIFY(again != holder);

    // The old file's holder lets go: the old entry neither comes back under the key nor deletes the path, which now
    // holds the new bytes
    holder.reset();
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->getNumTotalFiles(), (size_t)1);
    QCOMPARE(cache->getNumCachedFiles(), (size_t)0);
    QCOMPARE(cache->getSizeTotalFiles(), ONE_MB);

    // and a clean over budget, with a retry due and the new file held, leaves the new file's bytes and entry alone
    cache->_nextUndeletedRetry = FileCache::Clock::time_point();
    cache->setMaxSize(ONE_MB / 2);
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QVERIFY(cache->getFile(key) == again);
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)1);
    QCOMPARE(directorySize(folder.path()), cache->getSizeTotalFiles());
}

void FileCacheTests::testAFileHeldOpenStaysCountedUntilItCanBeDeleted() {
    QTemporaryDir folder;

    // The case seen on Windows: a cache file that is still open and mapped elsewhere in the app can't be deleted.
    // Elsewhere an open file can be deleted, and the row has nothing to show
    {
        const QString probePath = QDir(folder.path()).absoluteFilePath("held-probe.check");
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::WriteOnly));
        probe.write("x");
        probe.close();
        bool deleteRefused = false;
        {
            storage::FileStorage probeStorage(probePath);
            QVERIFY(probeStorage);
            deleteRefused = !QFile::remove(probePath);
        }
        QFile::remove(probePath);
        if (!deleteRefused) {
            QSKIP("a file held open can be deleted here (only Windows refuses)");
        }
    }

    auto cache = makeFileCache(folder.path());
    cache->setMinFreeSize(0);
    std::vector<FilePointer> held;
    for (int i = 0; i < 3; ++i) {
        held.push_back(cache->writeFile(TEST_DATA.data(), FileCache::Metadata(getFileKey(i), TEST_DATA.size())));
        QVERIFY(held.back());
    }
    cache->setMaxSize(2 * ONE_MB);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)3);

    // The first file held open and mapped, then let go by the cache: it is evicted, and its delete fails
    auto heldOpen = std::make_unique<storage::FileStorage>(QString::fromStdString(held[0]->getFilepath()));
    QVERIFY(*heldOpen);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Couldn't delete 00\\.tmp: .*It still counts toward the cache's size"));
    held[0].reset();
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)1);
    QVERIFY(QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->getNumTotalFiles(), (size_t)3);
    QCOMPARE(cache->getSizeTotalFiles(), 3 * ONE_MB);
    QCOMPARE(cache->getNumCachedFiles(), (size_t)0);

    // Once it is let go, a due retry over budget deletes it, and the cache's count is the folder's again
    heldOpen.reset();
    cache->_nextUndeletedRetry = FileCache::Clock::time_point();
    cache->setMaxSize(2 * ONE_MB);
    QVERIFY(!QFile::exists(cacheFilePath(folder.path(), 0)));
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)2);
    QCOMPARE(cache->getSizeTotalFiles(), 2 * ONE_MB);
    QCOMPARE(directorySize(folder.path()), cache->getSizeTotalFiles());
}

// The median of five timed rounds of one measure; each round and the median are printed as RETRY<n> <what> ...
static double printedMedian(size_t count, const char* what, std::vector<double> rounds) {
    for (size_t i = 0; i < rounds.size(); ++i) {
        qInfo("RETRY%zu %s round %zu: %.3f ms", count, what, i + 1, rounds[i]);
    }
    std::sort(rounds.begin(), rounds.end());
    const double median = rounds[rounds.size() / 2];
    qInfo("RETRY%zu %s median: %.3f ms", count, what, median);
    return median;
}

void FileCacheTests::testOneRetryOfHeldFilesTakesLittleTime() {
    QTemporaryDir folder;

    // A measure for Windows, where a file still open and mapped elsewhere in the app can't be deleted. Elsewhere an
    // open file can be deleted, and the row has nothing to measure
    {
        const QString probePath = QDir(folder.path()).absoluteFilePath("held-probe.check");
        QFile probe(probePath);
        QVERIFY(probe.open(QIODevice::WriteOnly));
        probe.write("x");
        probe.close();
        bool deleteRefused = false;
        {
            storage::FileStorage probeStorage(probePath);
            QVERIFY(probeStorage);
            deleteRefused = !QFile::remove(probePath);
        }
        QFile::remove(probePath);
        if (!deleteRefused) {
            QSKIP("a file held open can be deleted here (only Windows refuses)");
        }
    }

    // As many files as one retry tries, each written, held open and mapped, then let go by the cache: each is evicted
    // and its delete fails
    const size_t count = FileCache::UNDELETED_RETRIES_PER_CLEAN;
    auto cache = makeFileCache(folder.path());
    cache->setMinFreeSize(0);
    cache->setMaxSize(2 * count * ONE_MB);
    std::vector<FilePointer> files;
    std::vector<std::unique_ptr<storage::FileStorage>> heldOpen;
    for (size_t i = 0; i < count; ++i) {
        files.push_back(cache->writeFile(TEST_DATA.data(), FileCache::Metadata(getFileKey((int)i), TEST_DATA.size())));
        QVERIFY(files.back());
        heldOpen.push_back(std::make_unique<storage::FileStorage>(QString::fromStdString(files.back()->getFilepath())));
        QVERIFY(*heldOpen.back());
    }
    cache->setMaxSize(ONE_MB / 2);
    for (size_t i = 0; i < count; ++i) {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Couldn't delete [0-9a-f]{2}\\.tmp: .*It still counts toward the cache's size"));
    }
    files.clear();
    QCOMPARE(cache->_undeletedFiles.size(), count);

    // Three measures, five rounds each; each median says whether a slow round is one round or every round.
    // (a) the free-space query alone, which a clean asks once to learn whether it is over budget
    std::vector<double> roundsA, roundsB, roundsC;
    for (int round = 1; round <= 5; ++round) {
        QElapsedTimer timer;
        timer.start();
        const qint64 bytesFree = QStorageInfo(QString::fromStdString(cache->_dirpath)).bytesFree();
        roundsA.push_back((double)timer.nsecsElapsed() / 1.0e6);
        QVERIFY(bytesFree > 0);
    }
    // (b) one clean over budget with the retry not due: the cache's lock, that query, and no unused file to evict
    for (int round = 1; round <= 5; ++round) {
        cache->_nextUndeletedRetry = FileCache::Clock::now() + std::chrono::hours(1);
        QElapsedTimer timer;
        timer.start();
        cache->setMaxSize(ONE_MB / 2);
        roundsB.push_back((double)timer.nsecsElapsed() / 1.0e6);
        QCOMPARE(cache->_undeletedFiles.size(), count);
    }
    // (c) the same with the retry due: every held file tried once more, each delete refused
    for (int round = 1; round <= 5; ++round) {
        cache->_nextUndeletedRetry = FileCache::Clock::time_point();
        QElapsedTimer timer;
        timer.start();
        cache->setMaxSize(ONE_MB / 2);
        roundsC.push_back((double)timer.nsecsElapsed() / 1.0e6);
        QCOMPARE(cache->_undeletedFiles.size(), count);
    }
    const double medianA = printedMedian(count, "(a) free-space query", roundsA);
    const double medianB = printedMedian(count, "(b) clean, retry not due", roundsB);
    const double medianC = printedMedian(count, "(c) clean, retry due", roundsC);
    // What the retry itself costs is (c) minus (b): under 0.5 ms is fine. (a) and (b) are reported: the query is asked
    // on every clean, over budget or not (it is how clean() learns it), with or without held files
    qInfo("RETRY%zu (c) minus (b): %.3f ms; (a) %.3f ms; (b) %.3f ms", count, medianC - medianB, medianA, medianB);

    // Once they are let go, clearing the cache by hand deletes them all, and the count is the folder's again
    heldOpen.clear();
    cache->wipe();
    QCOMPARE(cache->_undeletedFiles.size(), (size_t)0);
    QCOMPARE(cache->getNumTotalFiles(), (size_t)0);
    QCOMPARE(directorySize(folder.path()), (size_t)0);
}


void FileCacheTests::cleanupTestCase() {
}

