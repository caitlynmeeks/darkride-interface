//
//  FileReleaseTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-12-04.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "FileReleaseTests.h"

#include <algorithm>
#include <cstdint>

#include <gpu/vk/VKFileRelease.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

QTEST_GUILESS_MAIN(FileReleaseTests)

using namespace gpu::vk;

// ---- the deciding

static const uint64_t Q = FILE_RELEASE_QUIET_MS;
static const uint64_t C = FILE_RELEASE_MAKES_CEILING;
static const uint64_t W = FILE_RELEASE_WAKE_MS;
static const uint64_t H = FILE_RELEASE_HELD_MAX_MS;

void FileReleaseTests::testNothingIsDueBeforeTheFirstQuietHasPassed() {
    // the thread's clock starts anywhere: the quiet is counted from its first look, not from 0
    FileReleaseWatch watch;
    QVERIFY(!watch.due(0, 900000));
    QVERIFY(!watch.due(0, 900000 + Q - 1));
    QVERIFY(watch.due(0, 900000 + Q));
}

void FileReleaseTests::testWhenQuietTheFilesGoAtEveryLookAlsoWithNothingMade() {
    FileReleaseWatch watch;
    QVERIFY(!watch.due(0, 0));
    // quiet, and nothing was ever made: due at every look (the loader's files), before and after a letting-go
    for (uint64_t now = Q; now < Q + 20 * FILE_RELEASE_WAKE_MS; now += FILE_RELEASE_WAKE_MS) {
        QVERIFY(watch.due(0, now));
        QCOMPARE(watch.madeSince(0), (uint64_t)0);
        watch.released(0, now);
    }
    // the same after makes that were let go
    const uint64_t last = Q + 19 * W;           // the loop's last look, and its last letting-go
    QVERIFY(!watch.due(7, last + W));           // the makes are seen at this look
    QVERIFY(watch.due(7, last + W + Q));
    QCOMPARE(watch.madeSince(7), (uint64_t)7);
    watch.released(7, last + W + Q);
    QVERIFY(watch.due(7, last + W + Q + W));
    QCOMPARE(watch.madeSince(7), (uint64_t)0);
}

void FileReleaseTests::testOneMakeIsLetGoAfterTheQuietAndNotBefore() {
    FileReleaseWatch watch;
    QVERIFY(!watch.due(0, 1000));
    QVERIFY(watch.due(0, 1000 + Q));            // quiet since the first look
    watch.released(0, 1000 + Q);
    QVERIFY(!watch.due(1, 1000 + Q + 500));     // the make is seen at this look
    QVERIFY(!watch.due(1, 1000 + Q + 1000));
    QVERIFY(!watch.due(1, 1000 + Q + 1999));    // one millisecond short of 2 s since the letting-go
    QVERIFY(watch.due(1, 1000 + Q + Q));        // 2 s since the letting-go: the time ceiling, before the make's own quiet
    QVERIFY(watch.due(1, 1000 + Q + 500 + Q));  // and the quiet since the make
    watch.released(1, 1000 + Q + 500 + Q);
    QCOMPARE(watch.releasedAtMakes, (uint64_t)1);
    QCOMPARE(watch.releasedAtMs, (uint64_t)(1000 + Q + 500 + Q));
}

void FileReleaseTests::testMakesThatKeepComingPutTheQuietOffButNotTheTimeCeiling() {
    FileReleaseWatch watch;
    uint64_t now = 0;
    uint64_t releasedAt = 0;   // before the first letting-go the time is counted from the first look
    uint64_t lettingsGo = 0;
    QVERIFY(!watch.due(0, now));
    // one make a look, never quiet, under the makes ceiling: due exactly when 2 s passed since the last letting-go
    for (uint64_t makes = 1; makes < C; ++makes) {
        now += W;
        const bool want = now - releasedAt >= Q;
        QCOMPARE(watch.due(makes, now), want);
        if (want) {
            watch.released(makes, now);
            releasedAt = now;
            ++lettingsGo;
        }
    }
    QCOMPARE(lettingsGo, (C - 1) * W / Q);
    QVERIFY(lettingsGo >= 10);
    // the makes stop: due at the quiet counted from the last look that saw one, or 2 s after the last letting-go
    const uint64_t first = std::min(now + Q, releasedAt + Q);
    QVERIFY(!watch.due(C - 1, first - 1));
    QVERIFY(watch.due(C - 1, first));
}

