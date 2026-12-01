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

QTEST_GUILESS_MAIN(SettingKeyTests)   // no window: it runs where there is no display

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
    // how the app's own window comes up, its layout, and the ticks of the app's own menus (kept under each menu's
    // title), however they are written
    for (const char* key : { "WindowGeometry", "windowgeometry", "/WindowState/", "activeDisplayPlugin",
                             "viewportResolutionScale", "VIEWPORTRESOLUTIONSCALE", "window/layout", "window/buildLayout",
                             "window/frontTabs", "window/buildFrontTabs", "window/layoutHasModes", "WINDOW\\layout",
                             "//window//layout", "File/x", "Edit/x", "View/x", "view/Panels/x", "Build/Create/x",
                             "Navigate/x", "Tools/x", "Help/x", "Display/x", "display\\x", "/Display//x/" }) {
        QVERIFY2(Setting::isProtected(key), key);
    }
    // the person's microphone (muted, held to talk), their personal space, the app's port and its cache's size
    for (const char* key : { "Audio/mutedDesktop", "Audio/mutedHMD", "Audio/pushToTalkDesktop", "Audio/pushToTalkHMD",
                             "audio\\muteddesktop", "/Audio//pushToTalkHMD/", "IgnoreRadiusEnabled",
                             "ignoreradiusenabled", "LimitedNodeList.LocalPort", "limitednodelist.localport",
                             "maximumCacheSize", "MAXIMUMCACHESIZE" }) {
        QVERIFY2(Setting::isProtected(key), key);
    }
    for (const char* key : { "myWorld/score", "privateX/y", "Avatars", "LocationNote", "game/level", "keepMeLoggedInX",
                             "keepMeLoggedIn2/x", "addressBook/x", "myWorld/keepMeLoggedIn/x",
                             // the settings beside them that stay open: names that only look like the protected
                             // ones
                             "Audio/AvatarGainX", "Audio/Desktop", "Audio/muted", "Audio/mutedDesktop2",
                             "myWorld/Audio/mutedDesktop", "IgnoreRadiusEnabledX", "LimitedNodeList.LocalPorts",
                             "myWorld/maximumCacheSize", "alsoTakeAnimatedSnapshot", "myWorld/cacheDirectory",
                             // a world's own names that only look like the app's
                             "windowX/layout", "windows", "WindowGeometryX", "myWorld/WindowGeometry", "Files/x",
                             "Editors/x", "myWorld/editor/x", "Viewer/x", "Displays/x", "myWorld/Display/x", "Helpers/x",
                             "Toolset/x",
                             "Building/x", "viewportResolutionScale2" }) {
        QVERIFY2(!Setting::isProtected(key), key);
    }
}

// The person's microphone (muted, held to talk), their personal space, the app's port and its cache's size, as the
// script settings gate judges a write or a read of each: a protected name is refused to a world's script always, and
// to the visitor's own script only while the network rule holds it.
void SettingKeyTests::microphonePortAndCacheNames() {
    auto refused = [](const char* key, bool worldScript, bool heldToNetworkRule) {
        return Setting::isProtected(key) && Setting::refusedProtected(worldScript, heldToNetworkRule);
    };
    for (const char* key : { "Audio/mutedDesktop", "Audio/mutedHMD", "Audio/pushToTalkDesktop", "Audio/pushToTalkHMD",
                             "IgnoreRadiusEnabled", "LimitedNodeList.LocalPort", "maximumCacheSize" }) {
        QVERIFY2(refused(key, true, false), key);       // a world's script
        QVERIFY2(refused(key, true, true), key);
        QVERIFY2(refused(key, false, true), key);       // a script held to the network rule
        QVERIFY2(!refused(key, false, false), key);     // the control: the visitor's own script keeps it
    }
    // the control beside them: a world's own names go through for a world's script
    for (const char* key : { "myWorld/score", "myWorld/Audio/AvatarGain" }) {
        QVERIFY2(!refused(key, true, false), key);
    }
}

