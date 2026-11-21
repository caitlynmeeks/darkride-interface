//
//  ScriptLoadFailureTests.cpp
//  tests/script-api-guard/src
//
//  Created by scripting on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ScriptLoadFailureTests.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QSignalSpy>

#include <AccountManager.h>
#include <AddressManager.h>
#include <EntityScriptingInterface.h>
#include <NetworkingConstants.h>
#include <NodeList.h>
#include <ResourceManager.h>
#include <ResourceRequestObserver.h>
#include <ScriptCache.h>
#include <ScriptEngines.h>
#include <StatTracker.h>
#include <WasmScriptEngine.h>

QTEST_GUILESS_MAIN(ScriptLoadFailureTests)

namespace {

QString guestModulePath() {
    QString fromEnvironment = qEnvironmentVariable("DARKRIDE_JS_WASM");
    if (!fromEnvironment.isEmpty()) {
        return fromEnvironment;
    }
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../assignment-client/resources/wasm/darkride-js.wasm");
}

} // namespace

void ScriptLoadFailureTests::initTestCase() {
    if (!QFileInfo::exists(guestModulePath())) {
        QSKIP("darkride-js.wasm is not built (tools/wasm-js/build.sh)");
    }
    qputenv("DARKRIDE_JS_WASM", guestModulePath().toUtf8());
    // a real load (testAKeptScriptStartsOnceItsFileIsBack fetches a file of this computer) goes through these
    DependencyManager::set<ResourceManager>(false);
    DependencyManager::set<ResourceRequestObserver>();
    DependencyManager::set<StatTracker>();
    DependencyManager::set<ScriptCache>();
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<EntityScriptingInterface>(false);
    DependencyManager::set<ScriptEngines>(ScriptEngine::CLIENT_SCRIPT);
    DependencyManager::set<ScriptInitializers>();
}

// The fetch's status becomes one of six words. Nobody is signed in here: a refusal by Darkride's files host reads
// "signed-out", the same refusal by any other host "refused".
void ScriptLoadFailureTests::testReasonWords() {
    const QUrl elsewhere("https://example.org/scripts/hello.js");
    QUrl ourFiles = NetworkingConstants::METAVERSE_SERVER_URL();
    ourFiles.setHost(NetworkingConstants::METAVERSE_FILES_HOST());
    ourFiles.setPath("/someone/scripts/hello.js");
    QVERIFY(NetworkingConstants::isMetaverseFilesHost(ourFiles));
    QVERIFY(!DependencyManager::get<AccountManager>()->isLoggedIn());

    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, "NotFound"), QString("not-found"));
    QCOMPARE(ScriptEngine::loadFailureReason(ourFiles, "NotFound"), QString("not-found"));
    QCOMPARE(ScriptEngine::loadFailureReason(ourFiles, "AccessDenied"), QString("signed-out"));
    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, "AccessDenied"), QString("refused"));
    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, "Timeout"), QString("no-answer"));
    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, "ServerUnavailable"), QString("no-answer"));
    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, "HostNotFound"), QString("no-answer"));
    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, "Error"), QString("other"));
    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, "RedirectFail"), QString("other"));
    QCOMPARE(ScriptEngine::loadFailureReason(elsewhere, QString()), QString("other"));
}

// The log names a My Files script by its name; every other address is shown whole.
void ScriptLoadFailureTests::testAddressForLog() {
    QUrl byId = NetworkingConstants::METAVERSE_SERVER_URL();
    byId.setHost(NetworkingConstants::METAVERSE_FILES_HOST());
    byId.setPath("/f/0123456789abcdef/hello.js");
    const QString shown = ScriptEngine::addressForLog(byId.toString());
    QVERIFY(!shown.contains("0123456789abcdef"));
    QVERIFY(shown.endsWith("/hello.js"));
    QVERIFY(shown.contains(NetworkingConstants::METAVERSE_FILES_HOST()));

    QUrl byPath = byId;
    byPath.setPath("/someone/scripts/hello.js");
    QCOMPARE(ScriptEngine::addressForLog(byPath.toString()), byPath.toString());
    const QString elsewhere("https://example.org/f/0123456789abcdef/hello.js");
    QCOMPARE(ScriptEngine::addressForLog(elsewhere), elsewhere);
    const QString file("file:///home/someone/scripts/hello.js");
    QCOMPARE(ScriptEngine::addressForLog(file), file);
}