void FileReleaseTests::testSparseMakesAreLetGoByTheTimeCeiling() {
    // one make every 1.5 s: never 2 s quiet, and the makes ceiling is minutes away. The looks come every 500 ms.
    FileReleaseWatch watch;
    uint64_t makes = 0;
    uint64_t lastLetGo = 0;
    uint64_t longestGap = 0;
    uint64_t lettingsGo = 0;
    QVERIFY(!watch.due(0, 0));
    for (uint64_t now = W; now <= 60000; now += W) {
        if (now % 1500 == 0) {
            ++makes;
        }
        if (watch.due(makes, now)) {
            watch.released(makes, now);
            longestGap = std::max(longestGap, now - lastLetGo);
            lastLetGo = now;
            ++lettingsGo;
        }
    }
    QVERIFY(makes < C);
    QVERIFY(lettingsGo >= 20);
    QVERIFY(longestGap <= Q + W);   // by 2.5 s at the latest
}

void FileReleaseTests::testAtTheCeilingTheFilesGoAtOnceAndOneUnderItTheyDoNot() {
    FileReleaseWatch watch;
    QVERIFY(!watch.due(0, 100));
    QVERIFY(!watch.due(C - 1, 101));
    QVERIFY(watch.due(C, 102));                 // no quiet at all
    watch.released(C, 102);
    // counted from the last letting-go, not from 0
    QVERIFY(!watch.due(C + C - 1, 103));
    QVERIFY(watch.due(C + C, 104));
    watch.released(C + C, 104);
    // far over it in one look: once
    QVERIFY(watch.due(C * 50, 105));
    watch.released(C * 50, 105);
    QVERIFY(!watch.due(C * 50, 106));
}

void FileReleaseTests::testADueLettingGoStaysDueUntilItIsDone() {
    // held back by a make under way: the thread does not call released(), and the next look is due again
    FileReleaseWatch watch;
    QVERIFY(!watch.due(0, 0));
    QVERIFY(watch.due(C, 1));
    QVERIFY(watch.due(C, 6));
    QVERIFY(watch.due(C, 11));
    QCOMPARE(watch.madeSince(C), C);
    // makes went on meanwhile: still due, and the letting-go then counts from what the thread saw
    QVERIFY(watch.due(C + 3, 16));
    watch.released(C + 3, 16);
    QVERIFY(!watch.due(C + 3, 21));
    QCOMPARE(watch.madeSince(C + 3), (uint64_t)0);
}

void FileReleaseTests::testAClockThatReadsEarlierIsNoTimePassed() {
    FileReleaseWatch watch;
    QVERIFY(!watch.due(1, 50000));
    QVERIFY(!watch.due(1, 10));           // earlier than the change: not a very long time
    QVERIFY(!watch.due(1, 0));
    QVERIFY(!watch.due(1, 50000 + Q - 1));
    QVERIFY(watch.due(1, 50000 + Q));
    // the same for the time since the last letting-go: a clock earlier than it is no time passed
    watch.released(1, 60000);
    QVERIFY(!watch.due(2, 100));          // (the count moves at each look here, so the quiet is not what decides)
    QVERIFY(!watch.due(3, 59999));
    QVERIFY(!watch.due(4, 60000 + Q - 1));
    QVERIFY(watch.due(5, 60000 + Q));
    // and for the hold-back
    QVERIFY(watch.holdBack(60000 + Q));
    QVERIFY(watch.holdBack(7));
    QVERIFY(watch.holdBack(60000 + Q + H - 1));
    QVERIFY(!watch.holdBack(60000 + Q + H));
}

