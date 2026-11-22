//
//  FileRequestPathTests.cpp
//
//  Created by servers on 2026-11-01.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "FileRequestPathTests.h"

#include <ContentAddresses.h>
#include <DependencyManager.h>
#include <FileResourceRequest.h>
#include <PathUtils.h>
#include <ResourceManager.h>
#include <ScriptNetworkPolicy.h>

QTEST_MAIN(FileRequestPathTests)

namespace {
// the file name a file request opens for this URL, as FileResourceRequest::doSend takes it ("/~/" is the app's own
// resources folder)
QString fileNameOf(const QUrl& url) {
    QString filename = PathUtils::expandToLocalDataAbsolutePath(url).toLocalFile();
    return filename.isEmpty() ? url.toString() : filename;
}

QUrl normalized(const QString& address) {
    return DependencyManager::get<ResourceManager>()->normalizeURL(QUrl(address));
}
}

void FileRequestPathTests::initTestCase() {
    DependencyManager::set<ResourceManager>(false);
}

void FileRequestPathTests::networkPaths_data() {
    QTest::addColumn<QString>("url");
    QTest::addColumn<bool>("isNetwork");
    QTest::newRow("a host") << "file://host/share/x.js" << true;
    QTest::newRow("localhost, a share on Windows") << "file://localhost/c:/x.js" << true;
    QTest::newRow("four slashes") << "file:////host/share/x.js" << true;
    QTest::newRow("encoded backslash") << "file:///%5Chost/share/x.js" << true;
    QTest::newRow("two encoded backslashes") << "file:///%5C%5Chost/share/x.js" << true;
    QTest::newRow("encoded slash") << "file:///%2Fhost/share/x.js" << true;
    QTest::newRow("a device path") << "file:///%5C%5C?%5CUNC%5Chost%5Cshare" << true;
    QTest::newRow("the root folder") << "file:///" << false;
    QTest::newRow("a file in the root folder") << "file:///x.js" << false;
    QTest::newRow("a local file") << "file:///Users/someone/x.js" << false;
    QTest::newRow("a Windows drive") << "file:///C:/Users/someone/x.js" << false;
    QTest::newRow("a local name with a backslash inside") << "file:///Users/some%5Cone/x.js" << false;
}

void FileRequestPathTests::networkPaths() {
    QFETCH(QString, url);
    QFETCH(bool, isNetwork);
    const QUrl parsed(url);
    QString filename = parsed.toLocalFile();
    if (filename.isEmpty()) {
        filename = parsed.toString();
    }
    QCOMPARE(FileResourceRequest::isNetworkPath(parsed, filename), isNetwork);
}

void FileRequestPathTests::pathsWithoutScheme_data() {
    QTest::addColumn<QString>("address");
    QTest::addColumn<QString>("file");      // the file opened ("*": any name); empty: refused as another machine's
    QTest::newRow("a path on this computer") << "/Users/someone/x.json" << "/Users/someone/x.json";
    QTest::newRow("a path with a space") << "/Users/some one/x.json" << "/Users/some one/x.json";
    QTest::newRow("a path with an encoded space") << "/Users/some%20one/x.json" << "/Users/some one/x.json";
    QTest::newRow("a path with a query") << "/Users/someone/x.json?v=2" << "/Users/someone/x.json";
    QTest::newRow("a file in the root folder") << "/x.json" << "/x.json";
    QTest::newRow("a Windows drive") << "c:/Users/someone/x.json" << "*";   // as before (its name differs by system)
    QTest::newRow("a share, two slashes") << "//server/share/x.json" << "";
    QTest::newRow("a share, backslashes") << "\\\\server\\share\\x.json" << "";
    QTest::newRow("a share, slash and backslash") << "/\\server/share/x.json" << "";
    QTest::newRow("a share, an encoded slash") << "/%2Fserver/share/x.json" << "";
    QTest::newRow("a share, an encoded backslash") << "/%5Cserver/share/x.json" << "";
}