// A file whose name doesn't end as a script's does is turned down before anything is fetched: the signal says so, and
// a script the person just asked to run (not a saved one) isn't listed as not running.
void ScriptLoadFailureTests::testAFileThatIsNoScript() {
    auto scriptEngines = DependencyManager::get<ScriptEngines>();
    QSignalSpy errors(scriptEngines.data(), &ScriptEngines::scriptLoadError);
    QSignalSpy listChanges(scriptEngines.data(), &ScriptEngines::notRunningChanged);

    scriptEngines->loadScript(QUrl("https://example.org/notes/readme.txt"));

    QTRY_COMPARE(errors.count(), 1);
    QCOMPARE(errors.first().at(1).toString(), QString("not-a-script"));
    QVERIFY(errors.first().at(0).toString().endsWith("readme.txt"));
    QVERIFY(scriptEngines->getNotRunning().isEmpty());
    QCOMPARE(listChanges.count(), 0);
}

// A saved script that fails to load stays saved, and is listed as not running, only when its address stays the
// person's own: a file of this computer, an app script, one of Darkride's files. A saved script anywhere else drops
// off the saved list when it fails, as it always did; its signal still says why.
void ScriptLoadFailureTests::testWhichFailedSavedScriptsStaySaved() {
    QUrl ourFiles = NetworkingConstants::METAVERSE_SERVER_URL();
    ourFiles.setHost(NetworkingConstants::METAVERSE_FILES_HOST());
    ourFiles.setPath("/someone/scripts/hello.js");
    QUrl ourFilesOtherPort = ourFiles;
    ourFilesOtherPort.setPort(8444);
    const QUrl elsewhere("https://example.org/scripts/hello.js");
    const QUrl elsewhereHttp("http://example.org/scripts/hello.js");
    const QUrl file("file:///home/someone/scripts/hello.js");
    QVERIFY(ScriptEngines::keepsWhenItFails(ourFiles));
    QVERIFY(ScriptEngines::keepsWhenItFails(file));
    QVERIFY(ScriptEngines::keepsWhenItFails(QUrl("file:///~/system/example.js")));
    QVERIFY(ScriptEngines::keepsWhenItFails(QUrl("qrc:///scripts/example.js")));
    QVERIFY(!ScriptEngines::keepsWhenItFails(elsewhere));
    QVERIFY(!ScriptEngines::keepsWhenItFails(elsewhereHttp));
    QVERIFY(!ScriptEngines::keepsWhenItFails(ourFilesOtherPort));
    QVERIFY(!ScriptEngines::keepsWhenItFails(QUrl("atp:/scripts/hello.js")));
    QVERIFY(!ScriptEngines::keepsWhenItFails(QUrl("file://server/share/hello.js")));
    QVERIFY(!ScriptEngines::keepsWhenItFails(QUrl()));

    auto scriptEngines = DependencyManager::get<ScriptEngines>();
    QSignalSpy listChanges(scriptEngines.data(), &ScriptEngines::notRunningChanged);
    auto saved = [&scriptEngines](const QUrl& script) {
        return scriptEngines->scriptsToSave().contains(QVariant(script.toString()));
    };
    auto listed = [&scriptEngines](const QUrl& script) {
        for (const QVariant& entry : scriptEngines->getNotRunning()) {
            if (entry.toMap().value("url").toString() == script.toString()) {
                return true;
            }
        }
        return false;
    };

    // while their loads are under way, all three are on the saved list
    for (const QUrl& script : { ourFiles, elsewhere, file }) {
        scriptEngines->expectBack(script);
        QVERIFY2(saved(script), qPrintable(script.toString()));
    }
    // the one on another host fails: off the saved list, not listed
    QVERIFY(!scriptEngines->noteLoadFailure(elsewhere, "no-answer"));
    QVERIFY(!saved(elsewhere));
    QVERIFY(!listed(elsewhere));
    // Darkride's files and a file of this computer: saved still, and listed
    QVERIFY(scriptEngines->noteLoadFailure(ourFiles, "signed-out"));
    QVERIFY(scriptEngines->noteLoadFailure(file, "not-found"));
    for (const QUrl& script : { ourFiles, file }) {
        QVERIFY2(saved(script), qPrintable(script.toString()));
        QVERIFY2(listed(script), qPrintable(script.toString()));
    }
    // a script that was only run by hand (never expected back) changes nothing when it fails, wherever it is
    QVERIFY(!scriptEngines->noteLoadFailure(QUrl("file:///home/someone/scripts/other.js"), "not-found"));
    QVERIFY(!saved(QUrl("file:///home/someone/scripts/other.js")));
    QCOMPARE(scriptEngines->getNotRunning().size(), 2);
    // forgotten: off both
    scriptEngines->forgetScript(ourFiles.toString());
    scriptEngines->forgetScript(file.toString());
    QVERIFY(scriptEngines->getNotRunning().isEmpty());
    QVERIFY(!saved(ourFiles));
    QVERIFY(!saved(file));
    QCOMPARE(listChanges.count(), 2);   // the two forgets (noteLoadFailure leaves the signal to its caller)
}