void FileReleaseTests::testACountUnderTheLastLetGoReadsAsNothingMade() {
    FileReleaseWatch watch;
    QVERIFY(!watch.due(0, 0));
    QVERIFY(watch.due(C, 1));
    watch.released(C, 1);
    // the count only rises; a smaller one is no make, never a huge number of them
    QCOMPARE(watch.madeSince(5), (uint64_t)0);
    QVERIFY(!watch.due(5, 10));           // the count moved: the quiet starts again, and no ceiling
    QVERIFY(watch.due(5, 10 + Q));
}

void FileReleaseTests::testHeldBackItLooksAgainSoonForABoundedRun() {
    QCOMPARE(fileReleaseSleepMs(0), FILE_RELEASE_WAKE_MS);
    QCOMPARE(fileReleaseSleepMs(1), FILE_RELEASE_HELD_WAKE_MS);
    QCOMPARE(fileReleaseSleepMs(FILE_RELEASE_HELD_LOOKS), FILE_RELEASE_HELD_WAKE_MS);
    QCOMPARE(fileReleaseSleepMs(FILE_RELEASE_HELD_LOOKS + 1), FILE_RELEASE_WAKE_MS);   // back to the plain looks
    QVERIFY(FILE_RELEASE_HELD_WAKE_MS >= 1);                                           // never a spin
    QVERIFY(FILE_RELEASE_HELD_WAKE_MS * FILE_RELEASE_HELD_LOOKS <= FILE_RELEASE_WAKE_MS);
}

void FileReleaseTests::testAHoldBackEndsAfterItsBoundAndStartsAgainForTheNextOne() {
    FileReleaseWatch watch;
    QVERIFY(!watch.due(0, 0));
    QVERIFY(watch.due(C, 10));
    // held back look after look: until the bound, counted from the FIRST look that held it back
    QVERIFY(watch.holdBack(10));
    QVERIFY(watch.due(C, 15));
    QVERIFY(watch.holdBack(15));
    QVERIFY(watch.due(C + 1, 10 + H - 1));
    QVERIFY(watch.holdBack(10 + H - 1));
    QVERIFY(watch.due(C + 2, 10 + H));
    QVERIFY(!watch.holdBack(10 + H));       // it goes anyway
    QVERIFY(!watch.holdBack(10 + H + 5));   // and stays so until it is done
    watch.released(C + 2, 10 + H + 5);
    QVERIFY(!watch.held);
    // the next due one counts its own time
    QVERIFY(watch.due(C + 2 + C, 50000));
    QVERIFY(watch.holdBack(50000));
    QVERIFY(watch.holdBack(50000 + H - 1));
    QVERIFY(!watch.holdBack(50000 + H));
    watch.released(C + 2 + C, 50000 + H);
    // a hold-back that ended because nothing was due any more (a make broke the quiet) does not count on
    const uint64_t base = 100000;
    const uint64_t made = C + 2 + C;
    QVERIFY(watch.due(made, base));                 // quiet for a long time
    watch.released(made, base);
    QVERIFY(watch.due(made, base + W));             // still quiet: due at every look
    QVERIFY(watch.holdBack(base + W));
    QVERIFY(watch.held);
    QVERIFY(!watch.due(made + 1, base + 2 * W));    // a make: not quiet, and 2 s have not passed since the letting-go
    QVERIFY(!watch.held);
    QVERIFY(watch.due(made + 1, base + 2 * W + Q));
    QVERIFY(watch.holdBack(base + 2 * W + Q));      // a new hold-back, counted from this look
    QVERIFY(watch.holdBack(base + 2 * W + Q + H - 1));
    QVERIFY(!watch.holdBack(base + 2 * W + Q + H));
    // the bound is no shorter than the quiet
    QVERIFY(H >= Q);
}

// ---- by source

static const char* const FOLDER = "libraries/gpu-vk/src/gpu/vk/";

