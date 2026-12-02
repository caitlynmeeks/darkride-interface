//
//  SettingKey.cpp
//  libraries/shared/src
//
//  Created by scripting on 2026-11-01.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "SettingKey.h"

#include <QtCore/QReadLocker>
#include <QtCore/QReadWriteLock>
#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtCore/QWriteLocker>

namespace {
// a tracking key no script needs
const QStringList NEVER_TO_SCRIPTS { "private/domainIdSecret" };

// The settings a script from the network may not write: the scripts the client runs at start (a world's script
// would install itself for good), where the client goes, whose avatar it wears, what scripting and development
// allow, the client's own options (how it draws, the headset's comfort, how it handles sound), where its files are,
// and what the input plugins keep (which devices are on and
// how they are set up: the camera for face tracking, game controllers, VR controllers). Everything under "private/"
// too (what the app keeps for itself, such as which computers of the network the person trusts). A name in the exact
// list covers the settings kept under it as well ("keepMeLoggedIn/...").
const QStringList PROTECTED_EXACT { "RunningScripts", "Start-Up Location", "keepMeLoggedIn", "address",
                                    // what the app remembers about the person and the computer: the last pictures
                                    // taken and where, the chosen sound devices' names, the profile last opened,
                                    // where the cache is, saved attachments, the names given to window layouts,
                                    // the app a link asked to open
                                    "previousStillSnapPath", "previousAnimatedSnapPath", "previousStillSnapUrl",
                                    "previousSnapshotHref", "previousSnapshotDomainID", "previousStillSnapStoryID",
                                    "previousAnimatedSnapStoryID", "Audio/Desktop/INPUT", "Audio/Desktop/OUTPUT",
                                    "Audio/VR/INPUT", "Audio/VR/OUTPUT", "io.darkride.peoplePanel.profile",
                                    "cacheDirectory", "savedAttachmentData", "window/namedLayouts",
                                    "window/namedBuildLayouts", "startUpApp",
                                    // how the app's own window comes up: its place and state, the display it
                                    // shows on, the size it draws at (the person's own choices, kept by the app)
                                    "WindowGeometry", "WindowState", "activeDisplayPlugin", "viewportResolutionScale",
                                    // whether the person's microphone is muted or held to talk, whether their
                                    // personal space is on, the port the app uses, and how much disk its cache takes
                                    "Audio/mutedDesktop", "Audio/mutedHMD", "Audio/pushToTalkDesktop",
                                    "Audio/pushToTalkHMD", "IgnoreRadiusEnabled", "LimitedNodeList.LocalPort",
                                    "maximumCacheSize",
                                    // how the app draws, as the person set it in Settings > Displays or as their
                                    // computer's preset chose: the method, shadows, sync, smoothing, name tags, the
                                    // view's angle and depth, texture memory, detail levels, the refresh profile, and
                                    // how fast entities stream in (each is read when the app starts)
                                    "renderMethod", "shadowsEnabled", "vsyncEnabled", "ambientOcclusionEnabled",
                                    "antialiasingMethod", "msaaSamples", "forwardDefaultApplied", "nametagsEnabled",
                                    "nametagsShowSelf", "maximumTextureMemory", "fieldOfView", "farClip", "nearClip",
                                    "performancePreset", "refreshRateProfile", "desktopWorldDetailQuality",
                                    "hmdWorldDetailQuality", "impostorAngleDeg", "meshLodErrorPixels", "maxOctreePPS",
                                    "customShadersOnModelsReset1_1", "arrival/nearbyRadius", "enableInterstitialMode",
                                    // the headset's comfort settings: the eye distance, the comfort vignette while
                                    // moving, teleporting, and the keyboard's mallets
                                    "hmd.ipdScale", "visionSqueezeEnabled", "visionSqueezeGroundPlaneY",
                                    "visionSqueezePerEye", "visionSqueezeRatioX", "visionSqueezeRatioY",
                                    "visionSqueezeSpotlightSize", "visionSqueezeTransition",
                                    "visionSqueezeTurningXFactor", "visionSqueezeTurningYFactor",
                                    "visionSqueezeUnSqueezeDelay", "visionSqueezeUnSqueezeSpeed", "allowTeleporting",
                                    "preferMalletsOverLaser",
                                    // how the app handles sound: its output buffer and jitter buffers, the
                                    // microphone's echo cancelling and noise reduction, the person's sound levels
                                    // (other people's voices, the world's sounds, local and system sounds), and the
                                    // notice when they speak while muted
                                    "audioOutputBufferFrames", "audioOutputStarveDetectionEnabled",
                                    "dynamicJitterBuffersEnabled", "staticJitterBufferFrames",
                                    "Audio/AcousticEchoCancellation", "Audio/NoiseReduction", "Audio/AvatarGain",
                                    "Audio/InjectorGain", "Audio/LocalInjectorGain", "Audio/SystemInjectorGain",
                                    "Audio/WarnWhenMuted",
                                    // the app's own layout as the person left it: the mute and personal-space
                                    // buttons shown, the chat window's place, the skin, where the system toolbar
                                    // sits, the log window kept on top; and whether the sign-in window has been shown
                                    "AvatarInputs/showAudioTools", "AvatarInputs/showBubbleTools",
                                    "chat/windowGeometry", "skin/current", "toolbar/systemPlace", "keepLogWindowOnTop",
                                    "loginDialogPoppedUp" };
const QStringList PROTECTED_PREFIXES { "RunningScripts/", "AddressManager/", "Start-Up Location/", "Avatar/", "Scripting/",
                                       "Settings/", "Developer/", "Darkride Options/", "private/", "Networking/",
                                       "Account/", "AccountManager/", "FaceTracking/", "SDL2/", "OpenVR/",
                                       // the window's layout (its panels and tabs), and the ticks of the app's own
                                       // menus, which the app keeps under each menu's title
                                       "window/", "File/", "Edit/", "View/", "Build/", "Navigate/", "Tools/", "Help/",
                                       "Display/",
                                       // the panels' colour theme, and Build mode's own view of the assets and what
                                       // it hides or keeps from picking
                                       "panelTheme/", "editor/" };
const QStringList PROTECTED_SUFFIXES { "Location" };

// The keys the app's own parts named while it runs (protectAppKey), as stored, in lower case. Scripts ask from their
// own threads.
QReadWriteLock appKeysLock;
QSet<QString> appKeys;
}