// How the app draws, the headset's comfort settings, how the app handles sound and the person's sound levels, and
// the app's own layout: the person's own choices, read when the app starts. Each is refused to a world's script and
// to a script the network rule holds, as stored in any spelling; the visitor's own script keeps them. The controls
// beside them stay open: a world's own names that only look like these.
void SettingKeyTests::drawingComfortAndSoundNames() {
    auto refused = [](const char* key, bool worldScript, bool heldToNetworkRule) {
        return Setting::isProtected(key) && Setting::refusedProtected(worldScript, heldToNetworkRule);
    };
    for (const char* key : { "renderMethod", "shadowsEnabled", "vsyncEnabled", "ambientOcclusionEnabled",
                             "antialiasingMethod", "msaaSamples", "forwardDefaultApplied", "nametagsEnabled",
                             "nametagsShowSelf", "maximumTextureMemory", "fieldOfView", "farClip", "nearClip",
                             "performancePreset", "refreshRateProfile", "desktopWorldDetailQuality",
                             "hmdWorldDetailQuality", "impostorAngleDeg", "meshLodErrorPixels", "maxOctreePPS",
                             "customShadersOnModelsReset1_1", "arrival/nearbyRadius", "enableInterstitialMode",
                             "hmd.ipdScale", "visionSqueezeEnabled", "visionSqueezeGroundPlaneY", "visionSqueezePerEye",
                             "visionSqueezeRatioX", "visionSqueezeRatioY", "visionSqueezeSpotlightSize",
                             "visionSqueezeTransition", "visionSqueezeTurningXFactor", "visionSqueezeTurningYFactor",
                             "visionSqueezeUnSqueezeDelay", "visionSqueezeUnSqueezeSpeed", "allowTeleporting",
                             "preferMalletsOverLaser", "audioOutputBufferFrames", "audioOutputStarveDetectionEnabled",
                             "dynamicJitterBuffersEnabled", "staticJitterBufferFrames",
                             "Audio/AcousticEchoCancellation", "Audio/NoiseReduction", "Audio/AvatarGain",
                             "Audio/InjectorGain", "Audio/LocalInjectorGain", "Audio/SystemInjectorGain",
                             "Audio/WarnWhenMuted", "AvatarInputs/showAudioTools", "AvatarInputs/showBubbleTools",
                             "chat/windowGeometry", "skin/current", "toolbar/systemPlace", "keepLogWindowOnTop",
                             "loginDialogPoppedUp", "panelTheme/custom", "panelTheme/scheme", "editor/assetsSort",
                             "editor/assetsSortDescending", "editor/assetsView", "editor/fovBeforeBuild",
                             "editor/hiddenHere", "editor/noPick",
                             // other spellings of the same stored names
                             "FARCLIP", "/fieldOfView/", "renderMethod/", "Audio\\NoiseReduction", "//nearClip",
                             "fieldOfView/x", "audio/avatargain", "/AvatarInputs//showAudioTools", "PANELTHEME/x",
                             "Editor\\noPick" }) {
        QVERIFY2(refused(key, true, false), key);       // a world's script
        QVERIFY2(refused(key, true, true), key);
        QVERIFY2(refused(key, false, true), key);       // a script held to the network rule
        QVERIFY2(!refused(key, false, false), key);     // the control: the visitor's own script keeps it
        QVERIFY2(!Setting::neverToScripts(key), key);   // not hidden from the app's own panels, which write it
    }
    for (const char* key : { "myWorld/farClip", "farClips", "fieldOfViewX", "myWorld/renderMethod", "hmd", "hmd.ipd",
                             "visionSqueeze", "Audio/AvatarGainX", "Audio/Gain", "myWorld/Audio/InjectorGain",
                             "Audio/NoiseReductionX", "arrival/other", "myWorld/score", "AvatarInputs/other",
                             "AvatarInputsX/showAudioTools", "chat/other", "chat/windowGeometryX", "skin/other",
                             "skins/current", "toolbar/other", "keepLogWindowOnTopX", "panelThemes/x",
                             "panelTheme", "myWorld/panelTheme/x", "editors/x", "editor", "myWorld/editor/x" }) {
        QVERIFY2(!refused(key, true, false), key);
    }
}

void SettingKeyTests::appKeys() {
    // a part of the app names a key it keeps (a menu: each tick under its own title, whatever the title): protected
    // from then on, however it is written, and nothing beside it
    for (const char* key : { "A New Menu/Show Something", "Sound/Mute Everything", "A New Menu/Inside/Deeper Tick" }) {
        QVERIFY2(!Setting::isProtected(key), key);
    }
    Setting::protectAppKey("A New Menu/Show Something");
    Setting::protectAppKey("/Sound//Mute Everything/");
    Setting::protectAppKey("A New Menu\\Inside\\Deeper Tick");
    Setting::protectAppKey("A New Menu/Show Something");    // twice is fine
    Setting::protectAppKey("");                             // nothing to name
    Setting::protectAppKey("//");
    for (const char* key : { "A New Menu/Show Something", "a new menu/show something", "/A New Menu//Show Something/",
                             "A New Menu\\Show Something", "Sound/Mute Everything", "SOUND\\MUTE EVERYTHING",
                             "A New Menu/Inside/Deeper Tick" }) {
        QVERIFY2(Setting::isProtected(key), key);
        QVERIFY2(!Setting::neverToScripts(key), key);
    }
    // the key itself, not what is beside or under it: a world keeps its own values under the same first name
    for (const char* key : { "A New Menu/Show Something Else", "A New Menu/Show Something/x", "A New Menu", "Sound/level",
                             "Sound", "myWorld/A New Menu/Show Something", "" }) {
        QVERIFY2(!Setting::isProtected(key), key);
    }
}