// the tree this test was built from, or empty
static QString sourceRoot() {
    const QString marker = QString(FOLDER) + "VKFileRelease.h";
    QDir dir(QCoreApplication::applicationDirPath());
    for (int up = 0; up < 12; ++up) {
        if (QFile::exists(dir.filePath(marker))) {
            return dir.absolutePath();
        }
        if (!dir.cdUp()) {
            break;
        }
    }
    return QString();
}

// a file's text with its line comments taken out, each line trimmed
static QString codeOf(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    QString code;
    const QStringList lines = QString::fromUtf8(file.readAll()).remove('\r').split(QLatin1Char('\n'));
    for (const QString& line : lines) {
        const int comment = line.indexOf(QStringLiteral("//"));
        code += (comment < 0 ? line : line.left(comment)).trimmed() + QLatin1Char('\n');
    }
    return code;
}

#define NEEDS_THE_SOURCE(root) \
    const QString root = sourceRoot(); \
    if (root.isEmpty()) { \
        QSKIP("the source tree this test was built from is not above the test's folder"); \
    }

void FileReleaseTests::testTheMakesReadSitsInsideItsScopeBySource() {
    NEEDS_THE_SOURCE(root)
    const QString texture = codeOf(root + "/" + FOLDER + "VKTexture.cpp");
    QVERIFY(!texture.isEmpty());
    QCOMPARE(texture.count("StoredMakeScope storedMake;"), 1);
    QCOMPARE(texture.count("storedMake.end();"), 1);
    // the backend reads stored bytes in ONE place; a second one needs its own scope, and fails here until it has it
    QCOMPARE(texture.count("accessStoredMipFaceView("), 1);
    QCOMPARE(texture.count("accessStoredMipFace("), 0);
    const int make = texture.indexOf("VKTexture* VKTexture::syncStored(");
    const int scope = texture.indexOf("StoredMakeScope storedMake;");
    const int read = texture.indexOf("accessStoredMipFaceView(");
    const int end = texture.indexOf("storedMake.end();");
    const int next = texture.indexOf("\nVKTexture* VKTexture::", make + 1);
    QVERIFY(make > 0);
    QVERIFY(scope > make);
    QVERIFY(read > scope);
    QVERIFY(end > read);
    QVERIFY(next < 0 || end < next);   // all in the one function
    // the scope ends itself on a return out of the read, and its two ends are one step each
    const QString header = codeOf(root + "/" + FOLDER + "VKFileRelease.h");
    QCOMPARE(header.count("StoredMakeScope() { beginStoredMake(); }"), 1);
    QCOMPARE(header.count("~StoredMakeScope() { end(); }"), 1);
    QCOMPARE(header.count("endStoredMake();"), 2);   // the declaration and the one call, behind `_open`
}

void FileReleaseTests::testTheBackendArmsAtItsStartAndStopsFirstAtItsEndBySource() {
    NEEDS_THE_SOURCE(root)
    const QString backend = codeOf(root + "/" + FOLDER + "VKBackendDraw.cpp");
    QVERIFY(!backend.isEmpty());
    // each by its own address: the stop of a backend that never armed (no device) changes nothing
    QCOMPARE(backend.count("VKBackend::~VKBackend() {\nstopFileRelease(this);\n"), 1);
    QCOMPARE(backend.count("stopFileRelease("), 1);
    QCOMPARE(backend.count("armFileRelease("), 1);
    QCOMPARE(backend.count("armFileRelease(this);"), 1);
    // the arm is the FIRST statement of the constructor that takes the device: no early return can come before it
    QCOMPARE(backend.count("VKBackend::VKBackend(const vkutil::Context* context) : _context(context), _pipelines(new VKPipelineCache(*context)) {\n"
                           "armFileRelease(this);\n"), 1);
    const int made = backend.indexOf("VKBackend::VKBackend(const vkutil::Context* context)");
    const int arm = backend.indexOf("armFileRelease(this);");
    const int ended = backend.indexOf("VKBackend::~VKBackend() {");
    QVERIFY(made > 0 && arm > made && arm < ended);
    // nothing else in the backend arms or stops it, and nothing on a frame can start the thread
    QDir folder(root + "/" + FOLDER);
    const QStringList names = folder.entryList(QStringList() << "*.cpp" << "*.h", QDir::Files);
    QVERIFY(names.size() > 10);
    for (const QString& name : names) {
        if (name == "VKBackendDraw.cpp" || name == "VKFileRelease.cpp" || name == "VKFileRelease.h") {
            continue;
        }
        const QString code = codeOf(folder.filePath(name));
        QVERIFY2(!code.contains("armFileRelease") && !code.contains("stopFileRelease"), qPrintable(name));
    }
}

