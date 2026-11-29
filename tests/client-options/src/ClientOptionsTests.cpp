//
//  ClientOptionsTests.cpp
//  tests/client-options/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "ClientOptionsTests.h"

#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QList>

#include <ClientOptions.h>

QTEST_GUILESS_MAIN(ClientOptionsTests)

namespace {

// parses the words as main() would hand them (the program's name first)
const ClientOptions& parsed(const QList<QByteArray>& words) {
    std::vector<const char*> argv { "darkride" };
    for (const QByteArray& word : words) {
        argv.push_back(word.constData());
    }
    ClientOptions::parse((int)argv.size(), argv.data());
    return ClientOptions::get();
}

}   // namespace

void ClientOptionsTests::testALinkAsABareWord() {
    for (const char* link : { "hifi://plaza/1,2,3", "darkride://plaza", "tivoli://plaza", "DARKRIDE://Plaza" }) {
        const ClientOptions& options = parsed({ "--", link });
        QVERIFY(options.hasUrl);
        QCOMPARE(options.url, QString(link));
    }
    QVERIFY(!parsed({}).hasUrl);
}

void ClientOptionsTests::testUrlOptionWins() {
    const ClientOptions& options = parsed({ "--url", "hifi://first", "--", "hifi://second" });
    QVERIFY(options.hasUrl);
    QCOMPARE(options.url, QString("hifi://first"));
}

// A typed --url and a clicked link are told apart (the crash-safe start leaves a typed --url alone, never a link). After
// "--" the quoted link is ONE word: no option inside its text is read, so a link can't pass for a typed --url nor turn
// anything off.
void ClientOptionsTests::testUrlFromLink() {
    const ClientOptions& link = parsed({ "--", "darkride://x --url y" });
    QVERIFY(link.hasUrl);
    QVERIFY(link.urlFromLink);
    QCOMPARE(link.url, QString("darkride://x --url y"));

    const ClientOptions& carrying = parsed({ "--", "darkride://x --allowMultipleInstances --testScript y" });
    QVERIFY(carrying.hasUrl);
    QVERIFY(carrying.urlFromLink);
    QVERIFY(!carrying.allowMultipleInstances);
    QVERIFY(carrying.testScript.isEmpty());

    const ClientOptions& typed = parsed({ "--url", "y" });
    QVERIFY(typed.hasUrl);
    QVERIFY(!typed.urlFromLink);
    QCOMPARE(typed.url, QString("y"));

    const ClientOptions& both = parsed({ "--url", "y", "--", "darkride://x" });
    QVERIFY(both.hasUrl);
    QVERIFY(!both.urlFromLink);
    QCOMPARE(both.url, QString("y"));

    QVERIFY(!parsed({}).urlFromLink);
}

// a bare word that is not a link is no address: a file, a web page, the second word of --traceFile or --testScript
void ClientOptionsTests::testOnlyALinkIsTakenAsABareWord() {
    QVERIFY(!parsed({ "--", "file:///tmp/world.json" }).hasUrl);
    QVERIFY(!parsed({ "--", "https://example.com/" }).hasUrl);
    QVERIFY(!parsed({ "--", "plaza" }).hasUrl);
    // the link must be the FIRST bare word
    QVERIFY(!parsed({ "--", "something", "hifi://plaza" }).hasUrl);
    const ClientOptions& traced = parsed({ "--traceFile", "trace.json", "10" });
    QVERIFY(!traced.hasUrl);
    QCOMPARE(traced.traceDuration, 10.0f);
}

void ClientOptionsTests::testWordsAfterTheLinkAreNotOptions_data() {
    QTest::addColumn<QList<QByteArray>>("words");
    // more words behind the handler line's "--" and the link
    QTest::newRow("a test script") << QList<QByteArray> { "--", "hifi://plaza", "--testScript", "https://example.com/a.js", "quitWhenFinished" };
    QTest::newRow("tokens") << QList<QByteArray> { "--", "hifi://plaza", "--tokens", "{\"access_token\":\"x\"}" };
    QTest::newRow("scripts and cache") << QList<QByteArray> { "--", "hifi://plaza", "--scripts", "C:/x", "--cache", "C:/y" };
    QTest::newRow("a second address") << QList<QByteArray> { "--", "hifi://plaza", "--url", "hifi://elsewhere" };
    QTest::newRow("with equals signs") << QList<QByteArray> { "--", "hifi://plaza", "--testScript=https://example.com/a.js",
                                                              "--defaultScriptsOverride=C:/x.js", "--listenPort=1" };
    QTest::newRow("switches") << QList<QByteArray> { "--", "hifi://plaza", "--allowMultipleInstances", "--noAudioInput",
                                                     "--standalone", "--disableWatchdog", "--system-cursor" };
    QTest::newRow("the rest") << QList<QByteArray> { "--", "hifi://plaza", "--traceFile", "t", "10", "--protocolVersion", "p",
                                                     "--replaceAvatarURL", "u", "--avatarURL", "u", "--displayName", "n",
                                                     "--setBookmark", "a=b", "--clientLabel", "l", "--display", "d",
                                                     "--disable-displays", "d", "--disable-inputs", "i",
                                                     "--concurrent-downloads", "99", "--testResultsLocation", "r" };
}

