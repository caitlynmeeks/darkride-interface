//
//  UpdaterCommonTests.cpp
//  tests/updater-common/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "UpdaterCommonTests.h"

#include <QtTest/QtTest>

#include "updater/UpdaterCommon.h"

QTEST_GUILESS_MAIN(UpdaterCommonTests)

using namespace UpdaterCommon;

namespace {
const QString RELEASES = QStringLiteral("https://github.com/caitlynmeeks/darkride-interface/releases/");
} // namespace

// The control rows: links on our own hosts come back as they are.
void UpdaterCommonTests::testNotesLinkKept_data() {
    QTest::addColumn<QString>("link");
    QTest::newRow("GitHub release page (control)") << RELEASES + "tag/v1.1.5.4";
    QTest::newRow("darkride.ai page") << QStringLiteral("https://darkride.ai/updates/1.1.5.4");
    QTest::newRow("update host page") << QStringLiteral("https://updates.darkride.ai/notes/1.1.5.4.html");
    QTest::newRow("a query and an anchor") << QStringLiteral("https://darkride.ai/updates?v=1.1.5.4#windows");
}

void UpdaterCommonTests::testNotesLinkKept() {
    QFETCH(QString, link);
    QCOMPARE(filteredNotesUrl(QUrl(link)), QUrl(link));
}

void UpdaterCommonTests::testNotesLinkDropped_data() {
    QTest::addColumn<QString>("link");
    // security's n1 rows: dot segments can't walk out of the releases folder
    QTest::newRow("../ out of releases") << RELEASES + "../../../someone/else";
    QTest::newRow("%2e%2e out of releases") << RELEASES + "%2e%2e/%2E%2E/%2e%2e/someone/else";
    QTest::newRow("mixed .%2e") << RELEASES + ".%2e/.%2e/.%2e/someone/else";
    QTest::newRow("./ segment") << RELEASES + "./tag/v1.1.5.4";
    QTest::newRow("../ on darkride.ai") << QStringLiteral("https://darkride.ai/updates/../x");
    // our hosts only, https only
    QTest::newRow("http") << QStringLiteral("http://darkride.ai/updates/1.1.5.4");
    QTest::newRow("another host") << QStringLiteral("https://example.com/darkride.ai/updates");
    QTest::newRow("our name inside another host") << QStringLiteral("https://darkride.ai.example.com/updates");
    QTest::newRow("our name at the end of another") << QStringLiteral("https://notdarkride.ai/updates");
    QTest::newRow("a trailing dot") << QStringLiteral("https://darkride.ai./updates");
    QTest::newRow("a user") << QStringLiteral("https://someone@darkride.ai/updates");
    QTest::newRow("a user and password") << QStringLiteral("https://a:b@darkride.ai/updates");
    QTest::newRow("a port") << QStringLiteral("https://darkride.ai:8443/updates");
    QTest::newRow("GitHub, another repo") << QStringLiteral("https://github.com/someone/else/releases/tag/v1");
    const QString repo = QStringLiteral("https://github.com/caitlynmeeks/darkride-interface/");
    QTest::newRow("GitHub, beside releases") << repo + "issues/1";
    QTest::newRow("GitHub, releases- look-alike") << repo + "releases-x/1";
    QTest::newRow("GitHub, an encoded slash")
        << QStringLiteral("https://github.com/caitlynmeeks%2Fdarkride-interface/releases/x");
    QTest::newRow("GitHub, another host's path")
        << QStringLiteral("https://gist.github.com/caitlynmeeks/darkride-interface/releases/x");
    QTest::newRow("file") << QStringLiteral("file:///etc/passwd");
    QTest::newRow("javascript") << QStringLiteral("javascript:alert(1)");
    QTest::newRow("data") << QStringLiteral("data:text/html,hello");
    QTest::newRow("empty") << QString();
    QTest::newRow("not a link") << QStringLiteral("https://");
}