void FileReleaseTests::testThePresentThreadsPartIsThreeStepsOnTwoCountsBySource() {
    NEEDS_THE_SOURCE(root)
    const QString release = codeOf(root + "/" + FOLDER + "VKFileRelease.cpp");
    QVERIFY(!release.isEmpty());
    const int head = release.indexOf("void gpu::vk::beginStoredMake() {\n");
    const int end = release.indexOf("FileReleaseCounts gpu::vk::fileReleaseCounts() {\n", head);
    QVERIFY(head > 0 && end > head);
    const QString part = release.mid(head, end - head);
    QCOMPARE(part, QString("void gpu::vk::beginStoredMake() {\n"
                           "_makes.fetch_add(1, std::memory_order_relaxed);\n"
                           "_makesUnderWay.fetch_add(1, std::memory_order_release);\n"
                           "}\n"
                           "\n"
                           "void gpu::vk::endStoredMake() {\n"
                           "_makesUnderWay.fetch_sub(1, std::memory_order_release);\n"
                           "}\n"
                           "\n"));
}

void FileReleaseTests::testTheThreadWaitsForAMakeIsWaitedForAndHasTheOneCallBySource() {
    NEEDS_THE_SOURCE(root)
    const QString release = codeOf(root + "/" + FOLDER + "VKFileRelease.cpp");
    QVERIFY(!release.isEmpty());
    QCOMPARE(release.count("thread->wait();"), 1);
    QVERIFY(!release.contains("detach"));
    QCOMPARE(release.count("releaseOpenKtxFiles();"), 1);
    QCOMPARE(release.count("start(QThread::NormalPriority);"), 1);
    QCOMPARE(release.count("->start("), 1);
    // each thread has its own stop, set once under the mutex by the stop that ends it; no arm puts one back
    QCOMPARE(release.count("bool _stop { false };"), 1);
    QCOMPARE(release.count("thread->_stop = true;"), 1);
    QCOMPARE(release.count("_stop = false;"), 0);
    QCOMPARE(release.count("[this] { return _stop; }"), 1);
    const int stopHead = release.indexOf("void gpu::vk::stopFileRelease(const void* backend) {\n");
    const int notArmed = release.indexOf("if (!wasArmed) {\nreturn;\n}\n", stopHead);
    const int othersLeft = release.indexOf("if (!_armed.empty()) {\nreturn;\n}\n", notArmed);
    const int setStop = release.indexOf("thread->_stop = true;", othersLeft);
    const int waited = release.indexOf("thread->wait();", setStop);
    QVERIFY(stopHead > 0 && notArmed > stopHead && othersLeft > notArmed && setStop > othersLeft && waited > setStop);
    // in the thread's loop: the sleep's lock ends, THEN the read of the makes under way, THEN the letting-go
    const int run = release.indexOf("void run() override {\n");
    const int sleepEnds = release.indexOf("return;\n}\n}\n", run);
    const int underWay = release.indexOf("if (_makesUnderWay.load(std::memory_order_acquire) != 0) {\n", run);
    const int holdBack = release.indexOf("if (watch.holdBack(now)) {\n", underWay);
    const int putOff = release.indexOf("continue;\n}\n", holdBack);
    QVERIFY(holdBack > underWay);
    QCOMPARE(release.count("forced = true;"), 1);
    const int letGo = release.indexOf("releaseOpenKtxFiles();", run);
    QVERIFY(run > 0 && sleepEnds > run && underWay > sleepEnds && putOff > underWay && letGo > putOff);
    // nobody else in the backend lets the files go, and the header stays out of the backend's other files
    QDir folder(root + "/" + FOLDER);
    const QStringList names = folder.entryList(QStringList() << "*.cpp" << "*.h", QDir::Files);
    QVERIFY(names.size() > 10);
    for (const QString& name : names) {
        const QString code = codeOf(folder.filePath(name));
        if (name != "VKFileRelease.cpp") {
            QVERIFY2(!code.contains("releaseOpenKtxFiles"), qPrintable(name));
        }
        const bool mayInclude = name == "VKFileRelease.cpp" || name == "VKTexture.cpp" || name == "VKBackendDraw.cpp";
        if (!mayInclude) {
            QVERIFY2(!code.contains("VKFileRelease.h\""), qPrintable(name));
        }
    }
}