void FileRequestPathTests::pathsWithoutScheme() {
    QFETCH(QString, address);
    QFETCH(QString, file);
    const QUrl url = normalized(address);
    const QString filename = fileNameOf(url);
    const bool refused = FileResourceRequest::isNetworkPath(url, filename);
    QVERIFY2(refused == file.isEmpty(), qPrintable(address + " -> " + url.toString() + " (" + filename + ")"));
    if (!refused) {
        QCOMPARE(url.scheme(), QString("file"));
        if (file != "*") {
            QCOMPARE(filename, file);
        }
    }
}

void FileRequestPathTests::aPathStaysRefusedToANetworkScript() {
    // a script from the network names a file here: refused as written, and as the engine reads it after normalizing
    const QUrl origin("https://cdn.example.com/x.js");
    for (const QString& address : { QString("/etc/hosts"), QString("//server/share/x.json"), QString("c:/x.json") }) {
        QVERIFY2(!ScriptNetworkPolicy::check(QUrl(address), origin, ScriptNetworkPolicy::Place::Remote).allowed, qPrintable(address));
        QVERIFY2(!ScriptNetworkPolicy::check(normalized(address), origin, ScriptNetworkPolicy::Place::Remote).allowed, qPrintable(address));
    }
    // the same address from a script of this computer keeps it
    QVERIFY(ScriptNetworkPolicy::check(normalized("/etc/hosts"), QUrl("file:///Users/someone/x.js"), ScriptNetworkPolicy::Place::Remote).allowed);
}

void FileRequestPathTests::inStepWithContentAddresses() {
    // ContentAddresses::isOnThisComputer answers by normalizeURL's rule: a file URL after normalizing is on this computer
    // (the app's own resources, "/~/", are the one exception: appResources)
    const QStringList addresses = { "/Users/someone/x.json", "/x.json", "//server/share/x.json",
                                    "\\\\server\\share\\x.json", "c:/x.json", "x.json", "file:///Users/someone/x.json",
                                    "https://host/x.json", "http://host/x.json", "atp:/x.json", "qrc:///x.json" };
    for (const QString& address : addresses) {
        QVERIFY2(ContentAddresses::isOnThisComputer(address) == (normalized(address).scheme() == "file"),
                 qPrintable(address + " -> " + normalized(address).toString()));
    }
}

void FileRequestPathTests::appResources() {
    // "/~/rest" is the app's own resources folder: it opens the same file as file:///~/rest, as before 10-20
    for (const QString& rest : { QString("scripts/x.json"), QString("x.json") }) {
        const QUrl url = normalized("/~/" + rest);
        QCOMPARE(url.scheme(), QString("file"));
        QVERIFY2(!FileResourceRequest::isNetworkPath(url, fileNameOf(url)), qPrintable(url.toString()));
        QCOMPARE(fileNameOf(url), fileNameOf(QUrl("file:///~/" + rest)));
        QVERIFY(!ContentAddresses::isOnThisComputer("/~/" + rest));   // the app's own file, the same everywhere
    }
    // climbing out of it is a file of this computer: refused to a world that isn't local and to a network script
    const QUrl origin("https://cdn.example.com/x.js");
    for (const QString& address : { QString("/~/../x"), QString("/~/%2e%2e/x"), QString("/~/..%2fx") }) {
        QVERIFY2(ContentAddresses::isOnThisComputer(address), qPrintable(address));
        QVERIFY2(!ScriptNetworkPolicy::check(QUrl(address), origin, ScriptNetworkPolicy::Place::Remote).allowed, qPrintable(address));
        QVERIFY2(!ScriptNetworkPolicy::check(normalized(address), origin, ScriptNetworkPolicy::Place::Remote).allowed, qPrintable(address));
    }
    // and a network script reaches no file at all, the app's resources included
    QVERIFY(!ScriptNetworkPolicy::check(normalized("/~/scripts/x.json"), origin, ScriptNetworkPolicy::Place::Remote).allowed);
}
