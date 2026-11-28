//
//  TabletButtonOriginTests.cpp
//  tests/tablet-button-origin/src
//
//  Created by vr on 2026-11-26.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "TabletButtonOriginTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QThread>
#include <QtTest/QtTest>

#include <memory>

#include <TabletButtonOrigin.h>

QTEST_GUILESS_MAIN(TabletButtonOriginTests)

namespace {

const char* const TABLET_SOURCE = "libraries/ui/src/ui/TabletScriptingInterface.cpp";
const char* const TABLET_HEADER = "libraries/ui/src/ui/TabletScriptingInterface.h";
const QString DOT = QString(" %1 ").arg(QChar(0x00B7));   // " · "
const QChar ELLIPSIS { 0x2026 };

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/tablet-button-origin/src/TabletButtonOriginTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    return (there && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
}

// from `opening` to the first `closing` after it; empty when either is missing
QByteArray between(const QByteArray& text, const char* opening, const char* closing) {
    const int from = text.indexOf(opening);
    if (from < 0) {
        return QByteArray();
    }
    const int to = text.indexOf(closing, from);
    return to < 0 ? QByteArray() : text.mid(from, to - from);
}

}   // namespace

void TabletButtonOriginTests::testNoScriptIsTheApp() {
    const auto origin = TabletButtonOrigin::ofScript(QString());
    QCOMPARE(origin.origin, TabletButtonOrigin::APP);
    QCOMPARE(origin.groupKey, QString());
    QCOMPARE(origin.heading, QString());
}

void TabletButtonOriginTests::testTheAppsOwnScripts_data() {
    QTest::addColumn<QString>("address");
    QTest::newRow("default scripts") << "file:///~/defaultScripts.js";
    QTest::newRow("a system script") << "file:///~/system/controllers/controllerScripts.js";
    QTest::newRow("a dot segment that stays inside") << "file:///~/./tivoli.js";
    QTest::newRow("in and out but still inside") << "file:///~/system/../tivoli.js";
}

void TabletButtonOriginTests::testTheAppsOwnScripts() {
    QFETCH(QString, address);
    const auto origin = TabletButtonOrigin::ofScript(address);
    QCOMPARE(origin.origin, TabletButtonOrigin::APP);
    QCOMPARE(origin.groupKey, QString());
    QCOMPARE(origin.heading, QString());
}

void TabletButtonOriginTests::testEverythingElseIsTheVisitors_data() {
    QTest::addColumn<QString>("address");
    // out of the app's scripts once expanded: the visitor's, whatever the address starts with
    QTest::newRow("up and out") << "file:///~/../x.js";
    QTest::newRow("down, then up and out") << "file:///~/a/../../x.js";
    QTest::newRow("encoded dots") << "file:///~/%2e%2e/x.js";
    QTest::newRow("an encoded slash") << "file:///~/..%2Fx.js";
    // not this computer's file
    QTest::newRow("a network share") << "file://server/~/x.js";
    QTest::newRow("a web address with ~") << "https://example.com/~/x.js";
    QTest::newRow("an asset with ~") << "atp:/~/x.js";
    // not the app's folder's name
    QTest::newRow("no slash after ~") << "file:///~x.js";
    QTest::newRow("the folder alone") << "file:///~";
    QTest::newRow("the visitor's own file") << "file:///Users/someone/Documents/x.js";
    QTest::newRow("a web script") << "https://example.com/x.js";
}

void TabletButtonOriginTests::testEverythingElseIsTheVisitors() {
    QFETCH(QString, address);
    const auto origin = TabletButtonOrigin::ofScript(address);
    QCOMPARE(origin.origin, TabletButtonOrigin::VISITOR);
    QVERIFY(!origin.groupKey.isEmpty());
    QVERIFY(!origin.heading.isEmpty());   // an empty heading is the app's own group
}