// ---- the real thread, with no file open (the gpu library's list is empty: its letting-go is a swap of nothing)

static int backendA = 0;   // two addresses: the keys of two backends
static int backendB = 0;
static int backendNone = 0;   // one that never arms (a backend with no device)

void FileReleaseTests::testTheRealThreadLetsGoHoldsBackForAMakeAndStops() {
    QVERIFY(!fileReleaseCounts().running);
    QCOMPARE(fileReleaseCounts().releases, (uint64_t)0);
    // a make before any backend: the counts move, no thread starts
    {
        StoredMakeScope early;
        QCOMPARE(fileReleaseCounts().makesUnderWay, (uint64_t)1);
    }
    QCOMPARE(fileReleaseCounts().makesUnderWay, (uint64_t)0);
    QCOMPARE(fileReleaseCounts().makes, (uint64_t)1);
    QVERIFY(!fileReleaseCounts().running);

    armFileRelease(&backendA);
    armFileRelease(&backendA);   // the same backend twice is once
    QVERIFY(fileReleaseCounts().running);
    QCOMPARE(fileReleaseCounts().armed, (uint64_t)1);
    QCOMPARE(fileReleaseCounts().starts, (uint64_t)1);

    // the ceiling, with one make still under way: due at the next look, and held back while the scope is open
    {
        StoredMakeScope open;
        for (uint64_t at = 0; at < FILE_RELEASE_MAKES_CEILING; ++at) {
            StoredMakeScope make;
            make.end();
            make.end();   // twice is once
        }
        QCOMPARE(fileReleaseCounts().makesUnderWay, (uint64_t)1);
        QTRY_VERIFY_WITH_TIMEOUT(fileReleaseCounts().heldBack >= 3, 30000);
        // (a machine so loaded that this took the hold-back's whole bound has a forced one instead: the next row's)
        if (fileReleaseCounts().forced == 0) {
            QCOMPARE(fileReleaseCounts().releasesAfterMakes, (uint64_t)0);
        }
    }
    // the scope closed: the files go (a loaded machine gets a long time)
    QTRY_VERIFY_WITH_TIMEOUT(fileReleaseCounts().releasesAfterMakes >= 1, 30000);
    // then the quiet: more lettings-go with nothing made
    const uint64_t before = fileReleaseCounts().releases;
    const uint64_t afterMakes = fileReleaseCounts().releasesAfterMakes;
    QTRY_VERIFY_WITH_TIMEOUT(fileReleaseCounts().releases >= before + 2, 30000);
    QCOMPARE(fileReleaseCounts().releasesAfterMakes, afterMakes);

    stopFileRelease(&backendA);
    QVERIFY(!fileReleaseCounts().running);
    QCOMPARE(fileReleaseCounts().joins, (uint64_t)1);
    stopFileRelease(&backendA);   // twice is safe
    QCOMPARE(fileReleaseCounts().joins, (uint64_t)1);
    const uint64_t releases = fileReleaseCounts().releases;
    // a make after the stop moves the counts and starts nothing
    {
        StoredMakeScope late;
    }
    QVERIFY(!fileReleaseCounts().running);
    QTest::qWait(2 * (int)FILE_RELEASE_WAKE_MS);
    QCOMPARE(fileReleaseCounts().releases, releases);
}