void Setting::protectAppKey(const QString& key) {
    const QString stored = normalizedKey(key).toLower();
    if (stored.isEmpty()) {
        return;
    }
    {
        QReadLocker locker(&appKeysLock);
        if (appKeys.contains(stored)) {
            return;     // the usual case: a menu saves its ticks again and again
        }
    }
    QWriteLocker locker(&appKeysLock);
    appKeys.insert(stored);
}

QString Setting::normalizedKey(const QString& key) {
    QString result;
    result.reserve(key.size());
    for (QChar c : key) {
        if (c == QLatin1Char('\\')) {
            c = QLatin1Char('/');
        }
        if (c == QLatin1Char('/') && (result.isEmpty() || result.endsWith(QLatin1Char('/')))) {
            continue;   // a leading one, or a second in a row
        }
        result.append(c);
    }
    if (result.endsWith(QLatin1Char('/'))) {
        result.chop(1);
    }
    return result;
}

bool Setting::neverToScripts(const QString& key) {
    const QString stored = normalizedKey(key);
    for (const QString& never : NEVER_TO_SCRIPTS) {
        if (stored.compare(never, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool Setting::isProtected(const QString& key) {
    // the key as it is stored: QSettings drops the slashes at either end, joins doubled ones, and Windows reads '\\'
    // as '/'
    const QString setting = normalizedKey(key);
    for (const QString& exact : PROTECTED_EXACT) {
        if (setting.compare(exact, Qt::CaseInsensitive) == 0) {
            return true;
        }
        // and every setting kept under that name ("name/..."), so the list needs no second entry for them
        if (setting.size() > exact.size() && setting.at(exact.size()) == QLatin1Char('/') &&
            setting.startsWith(exact, Qt::CaseInsensitive)) {
            return true;
        }
    }
    for (const QString& prefix : PROTECTED_PREFIXES) {
        if (setting.startsWith(prefix, Qt::CaseInsensitive)) {
            return true;
        }
    }
    for (const QString& suffix : PROTECTED_SUFFIXES) {
        if (setting.endsWith(suffix, Qt::CaseInsensitive)) {
            return true;
        }
    }
    QReadLocker locker(&appKeysLock);
    return appKeys.contains(setting.toLower());
}

bool Setting::refusedProtected(bool worldScript, bool heldToNetworkRule) {
    return worldScript || heldToNetworkRule;
}