void ClientOptionsTests::testWordsAfterTheLinkAreNotOptions() {
    QFETCH(QList<QByteArray>, words);
    const ClientOptions& options = parsed(words);
    QVERIFY(options.hasUrl);
    QCOMPARE(options.url, QString("hifi://plaza"));
    QVERIFY(options.testScript.isEmpty());
    QVERIFY(!options.testQuitWhenFinished);
    QVERIFY(options.testResultsLocation.isEmpty());
    QVERIFY(!options.hasTokens);
    QVERIFY(options.tokens.isEmpty());
    QVERIFY(options.scriptsPath.isEmpty());
    QVERIFY(options.cacheDirectory.isEmpty());
    QVERIFY(options.defaultScriptsOverride.isEmpty());
    QCOMPARE(options.listenPort, -1);
    QVERIFY(options.traceFile.isEmpty());
    QCOMPARE(options.traceDuration, 0.0f);
    QVERIFY(options.protocolVersionFile.isEmpty());
    QVERIFY(options.replaceAvatarUrl.isEmpty());
    QVERIFY(options.avatarUrl.isEmpty());
    QVERIFY(options.displayName.isEmpty());
    QVERIFY(options.setBookmark.isEmpty());
    QVERIFY(options.clientLabel.isEmpty());
    QVERIFY(options.displays.isEmpty());
    QVERIFY(options.disabledDisplays.isEmpty());
    QVERIFY(options.disabledInputs.isEmpty());
    QCOMPARE(options.concurrentDownloads, -1);
    QVERIFY(!options.noAudioInput);
    QVERIFY(!options.standalone);
    QVERIFY(!options.disableWatchdog);
    QVERIFY(!options.systemCursor);
}

// our own launches (the test kits, a launcher that signs the player in) pass options beside --url: unchanged
void ClientOptionsTests::testOptionsStillWorkWithUrl() {
    const ClientOptions& options = parsed({ "--url", "hifi://localhost:49102", "--tokens", "{}", "--testScript", "tour.js",
                                            "quitWhenFinished", "--clientLabel", "TEST" });
    QVERIFY(options.hasUrl);
    QCOMPARE(options.url, QString("hifi://localhost:49102"));
    QVERIFY(options.hasTokens);
    QCOMPARE(options.testScript, QString("tour.js"));
    QVERIFY(options.testQuitWhenFinished);
    QCOMPARE(options.clientLabel, QString("TEST"));
}

// The team's test harness starts clients through "open --args" with two macOS defaults first: a single-dash name
// and a bare value after each (a log path, NO). Those values are bare words and never a link; the options after
// them work as before.
void ClientOptionsTests::testTheTestHarnessLaunch() {
    const QList<QByteArray> defaults { "-DarkrideTestRun", "/Users/someone/tests/observer.log", "-NSAutoFillHeuristicsEnabled", "NO" };
    const ClientOptions& options = parsed(defaults + QList<QByteArray> { "--allowMultipleInstances", "--url", "hifi://localhost:43102",
                                                                      "--testScript", "tour.js", "quitWhenFinished", "--tokens", "{}" });
    QVERIFY(options.hasUrl);
    QCOMPARE(options.url, QString("hifi://localhost:43102"));
    QVERIFY(options.allowMultipleInstances);
    QCOMPARE(options.testScript, QString("tour.js"));
    QVERIFY(options.testQuitWhenFinished);
    QVERIFY(options.hasTokens);
    // and with no address at all, none is made up from the defaults' values
    const ClientOptions& noAddress = parsed(defaults + QList<QByteArray> { "--allowMultipleInstances" });
    QVERIFY(!noAddress.hasUrl);
    QVERIFY(noAddress.url.isEmpty());
    QVERIFY(noAddress.allowMultipleInstances);
}