void TabletButtonOriginTests::testHeadingAndGroup_data() {
    QTest::addColumn<QString>("address");
    QTest::addColumn<QString>("heading");
    QTest::addColumn<QString>("groupKey");
    QTest::newRow("a file: its name only, not its folders")
        << "file:///Users/someone/Darkride/myTool.js" << "myTool.js" << "file:///Users/someone/Darkride/myTool.js";
    QTest::newRow("a web script: host and name; no query or fragment")
        << "https://example.com/scripts/myTool.js?v=2#top" << "example.com" + DOT + "myTool.js"
        << "https://example.com/scripts/myTool.js";
    QTest::newRow("a port") << "http://example.com:8080/a.js" << "example.com:8080" + DOT + "a.js"
                            << "http://example.com:8080/a.js";
    QTest::newRow("an international host: its xn-- form") << QString::fromUtf8("https://b\xC3\xBC" "cher.example/a.js")
                                                           << "xn--bcher-kva.example" + DOT + "a.js"
                                                           << "https://xn--bcher-kva.example/a.js";
    QTest::newRow("a folder address: the host") << "https://example.com/scripts/" << "example.com"
                                                << "https://example.com/scripts/";
    QTest::newRow("an asset: its name") << "atp:/myTool.js" << "myTool.js" << "atp:/myTool.js";
    QTest::newRow("no name and no host: never empty") << "file:///" << "Script" << "file:///";
    QTest::newRow("a right-to-left override goes") << "https://example.com/evil%E2%80%AEsj.js"
                                                   << "example.com" + DOT + "evilsj.js"
                                                   << "https://example.com/evil%E2%80%AEsj.js";
    QTest::newRow("a zero-width space goes") << "https://example.com/da%E2%80%8Brk.js" << "example.com" + DOT + "dark.js"
                                             << "https://example.com/da%E2%80%8Brk.js";
    QTest::newRow("a tag character goes") << "https://example.com/a%F3%A0%81%81b.js" << "example.com" + DOT + "ab.js"
                                          << "https://example.com/a%F3%A0%81%81b.js";
    QTest::newRow("a line break goes") << "file:///tmp/a%0Ab.js" << "ab.js" << "file:///tmp/a%0Ab.js";
    QTest::newRow("spaces become one") << "file:///tmp/a%20%20b.js" << "a b.js" << "file:///tmp/a%20%20b.js";
}

void TabletButtonOriginTests::testHeadingAndGroup() {
    QFETCH(QString, address);
    QFETCH(QString, heading);
    QFETCH(QString, groupKey);
    const auto origin = TabletButtonOrigin::ofScript(address);
    QCOMPARE(origin.origin, TabletButtonOrigin::VISITOR);
    QCOMPARE(origin.heading, heading);
    QCOMPARE(origin.groupKey, groupKey);
}

void TabletButtonOriginTests::testNoUserInfoInTheRecord() {
    const auto origin = TabletButtonOrigin::ofScript("https://someone:secret@example.com/a.js");
    QCOMPARE(origin.heading, "example.com" + DOT + "a.js");
    QCOMPARE(origin.groupKey, QString("https://example.com/a.js"));
    QVERIFY(!origin.groupKey.contains("someone") && !origin.groupKey.contains("secret"));
    QVERIFY(!origin.heading.contains("someone") && !origin.heading.contains("secret"));
}

void TabletButtonOriginTests::testLongHostKeepsItsEnd() {
    // the right-hand end is the name a host is registered under: a look-alike's start is what gets cut
    const QString host = QString(40, 'a') + ".evil.example";
    const auto origin = TabletButtonOrigin::ofScript("https://" + host + "/a.js");
    const QString shownHost = ELLIPSIS + QString(14, 'a') + ".evil.example";   // 28 characters
    QCOMPARE(shownHost.size(), 28);
    QCOMPARE(origin.heading, shownHost + DOT + "a.js");
}

void TabletButtonOriginTests::testLongNamesAreCut() {
    // with a host: the name keeps its start, 29 characters with the mark
    const auto web = TabletButtonOrigin::ofScript("https://example.com/" + QString(40, 'b') + ".js");
    QCOMPARE(web.heading, "example.com" + DOT + QString(28, 'b') + ELLIPSIS);
    // a file alone: 60
    const auto file = TabletButtonOrigin::ofScript("file:///tmp/" + QString(70, 'c'));
    QCOMPARE(file.heading, QString(59, 'c') + ELLIPSIS);
    QCOMPARE(file.heading.size(), 60);
    // never longer than 60, whatever the address
    const auto both = TabletButtonOrigin::ofScript("https://" + QString(60, 'd') + ".example/" + QString(60, 'e'));
    QVERIFY(both.heading.size() <= 60);
}