// A saved script of this computer whose file is away at one start stays saved and is listed as not running; at a
// later start, with the file back, it runs, and is listed as not running no more.
void ScriptLoadFailureTests::testAKeptScriptStartsOnceItsFileIsBack() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath("later.js");
    const QUrl script = QUrl::fromLocalFile(path);
    auto scriptEngines = DependencyManager::get<ScriptEngines>();
    QSignalSpy errors(scriptEngines.data(), &ScriptEngines::scriptLoadError);
    QSignalSpy listChanges(scriptEngines.data(), &ScriptEngines::notRunningChanged);
    auto saved = [&] { return scriptEngines->scriptsToSave().contains(QVariant(script.toString())); };
    auto listedReason = [&] {
        for (const QVariant& entry : scriptEngines->getNotRunning()) {
            if (entry.toMap().value("url").toString() == script.toString()) {
                return entry.toMap().value("reason").toString();
            }
        }
        return QString();
    };
    auto running = [&] { return scriptEngines->getRunningScripts().contains(script.toString()); };

    // one start, the file away: what loadScripts does for each saved script
    scriptEngines->expectBack(script);
    scriptEngines->loadScript(script);
    QTRY_COMPARE_WITH_TIMEOUT(errors.count(), 1, 30000);
    QCOMPARE(errors.first().at(1).toString(), QString("not-found"));
    QCOMPARE(listedReason(), QString("not-found"));
    QVERIFY(saved());
    QVERIFY(!running());
    QCOMPARE(listChanges.count(), 1);

    // the file is back
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("var startedLater = true;\n");
    }

    // a later start: the script is on the saved list still, and is loaded as before
    QVERIFY(saved());
    scriptEngines->expectBack(script);
    scriptEngines->loadScript(script);
    QTRY_VERIFY_WITH_TIMEOUT(running(), 30000);
    QCOMPARE(errors.count(), 1);              // no new failure
    QCOMPARE(listedReason(), QString());      // listed as not running no more
    QVERIFY(scriptEngines->getNotRunning().isEmpty());
    QVERIFY(saved());                         // saved as a running script now
    QCOMPARE(listChanges.count(), 2);

    scriptEngines->stopScript(script.toString());
    QTRY_VERIFY_WITH_TIMEOUT(!running(), 30000);
}