// Bare words nothing used are counted (for one log line, the count only): not the link that was taken, not the
// second word of --traceFile or --testScript.
void ClientOptionsTests::testIgnoredStartWordsAreCounted() {
    QCOMPARE(parsed({}).ignoredStartWords, 0);
    QCOMPARE(parsed({ "--", "hifi://localhost:43102" }).ignoredStartWords, 0);
    QCOMPARE(parsed({ "--url", "hifi://localhost:43102" }).ignoredStartWords, 0);
    QCOMPARE(parsed({ "--testScript", "tour.js", "quitWhenFinished", "--traceFile", "trace.json", "30" }).ignoredStartWords, 0);
    // a word that is no link, a link that is not first, a link beside --url, words after the taken link
    QCOMPARE(parsed({ "notes.txt" }).ignoredStartWords, 1);
    QCOMPARE(parsed({ "notes.txt", "hifi://localhost:43102" }).ignoredStartWords, 2);
    QCOMPARE(parsed({ "--url", "hifi://localhost:43102", "--", "hifi://elsewhere" }).ignoredStartWords, 1);
    QCOMPARE(parsed({ "--", "hifi://localhost:43102", "--tokens", "{}" }).ignoredStartWords, 2);
    // the test harness's two macOS defaults: their values are bare words nothing uses
    QCOMPARE(parsed({ "-DarkrideTestRun", "/Users/someone/tests/observer.log", "-NSAutoFillHeuristicsEnabled", "NO",
                      "--url", "hifi://localhost:43102" }).ignoredStartWords, 2);
}

// main() hands the Application only the words before "--"
void ClientOptionsTests::testOptionWordCount() {
    const auto count = [](const QList<QByteArray>& words) {
        std::vector<const char*> argv { "darkride" };
        for (const QByteArray& word : words) {
            argv.push_back(word.constData());
        }
        return ClientOptions::optionWordCount((int)argv.size(), argv.data());
    };
    QCOMPARE(count({}), 1);
    QCOMPARE(count({ "--url", "hifi://plaza", "--tokens", "{}" }), 5);
    QCOMPARE(count({ "--", "hifi://plaza" }), 1);
    QCOMPARE(count({ "--", "hifi://plaza", "--more", "words" }), 1);
    QCOMPARE(count({ "--allowMultipleInstances", "--", "hifi://plaza", "--", "again" }), 2);
    // only the word "--" itself ends the options
    QCOMPARE(count({ "--url", "hifi://plaza", "---", "-", "--x" }), 6);
}

// Vulkan step (c): the graphics backend choice (--graphics-backend, DARKRIDE_GRAPHICS_BACKEND)

void ClientOptionsTests::init() {
    qunsetenv("DARKRIDE_GRAPHICS_BACKEND");
}

void ClientOptionsTests::testNothingAsked() {
    QVERIFY(parsed({}).graphicsBackend.isEmpty());
    QVERIFY(parsed({ "--url", "darkride://plaza" }).graphicsBackend.isEmpty());
}

void ClientOptionsTests::testOptionAndEnvironment() {
    QCOMPARE(parsed({ "--graphics-backend", "vulkan" }).graphicsBackend, QString("vulkan"));
    QCOMPARE(parsed({ "--graphics-backend=opengl" }).graphicsBackend, QString("opengl"));
    qputenv("DARKRIDE_GRAPHICS_BACKEND", "vulkan");
    QCOMPARE(parsed({}).graphicsBackend, QString("vulkan"));
    // the option wins over the environment
    QCOMPARE(parsed({ "--graphics-backend", "opengl" }).graphicsBackend, QString("opengl"));
}

void ClientOptionsTests::testALinkCannotCarryTheOption_data() {
    QTest::addColumn<QByteArray>("link");
    QTest::newRow("words after a space") << QByteArray("darkride://plaza --graphics-backend vulkan");
    QTest::newRow("with an equals sign") << QByteArray("darkride://plaza --graphics-backend=vulkan");
    QTest::newRow("in the path") << QByteArray("darkride://plaza/--graphics-backend/vulkan");
    QTest::newRow("in the query") << QByteArray("darkride://plaza?--graphics-backend=vulkan");
    QTest::newRow("percent-encoded") << QByteArray("darkride://plaza%20--graphics-backend%20vulkan");
    QTest::newRow("quotes closed early") << QByteArray("darkride://plaza\" --graphics-backend \"vulkan");
    QTest::newRow("a tab and a new line") << QByteArray("darkride://plaza\t--graphics-backend\nvulkan");
}

// A link reaches the parser as ONE word: the value of --url (the launcher, the system's handler line with its
// quoted "%1"), or a bare word. Whatever that word holds, it is an address and never an option.
void ClientOptionsTests::testALinkCannotCarryTheOption() {
    QFETCH(QByteArray, link);
    const ClientOptions& asValue = parsed({ "--url", link });
    QVERIFY(asValue.graphicsBackend.isEmpty());
    QCOMPARE(asValue.url, QString::fromUtf8(link));
    QVERIFY(parsed({ link }).graphicsBackend.isEmpty());
    QVERIFY(parsed({ "--url=" + link }).graphicsBackend.isEmpty());
}