void TabletButtonOriginTests::testTheCallingThreadsScript() {
    // the test's own thread has no script on it: the app's
    QCOMPARE(TabletButtonOrigin::ofCallingThread().origin, TabletButtonOrigin::APP);

    // a script's thread, named as ScriptEngine::runInThread names it
    TabletButtonOrigin visitor;
    std::unique_ptr<QThread> visitorThread { QThread::create([&] { visitor = TabletButtonOrigin::ofCallingThread(); }) };
    visitorThread->setProperty("scriptUrl", "https://example.com/myTool.js");
    visitorThread->start();
    QVERIFY(visitorThread->wait(5000));
    QCOMPARE(visitor.origin, TabletButtonOrigin::VISITOR);
    QCOMPARE(visitor.heading, "example.com" + DOT + "myTool.js");

    TabletButtonOrigin app;
    std::unique_ptr<QThread> appThread { QThread::create([&] { app = TabletButtonOrigin::ofCallingThread(); }) };
    appThread->setProperty("scriptUrl", "file:///~/defaultScripts.js");
    appThread->start();
    QVERIFY(appThread->wait(5000));
    QCOMPARE(app.origin, TabletButtonOrigin::APP);
}

void TabletButtonOriginTests::testWorldRefusedBeforeTheHop() {
    // A world's script is refused by the API guard first (tests/script-api-guard: addButton is off a world's
    // TabletProxy). This reads the second lock: in TabletProxy::addButton the world's mark is read and refused on the
    // calling thread, before the record is taken and before the hop to the main thread, which would leave the mark
    // behind; and the hop carries the record in a callable, not through a member a script could call.
    const QByteArray source = sourceText(TABLET_SOURCE);
    QVERIFY2(!source.isEmpty(), "TabletScriptingInterface.cpp not found above the test's folder");
    const QByteArray body = between(source, "TabletButtonProxy* TabletProxy::addButton(", "\n}");   // LF or CRLF
    QVERIFY(!body.isEmpty());
    const int world = body.indexOf("ScriptCaller::isWorld()");
    const int refused = body.indexOf("return nullptr;");
    const int record = body.indexOf("TabletButtonOrigin::ofCallingThread()");
    const int hop = body.indexOf("BLOCKING_INVOKE(");
    QVERIFY(world >= 0);
    QVERIFY(refused > world);
    QVERIFY(record > refused);
    QVERIFY(hop > record);
    QVERIFY(body.contains("_buttons.addButton(properties, origin)"));
    QVERIFY(!body.contains("BLOCKING_INVOKE_METHOD"));
}

void TabletButtonOriginTests::testNoScriptReadsTheRecord() {
    // origin(), groupKey() and heading() are plain C++: no Q_PROPERTY names them, no Q_INVOKABLE or slot section holds
    // them, so neither engine hands them to a script
    const QByteArray header = sourceText(TABLET_HEADER);
    QVERIFY2(!header.isEmpty(), "TabletScriptingInterface.h not found above the test's folder");
    const QByteArray proxy = between(header, "class TabletButtonProxy : public QObject {", "Q_DECLARE_METATYPE(TabletButtonProxy*)");
    QVERIFY(!proxy.isEmpty());
    const int getters = proxy.indexOf("const QString& origin() const");
    QVERIFY(getters >= 0);
    QVERIFY(proxy.indexOf("const QString& groupKey() const") > getters);
    QVERIFY(proxy.indexOf("const QString& heading() const") > getters);
    QVERIFY(!proxy.left(getters).contains("slots:"));
    for (const QByteArray& line : proxy.split('\n')) {
        if (line.contains("Q_PROPERTY") || line.contains("Q_INVOKABLE")) {
            QVERIFY2(!line.contains("origin") && !line.contains("groupKey") && !line.contains("heading"), line.constData());
        }
    }
}