void FileReleaseTests::testAHeldBackLettingGoIsForcedAfterItsBound() {
    const FileReleaseCounts start = fileReleaseCounts();
    QVERIFY(!start.running);
    armFileRelease(&backendA);
    {
        // one make that stays under way for longer than the bound, with the makes ceiling reached
        StoredMakeScope open;
        for (uint64_t at = 0; at < FILE_RELEASE_MAKES_CEILING; ++at) {
            StoredMakeScope make;
        }
        QTRY_VERIFY_WITH_TIMEOUT(fileReleaseCounts().forced >= start.forced + 1, 30000);
        QCOMPARE(fileReleaseCounts().makesUnderWay, (uint64_t)1);   // it went WITH the make under way
        QVERIFY(fileReleaseCounts().heldBack > start.heldBack);     // after being held back
        QVERIFY(fileReleaseCounts().releasesAfterMakes >= start.releasesAfterMakes + 1);
    }
    stopFileRelease(&backendA);
    QVERIFY(!fileReleaseCounts().running);
}

void FileReleaseTests::testTheThreadEndsWithTheLastArmedBackend() {
    const FileReleaseCounts start = fileReleaseCounts();
    QVERIFY(!start.running);
    QCOMPARE(start.armed, (uint64_t)0);
    QCOMPARE(start.starts, start.joins);

    // a stop by a backend that never armed, with nothing armed: nothing
    stopFileRelease(&backendNone);
    QCOMPARE(fileReleaseCounts().joins, start.joins);

    armFileRelease(&backendA);
    armFileRelease(&backendB);   // a second backend: one more key, the same thread
    QCOMPARE(fileReleaseCounts().armed, (uint64_t)2);
    QCOMPARE(fileReleaseCounts().starts, start.starts + 1);
    QVERIFY(fileReleaseCounts().running);

    // a stop by a backend that never armed, with two armed: nothing
    stopFileRelease(&backendNone);
    QCOMPARE(fileReleaseCounts().armed, (uint64_t)2);
    QVERIFY(fileReleaseCounts().running);

    stopFileRelease(&backendA);   // the first one ends: the thread goes on for the other
    QCOMPARE(fileReleaseCounts().armed, (uint64_t)1);
    QVERIFY(fileReleaseCounts().running);
    QCOMPARE(fileReleaseCounts().joins, start.joins);
    stopFileRelease(&backendA);   // again: still nothing, it is not armed any more
    QCOMPARE(fileReleaseCounts().armed, (uint64_t)1);
    QVERIFY(fileReleaseCounts().running);
    // it still works: lettings-go at the quiet
    const uint64_t before = fileReleaseCounts().releases;
    QTRY_VERIFY_WITH_TIMEOUT(fileReleaseCounts().releases >= before + 1, 30000);

    stopFileRelease(&backendB);   // the last one: the thread is waited for and ended
    QCOMPARE(fileReleaseCounts().armed, (uint64_t)0);
    QVERIFY(!fileReleaseCounts().running);
    QCOMPARE(fileReleaseCounts().joins, start.joins + 1);

    // an arm right after the last stop: a NEW thread, the old one already waited for; many times over, each
    // stop returns. (This row arms and stops one after the other on ONE thread, so it cannot meet an arm that
    // crosses a stop. What rules that crossing out is each thread's OWN stop flag, pinned by source in
    // testTheThreadWaitsForAMakeIsWaitedForAndHasTheOneCallBySource.)
    for (int round = 0; round < 50; ++round) {
        armFileRelease(&backendB);
        QVERIFY(fileReleaseCounts().running);
        QCOMPARE(fileReleaseCounts().starts, start.starts + 2 + round);
        QCOMPARE(fileReleaseCounts().joins, start.joins + 1 + round);
        stopFileRelease(&backendB);
        QVERIFY(!fileReleaseCounts().running);
        QCOMPARE(fileReleaseCounts().joins, start.joins + 2 + round);
    }
    QCOMPARE(fileReleaseCounts().armed, (uint64_t)0);
}