void UpdaterCommonTests::testNotesLinkDropped() {
    QFETCH(QString, link);
    QVERIFY2(filteredNotesUrl(QUrl(link)).isEmpty(), qPrintable(filteredNotesUrl(QUrl(link)).toString()));
}

void UpdaterCommonTests::testParseVersion_data() {
    QTest::addColumn<QString>("text");
    QTest::addColumn<bool>("good");
    QTest::addColumn<QList<int>>("numbers");
    QTest::newRow("1.1.5.3") << QStringLiteral("1.1.5.3") << true << QList<int>{ 1, 1, 5, 3 };
    QTest::newRow("1.1.6") << QStringLiteral("1.1.6") << true << QList<int>{ 1, 1, 6 };
    QTest::newRow("one number") << QStringLiteral("2") << true << QList<int>{ 2 };
    QTest::newRow("leading zero") << QStringLiteral("1.01") << true << QList<int>{ 1, 1 };
    QTest::newRow("99999") << QStringLiteral("1.99999") << true << QList<int>{ 1, 99999 };
    QTest::newRow("empty") << QString() << false << QList<int>{};
    QTest::newRow("empty part") << QStringLiteral("1..2") << false << QList<int>{};
    QTest::newRow("ends in a dot") << QStringLiteral("1.1.") << false << QList<int>{};
    QTest::newRow("beta suffix") << QStringLiteral("1.1.5.3-beta") << false << QList<int>{};
    QTest::newRow("a space") << QStringLiteral("1.1.5.3 ") << false << QList<int>{};
    QTest::newRow("a sign") << QStringLiteral("+1.1") << false << QList<int>{};
    QTest::newRow("minus") << QStringLiteral("1.-1") << false << QList<int>{};
    QTest::newRow("v prefix") << QStringLiteral("v1.1") << false << QList<int>{};
    QTest::newRow("five numbers") << QStringLiteral("1.1.5.3.1") << false << QList<int>{};
    QTest::newRow("100000") << QStringLiteral("1.100000") << false << QList<int>{};
    QTest::newRow("Arabic-Indic digits") << QString::fromUtf8("1.\xd9\xa1") << false << QList<int>{};
}

void UpdaterCommonTests::testParseVersion() {
    QFETCH(QString, text);
    QFETCH(bool, good);
    QFETCH(QList<int>, numbers);
    QList<int> got{ 7 };
    QCOMPARE(parseVersion(text, &got), good);
    QCOMPARE(got, numbers);
}

void UpdaterCommonTests::testCompareVersions_data() {
    QTest::addColumn<QString>("a");
    QTest::addColumn<QString>("b");
    QTest::addColumn<int>("order");
    QTest::newRow("4 numbers below 3") << QStringLiteral("1.1.5.3") << QStringLiteral("1.1.6") << -1;
    QTest::newRow("a trailing 0 is equal") << QStringLiteral("1.1.6") << QStringLiteral("1.1.6.0") << 0;
    QTest::newRow("same") << QStringLiteral("1.1.5.3") << QStringLiteral("1.1.5.3") << 0;
    QTest::newRow("by number, not by text") << QStringLiteral("1.1.10") << QStringLiteral("1.1.9") << 1;
    QTest::newRow("4th by number") << QStringLiteral("1.1.5.10") << QStringLiteral("1.1.5.9") << 1;
    QTest::newRow("major first") << QStringLiteral("2.0") << QStringLiteral("1.99.99.99") << 1;
}

void UpdaterCommonTests::testCompareVersions() {
    QFETCH(QString, a);
    QFETCH(QString, b);
    QFETCH(int, order);
    bool ok = false;
    QCOMPARE(compareVersions(a, b, &ok), order);
    QVERIFY(ok);
    QCOMPARE(compareVersions(b, a, &ok), -order);
    QVERIFY(ok);
    QCOMPARE(versionLess(a, b), order < 0);
}

