//
//  SettingKeyTests.cpp
//  tests/shared/src
//
//  Created by scripting on 2026-11-01.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "SettingKeyTests.h"

#include <SettingKey.h>

QTEST_MAIN(SettingKeyTests)

void SettingKeyTests::normalizedKey_data() {
    // a key as QSettings stores it: what a check of the key must look at
    QTest::addColumn<QString>("written");
    QTest::addColumn<QString>("stored");
    QTest::newRow("plain") << "RunningScripts" << "RunningScripts";
    QTest::newRow("leading slash") << "/RunningScripts" << "RunningScripts";
    QTest::newRow("trailing slash") << "RunningScripts/" << "RunningScripts";
    QTest::newRow("double leading") << "//RunningScripts" << "RunningScripts";
    QTest::newRow("doubled inside") << "private//domainIdSecret" << "private/domainIdSecret";
    QTest::newRow("all of them") << "/private//domainIdSecret/" << "private/domainIdSecret";
    QTest::newRow("backslash") << "private\\domainIdSecret" << "private/domainIdSecret";
    QTest::newRow("leading backslash") << "\\Avatar\\fullAvatarURL" << "Avatar/fullAvatarURL";
    QTest::newRow("mixed") << "/\\private/\\x" << "private/x";
    QTest::newRow("slashes only") << "//" << "";
    QTest::newRow("empty") << "" << "";
}

void SettingKeyTests::normalizedKey() {
    QFETCH(QString, written);
    QFETCH(QString, stored);
    QCOMPARE(Setting::normalizedKey(written), stored);
}

void SettingKeyTests::neverToScripts() {
    // refused to every script, however it is written
    for (const char* key : { "private/domainIdSecret", "/private//domainIdSecret/", "PRIVATE\\DomainIdSecret",
                             "\\private\\domainidsecret" }) {
        QVERIFY2(Setting::neverToScripts(key), key);
    }
    for (const char* key : { "private/other", "domainIdSecret", "private/domainIdSecretX", "RunningScripts" }) {
        QVERIFY2(!Setting::neverToScripts(key), key);
    }
}

void SettingKeyTests::refusedProtected() {
    // a world's script: always refused, whether or not the network rule holds it (a world on this machine's network)
    QVERIFY(Setting::refusedProtected(true, false));
    QVERIFY(Setting::refusedProtected(true, true));
    // the visitor's own scripts: only while the network rule holds them
    QVERIFY(Setting::refusedProtected(false, true));
    QVERIFY(!Setting::refusedProtected(false, false));
}

void SettingKeyTests::protectedKeys() {
    // the list of computers of the network whose worlds the person trusts: protected however it is written, so no
    // world's script reads or writes it (refusedProtected: a world's script always), in a world on this computer or
    // a trusted one too
    for (const char* key : { "private/network/lanWorldAllowList", "/private//network/lanWorldAllowList/",
                             "PRIVATE\\network\\LANWORLDALLOWLIST", "\\private\\network\\lanworldallowlist" }) {
        QVERIFY2(Setting::isProtected(key), key);
        QVERIFY2(!Setting::neverToScripts(key), key);   // not hidden from the app's own panels, which write it
    }
    QVERIFY(Setting::refusedProtected(true, false));
    // the lists as they were in ScriptSettingsInterface: exact, prefix, suffix, any case
    for (const char* key : { "RunningScripts", "runningscripts/1/path", "Avatar/fullAvatarURL", "Developer/x",
                             "private/make/filesPlace", "snapshotsLocation", "Networking/x", "/OpenVR//pad" }) {
        QVERIFY2(Setting::isProtected(key), key);
    }
    // a name of the exact list covers what is kept under it, however it is written
    for (const char* key : { "keepMeLoggedIn", "keepMeLoggedIn/savedUsername", "KEEPMELOGGEDIN\\savedusername",
                             "/keepMeLoggedIn//x/y/", "address/x", "Start-Up Location/Home", "RunningScripts/2/path" }) {
        QVERIFY2(Setting::isProtected(key), key);
    }
    // what the app remembers about the person and the computer
    for (const char* key : { "previousStillSnapPath", "previousAnimatedSnapPath", "previousStillSnapUrl",
                             "previousSnapshotHref", "previousSnapshotDomainID", "previousStillSnapStoryID",
                             "previousAnimatedSnapStoryID", "Audio/Desktop/INPUT", "Audio/Desktop/OUTPUT",
                             "Audio/VR/INPUT", "audio\\vr\\output", "io.darkride.peoplePanel.profile", "cacheDirectory",
                             "savedAttachmentData", "savedAttachmentData/a/b/jointName", "window/namedLayouts",
                             "window/namedBuildLayouts", "/window//namedLayouts/", "startUpApp" }) {
        QVERIFY2(Setting::isProtected(key), key);
    }
    for (const char* key : { "myWorld/score", "privateX/y", "Avatars", "LocationNote", "game/level", "keepMeLoggedInX",
                             "keepMeLoggedIn2/x", "addressBook/x", "myWorld/keepMeLoggedIn/x",
                             // the settings beside them that stay open: sound levels and mutes, the window's layout switch
                             "Audio/AvatarGain", "Audio/mutedDesktop", "Audio/pushToTalkDesktop", "Audio/Desktop",
                             "window/layoutHasModes", "alsoTakeAnimatedSnapshot", "myWorld/cacheDirectory" }) {
        QVERIFY2(!Setting::isProtected(key), key);
    }
}
