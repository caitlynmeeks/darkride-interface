//
//  VerifiedSandboxTests.h
//  tests/script-api-guard
//
//  Created by scripting on 2026-10-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_VerifiedSandboxTests_h
#define hifi_VerifiedSandboxTests_h

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <AudioScriptingInterface.h>

class WindowScriptingInterface : public QObject {
    Q_OBJECT
};

// the app's Audio, by its name and ancestry (the test does not link the app)
namespace scripting {
class Audio : public AudioScriptingInterface {
    Q_OBJECT
};
}  // namespace scripting

class TabletProxy : public QObject {
    Q_OBJECT
};

// the app's statistics object, by name (the test does not link the app): the one property a world may not read, and
// one it may
class Stats : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList downloadUrls READ downloadUrls CONSTANT)
    Q_PROPERTY(int downloads READ downloads CONSTANT)
public:
    QStringList downloadUrls() const { return {}; }
    int downloads() const { return 0; }
};

// the app's chat object, by name (the test does not link the app): the signal a world's script hears public lines on
class ChatScriptingInterface : public QObject {
    Q_OBJECT
signals:
    void messageReceived(QVariantMap data, QUuid senderID);
    void messageSent(QString message);
};

class SelectionScriptingInterface : public QObject {
    Q_OBJECT
};

class MyAvatar : public QObject {
    Q_OBJECT
};

class VerifiedSandboxTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testClaims();
    void testClientEngineIgnoresClaims();
    void testAModuleNamesNoOrigin();
    void testInclude();
    void testRequire();
    void testFetch();
    void testHttpRequest();
    void testHttpRequestAssetMethodAndFailureLine();
    void testHttpRequestRedirectStaysOnTheWeb();
    void testWebSocket();
    void testWorldRule();
    void testWorldRuleOnRequests();
    void testRefusalAtLoad();
    void testEntityScriptDownloadIsRuled();
    void testRuledWaitersKeepTheirOwnRule();
    void testAppScriptsFolder();
    void testAppScriptsForAWorldFromTheNetwork();
    void testResourcesNotForWorlds();
    void testRecordingNotForWorlds();
    void testInputAndPrivacyNotForWorlds();
    void testSignalsNotForWorlds();
    void testSelectionChangesOnlyForTheirWorld();
    void testAnimationOverridesAreNotedWithTheirWorld();
    void testAvatarMenuParametersAreNotAWorlds();
    void testReadsNotForWorlds();
    void testWorldReadsItsOwnAddress();
    void testWorldScriptStartsNoScript();
    void testWorldScriptKeepsTheScriptLog();
    void testServerEnginesAreRuled();
    void testAvatarScriptsAreRuledInEveryWorld();
    void testWorldMappingDestinations();
    void testLanWorlds();
    void testATrustedComputersWorldKeepsNoFileAndNoServiceOfThisComputer();
    void testWorldScriptReadsNoFiles();
    void testStrictWinsOverTheAllowList();
    void testAnEntityScriptsErrorTextIsKeptShort();

private:
    QTemporaryDir _dir;
    QString _root;      // the folder's canonical path (macOS's temporary folder is behind a link)
};

#endif // hifi_VerifiedSandboxTests_h