// A downgrade check must never be fooled by text that isn't a version, either way round.
void UpdaterCommonTests::testNotAVersionIsNeverLess() {
    bool ok = true;
    QCOMPARE(compareVersions(QStringLiteral("1.1.5.3"), QStringLiteral("1.1.6-beta"), &ok), 0);
    QVERIFY(!ok);
    QVERIFY(!versionLess(QStringLiteral("1.1.5.3"), QStringLiteral("1.1.6-beta")));
    QVERIFY(!versionLess(QStringLiteral("1.1.6-beta"), QStringLiteral("1.1.5.3")));
    QVERIFY(!versionLess(QString(), QStringLiteral("1.1.6")));
    QVERIFY(!versionLess(QStringLiteral("1.1.5.3"), QString()));
    QVERIFY(versionLess(QStringLiteral("1.1.5.3"), QStringLiteral("1.1.6")));   // the control
}

void UpdaterCommonTests::testPackageVersion_data() {
    QTest::addColumn<QString>("version");
    QTest::addColumn<QString>("package");
    QTest::newRow("1.1.5.3") << QStringLiteral("1.1.5.3") << QStringLiteral("1.1.503");
    QTest::newRow("1.1.6") << QStringLiteral("1.1.6") << QStringLiteral("1.1.600");
    QTest::newRow("1.1.6.1") << QStringLiteral("1.1.6.1") << QStringLiteral("1.1.601");
    QTest::newRow("4th 99") << QStringLiteral("1.1.5.99") << QStringLiteral("1.1.599");
    QTest::newRow("1.2") << QStringLiteral("1.2") << QStringLiteral("1.2.0");
    QTest::newRow("1.1.5.10 above 1.1.5.9") << QStringLiteral("1.1.5.10") << QStringLiteral("1.1.510");
    QTest::newRow("4th 100: breaks, refused") << QStringLiteral("1.1.5.100") << QString();
    QTest::newRow("not a version") << QStringLiteral("1.1.5.3-beta") << QString();
    QTest::newRow("empty") << QString() << QString();
}

void UpdaterCommonTests::testPackageVersion() {
    QFETCH(QString, version);
    QFETCH(QString, package);
    QCOMPARE(packageVersion(version), package);
}

// #514: the can't-write kind is told apart from the two that dragging into Applications fixes
void UpdaterCommonTests::testMacPlace_data() {
    QTest::addColumn<QString>("bundlePath");
    QTest::addColumn<bool>("parentWritable");
    QTest::addColumn<int>("place");
    const int can = int(MacPlace::CanUpdate), move = int(MacPlace::NotInApplications), noWrite = int(MacPlace::NoWriteAccess);
    QTest::newRow("Applications, writable") << QStringLiteral("/Applications/Darkride.app") << true << can;
    QTest::newRow("Applications, not writable (#514)") << QStringLiteral("/Applications/Darkride.app") << false << noWrite;
    QTest::newRow("own Applications, writable") << QStringLiteral("/Users/someone/Applications/Darkride.app") << true << can;
    QTest::newRow("a folder, not writable") << QStringLiteral("/Users/Shared/Apps/Darkride.app") << false << noWrite;
    QTest::newRow("disk image") << QStringLiteral("/Volumes/Darkride/Darkride.app") << false << move;
    QTest::newRow("another volume, writable") << QStringLiteral("/Volumes/External/Apps/Darkride.app") << true << move;
    QTest::newRow("translocated") << QStringLiteral("/private/var/folders/ab/xyz/T/AppTranslocation/0A1B/d/Darkride.app")
                                  << false << move;
    QTest::newRow("translocated, writable") << QStringLiteral("/private/var/folders/ab/xyz/T/AppTranslocation/0A1B/d/Darkride.app")
                                            << true << move;
}

void UpdaterCommonTests::testMacPlace() {
    QFETCH(QString, bundlePath);
    QFETCH(bool, parentWritable);
    QFETCH(int, place);
    QCOMPARE(int(macPlace(bundlePath, parentWritable)), place);
}
