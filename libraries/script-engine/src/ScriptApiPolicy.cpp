//
//  ScriptApiPolicy.cpp
//
//  Created by scripting on 2026-10-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "ScriptApiPolicy.h"

#include <memory>
#include <mutex>

#include <QtCore/QReadWriteLock>
#include <QtCore/QUrl>
#include <QtCore/QUuid>
#include <QtCore/QVariant>
#include <QtCore/QVector>

#include <AddressManager.h>
#include <DependencyManager.h>
#include <NetworkingConstants.h>
#include <EntityItemID.h>
#include <EntityScriptingInterface.h>
#include <ScriptCaller.h>

#include <QtCore/QHash>
#include <QtCore/QMetaObject>
#include <QtCore/QSet>

namespace {

// The globals a world's entity scripts get. Not here, so a stand-in: ScriptDiscoveryService (install, stop, reload the
// visitor's scripts), Menu, Users (ignore, mute, kick), Snapshot, Impostors, Recording, Clipboard, DialogsManager,
// Account/GlobalServices/AccountServices, AvatarBookmarks, LocationBookmarks, DiskCache, Keyboard, Render, LODManager,
// Performance, Workload, Scene, Reticle, Friends, Toolbars, File, AvatarInputs, Panels, AudioScope,
// DesktopPreviewProvider, OffscreenFlags, Test, Desktop and the OverlayWindow/OverlayWebWindow/QmlFragment
// constructors (QML and web windows on the visitor's desktop), StackTest, Resources (for the visitor's own scripts),
// Paths, ResourceRequestObserver.
const QSet<QString> ALLOWED_GLOBALS {
    // the engine's own
    "Script", "Vec3", "Quat", "Mat4", "Uuid", "console", "print", "atob", "btoa", "TREE_SCALE", "debugEntityID",
    "XMLHttpRequest", "WebSocket", "request", "AudioEffectOptions",
    "Http", "Sockets",                 // the WebAssembly engine's factories under XMLHttpRequest and WebSocket (the guest hides them)
    // the world and its content
    "Entities", "Messages", "Audio", "Assets", "Resource", "Model", "DebugDraw", "Overlays", "Picks",
    "Pointers", "RayPick", "LaserPointers", "Selection", "Camera", "Graphics", "TextToSpeech", "SoundCache",
    "AnimationCache", "TextureCache", "MaterialCache", "ModelCache",
    // the visitor as the world sees them
    "MyAvatar", "AvatarList", "AvatarManager", "Controller", "HMD",
    // the app, the part a page would get
    "Window", "Window.location", "Tablet", "tabletInterface", "AddressManager", "location", "Chat", "Settings",
    // reads
    "Stats", "Rates", "AudioStats", "PlatformInfo", "About", "EntityScriptServerLog"
};

// The classes whose objects a world's script may use (by ancestry). The globals' classes, and the classes their
// allowed members hand back.
const QSet<QByteArray> ALLOWED_CLASSES {
    // the globals
    "ScriptEngine", "Vec3", "Quat", "Mat4", "ScriptUUID", "ConsoleScriptingInterface", "AudioEffectOptions",
    "EntityScriptingInterface", "WorldMessages", "AudioScriptingInterface", "AssetScriptingInterface",
    "ScriptableResourceCache", "ModelScriptingInterface", "DebugDraw", "Overlays",
    "PickScriptingInterface", "PointerScriptingInterface", "RayPickScriptingInterface",
    "LaserPointerScriptingInterface", "SelectionScriptingInterface", "Camera", "GraphicsScriptingInterface",
    "TTSScriptingInterface", "SoundCacheScriptingInterface", "AnimationCacheScriptingInterface",
    "TextureCacheScriptingInterface", "MaterialCacheScriptingInterface", "ModelCacheScriptingInterface",
    "MyAvatar", "AvatarManager", "controller::ScriptingInterface", "HMDScriptingInterface",
    "WindowScriptingInterface", "TabletScriptingInterface", "AddressManager", "ChatScriptingInterface",
    "ScriptSettingsInterface", "Stats", "RatesScriptingInterface", "AudioStats", "PlatformInfoScriptingInterface",
    "AboutUtil", "EntityScriptServerLogClient",
    // what allowed members hand back
    "QTimer",                                                       // Script.setTimeout / setInterval
    "TabletProxy",                                                  // Tablet.getTablet
    "controller::MappingBuilderProxy", "controller::RouteBuilderProxy",  // Controller.newMapping and its chain
    "ScriptAudioInjector",                                          // Audio.playSound
    "ScriptableResource",                                           // the caches' prefetch
    "ScriptAvatarData",                                             // AvatarList.getAvatar
    "AssetRequest", "AssetUpload", "GetMappingRequest", "SetMappingRequest", "DeleteMappingsRequest",
    "RenameMappingRequest", "GetAllMappingsRequest",                // Assets
    "ModalDialogListener",                                          // Window.promptAsync
    "HttpRequestObject", "WebSocketObject",                         // the WebAssembly engine's XMLHttpRequest / WebSocket
    "HttpRequestFactory", "WebSocketFactory", "AudioEffectOptionsFactory", "ResourceStates",  // its internal globals
    "AnimationObject", "AnimationFrameObject",                      // AnimationCache
    "scriptable::ScriptableModel", "scriptable::ScriptableMesh", "scriptable::ScriptableMeshPart",  // Graphics
    "Overlay",                                                      // Overlays.getOverlayObject
    "RefusedGlobal",                                                // the stand-in: its name only, for the refusal message
    "SoundScriptingInterface"                                       // SoundCache.getSound: a sound (downloaded, duration, ready)
};

// Kept classes with an ALLOW-list of methods: anything else on them is refused.
const QHash<QByteArray, QSet<QByteArray>> ALLOWED_METHODS {
    { "WindowScriptingInterface", {
        // the app's own dialogs, as a web page may; sizes and focus reads; physics and loading reads
        "alert", "confirm", "prompt", "promptAsync", "hasFocus", "isPhysicsEnabled", "checkForPhysics", "getDeviceSize",
        "getInnerWidth", "getInnerHeight", "getX", "getY", "isPointOnDesktopWindow", "getActiveDisplayPlugin",
        "getDisplayPluginCount", "getDisplayPluginName", "isDisplayPluginHmd", "getWorldLoading",
        "domainLoadingProgress", "getLastDomainConnectionError" } },
    { "TabletScriptingInterface", { "getTablet", "playSound" } },
    { "TabletProxy", {
        // a world's page in the visitor's tablet (a pop-up; later with item 7's prompt); not the buttons, not QML,
        // not a message into whatever page the tablet shows
        "gotoWebScreen", "loadWebScreenOnTop", "popFromStack", "returnToPreviousApp", "gotoHomeScreen", "onHomeScreen",
        "isPathLoaded", "isMessageDialogOpen", "closeDialog", "getLandscape" } },
    { "HMDScriptingInterface", {
        "calculateRayUICollisionPoint", "overlayFromWorldPoint", "worldPointFromOverlay", "sphericalToOverlay",
        "overlayToSpherical", "isHMDAvailable", "isHeadControllerAvailable", "isHandControllerAvailable",
        "isSubdeviceContainingNameAvailable", "isKeyboardVisible", "shouldShowHandControllers", "isHMDMode",
        "getHUDLookAtPosition2DValue", "getHUDLookAtPosition3DValue" } },
    { "scripting::Audio", {
        // sounds and reverb are content; mute, devices, volumes and recordings are the visitor's
        "playSound", "playSystemSound", "playLocalSound", "setReverb", "setReverbOptions", "isStereoInput",
        "getAvatarGain", "getInjectorGain", "getLocalInjectorGain", "getSystemInjectorGain",
        "getPushingToTalkOutputGainDesktop", "getRecording", "getPTT", "getPushingToTalk", "loudnessToLevel" } },
    { "AddressManager", {
        // a world may send you to another world (portals); not your clipboard or history
        "handleLookupString", "goToUser", "goToEntry", "goToViewpointForPath", "isConnected" } },
    { "ChatScriptingInterface", { "showMessage" } }
};

// Kept classes with a DENY-list of methods instead: too large and too much of them content's to allow-list, so a
// member added later is reachable until it is judged. MyAvatar: what persists the visitor's avatar identity and
// points the loaders at a world's content on every start, and the avatar's menu parameters (its clothes shown or
// hidden, shape keys, emotes), which everyone sees and which stay after a world is left (the worn avatar's own
// scripts keep those: ALLOWED_FOR_WORN_AVATAR_SCRIPTS). Controller: the recordings on the visitor's disk, and taking
// the visitor's input for itself (keys, mouse, wheel, touch, joysticks, clicks on entities, the avatar's actions); a
// world's script may still hear the 3D view's keys and use mappings.
const QHash<QByteArray, QSet<QByteArray>> DENIED_METHODS {
    { "MyAvatar", {
        "setSkeletonModelURL", "setSkeletonModelURLFromScript", "useFullAvatarURL", "setAnimGraphUrl",
        "setAnimGraphOverrideUrl", "setCollisionSoundURL", "attach", "detachOne", "detachAll", "setAttachmentData",
        "setAttachmentsVariant", "setAvatarEntityData", "updateAvatarEntity", "clearAvatarEntity", "saveData",
        "loadData", "setDisplayName", "setAvatarParameter",
        // a world's script does not change who the visitor is or what they wear
        "storeAvatarEntityDataPayload", "setSessionUUID", "sendIdentityPacket", "sendAvatarDataPacket", "resetLastSent",
        // the app's own steps while an avatar loads
        "setModelURLFinished", "rigReady", "rigReset", "animGraphLoaded" } },
    { "controller::ScriptingInterface", {
        "startInputRecording", "stopInputRecording", "startInputPlayback", "stopInputPlayback", "saveInputRecording",
        "loadInputRecording", "getInputRecorderSaveDirectory", "captureMouseEvents", "releaseMouseEvents",
        "captureTouchEvents", "releaseTouchEvents", "captureWheelEvents", "releaseWheelEvents", "captureActionEvents",
        "releaseActionEvents",
        // a mapping from JSON is built without RouteBuilderProxy::to, where a world's routes are judged
        "parseMapping", "loadMapping" } },
    { "ControllerScriptingInterface", {
        "captureKeyEvents", "releaseKeyEvents", "captureJoystick", "releaseJoystick", "captureEntityClickEvents",
        "releaseEntityClickEvents" } },
    // Script: a world's script starts no script of its own (Script.load); what it needs comes in through
    // Script.include, into the same engine under the same rules. The Script Log is the visitor's own record of what
    // scripts printed: a world's script adds its lines to it and never empties it
    { "ScriptEngine", { "load", "clearDebugLogWindow" } },
    // console: a world's script prints, times and groups its lines as any script does; console.clear empties the
    // visitor's Script Log, which only the visitor's own scripts may
    { "ConsoleScriptingInterface", { "clear" } },
    // the caches (ModelCache, TextureCache, AnimationCache, SoundCache, MaterialCache): a world's script prefetches
    // what it will show and reads the caches' counts and sizes; the list of every address a cache holds is the
    // visitor's own, and so is the cache's size bookkeeping
    { "ScriptableResourceCache", { "getResourceList", "updateTotalSize" } },
    // Assets: a world's script reads and writes its world's asset server (mappings, get, put, the data helpers); the
    // app's own cache on the visitor's disk, its folder, what it holds and what is saved into it, is the visitor's own
    { "AssetScriptingInterface", {
        "getCacheStatus", "queryCacheMeta", "loadFromCache", "saveToCache", "initializeCache", "canWriteCacheValue",
        "sendFakedHandshake" } }    // a test build's own helper
};

// What the scripts of the avatar the visitor wears may still do of DENIED_METHODS (their engine is
// ScriptEngine::Type::AVATAR, made only for that avatar's own scripts). The avatar file is the visitor's choice, and a
// world can't change which avatar the visitor wears or its scripts (the setters above), so these reach only that
// avatar's own settings: its menu parameters (an imported avatar's gesture script sets them for its faces).
const QHash<QByteArray, QSet<QByteArray>> ALLOWED_FOR_WORN_AVATAR_SCRIPTS {
    { "MyAvatar", { "setAvatarParameter" } }
};

// Properties a world's script may write on an allow-listed class (every other write on such a class is refused).
const QHash<QByteArray, QSet<QByteArray>> ALLOWED_PROPERTY_WRITES {
    { "AddressManager", { "href" } }    // a teleport
};

// What a script of a world that was left may still use (security #32); every other member of every class is refused.
// An empty set: every member. Add an entry only with its reason. What the app takes down itself when a world is left
// (its mappings, pointers, picks, 2D overlays, local entities) needs none.
const QHash<QByteArray, QSet<QByteArray>> ALLOWED_AFTER_WORLD_LEFT {
    // its own sound (a world holds only the injectors Audio.playSound handed it back): nothing else stops it yet
    { "ScriptAudioInjector", { "stop" } },
    // sums on the values given, reaching nothing: a world's ending code often works out what it takes down with them
    { "Vec3", {} }, { "Quat", {} }, { "Mat4", {} }, { "ScriptUUID", {} },
    // writes to the visitor's own log only, where a creator sees that the ending code ran
    { "ConsoleScriptingInterface", {} },
    // the guest's start asks for the program once; a world that was left gets its file name and no source
    // (WasmScriptEngine::scriptSource), so the start ends there
    { "WasmScriptEngine", { "scriptSource" } }
};

// Calls the app records with their caller's world, the visitor's own scripts included (setCallNoter), so that it undoes
// a world's when the world is left.
const QHash<QByteArray, QSet<QByteArray>> NOTED_CALLS {
    // the avatar's animation overrides and their restores (the last setter of each slot)
    { "MyAvatar", { "overrideAnimation", "overrideRoleAnimation", "overrideHandAnimation",
                    "restoreAnimation", "restoreRoleAnimation", "restoreHandAnimation" } }
};

ScriptApiPolicy::CallNoter& callNoter() {
    static ScriptApiPolicy::CallNoter noter;
    return noter;
}

// The signals a script of a world that was left still hears; every other signal of every class stops reaching it the
// moment its world is left. Add an entry only with its reason.
const QHash<QByteArray, QSet<QByteArray>> KEPT_DELIVERIES_AFTER_WORLD_LEFT {
    // the engine tells the script that it ends: where its ending code runs
    { "ScriptEngine", { "scriptEnding" } },
    // its own sound ended (a world holds only the injectors Audio.playSound handed it back)
    { "ScriptAudioInjector", { "finished" } }
};

// Properties a world's script may not write on a deny-listed class.
const QHash<QByteArray, QSet<QByteArray>> DENIED_PROPERTY_WRITES {
    { "MyAvatar", { "skeletonModelURL", "attachmentData", "collisionSoundURL", "displayName", "sessionDisplayName" } }
};

// Properties a world's script may not read.
const QHash<QByteArray, QSet<QByteArray>> DENIED_PROPERTY_READS {
    // the visitor's audio devices, the microphone's volume setting (the visitor's own; a change of it can hint at a
    // Bluetooth headset), the microphone's level and clipping, whether the noise gate is open (when the visitor
    // speaks), and whether a recording the visitor plays on their own avatar is sending, as their signals
    // (DENIED_SIGNALS)
    { "scripting::Audio", { "devices", "inputVolume", "inputLevel", "clipping", "noiseGateOpen", "playingRecording" } },
    { "TabletProxy", { "buttons" } },         // the visitor's buttons
    { "Stats", { "downloadUrls" } }           // what the app is downloading now: the visitor's own, not a world's
};

// Signals of allowed classes a world's script may not hear: they carry the visitor's own data.
const QHash<QByteArray, QSet<QByteArray>> DENIED_SIGNALS {
    // the microphone's samples and level, and when the visitor speaks or clips
    { "AudioScriptingInterface", { "inputReceived", "noiseGateOpened", "noiseGateClosed" } },
    { "scripting::Audio", { "inputLevelChanged", "clippingChanged", "inputVolumeChanged", "noiseGateOpenChanged",
                            "playingRecordingChanged" } },
    // the app's own dialogs' answers (the full local path of what the visitor picks, the prompt's text) and the
    // visitor's snapshots
    { "WindowScriptingInterface", {
        "browseChanged", "browseDirChanged", "saveFileChanged", "assetsDirChanged", "promptTextChanged",
        "stillSnapshotTaken", "snapshot360Taken", "snapshotShared", "processingGifStarted", "processingGifCompleted" } },
    // what the tablet's pages send their scripts and which page the visitor opens: the tablet shows the visitor's
    // apps. Refused outright, not checked per delivery: a delivery is checked when it arrives on the world's script's
    // thread, so a page's event sent before a world's own page opened could arrive after it. A world's page in the
    // tablet stays (gotoWebScreen); a page that talks to a world's script is a Web entity, whose events reach only
    // its own world (CHECKED_DELIVERIES)
    { "TabletProxy", { "webEventReceived", "fromQml", "screenChanged" } },
    // the address a lookup was for when it found nothing, found it offline or was refused: the app's own screen
    // tells the visitor; whether any lookup finished (lookupResultsFinished) stays
    { "AddressManager", { "lookupResultIsOffline", "lookupResultIsNotFound", "lookupResultIsRefused" } }
};

// Signals that carry an entity's id, and which of their arguments are ids: a world's script hears such a signal only
// about the entities it may see (a click or a hover on the visitor's own or the app's local entities, the VR
// keyboard's keys among them, never reaches it), and a Web entity's events only from the world's own entities.
// Checked at each delivery (holdsBackDelivery).
struct DeliveryRule {
    QVector<int> ids;          // the arguments that are entity ids
    bool worldsOwnOnly { false };  // only from an entity the world may change, not one it only reads
    bool never { false };      // the script may connect, and no delivery arrives
    bool bare { false };       // every delivery arrives, without its arguments
    bool ownAddressOnly { false };  // arrives until the world's address is fixed (fixWorldAddresses), then never
    bool publicLinesOnly { false }; // a chat line everyone in the world sees arrives; one shown to the visitor alone never
    // the argument naming the world the signal is for: only that world's scripts hear it. KEPT LAST and set by name
    // (forWorldArgument), never by position: the rules above it are written as lists of true and false, and a true
    // landing on a number here would read as argument 1
    int worldArgument { -1 };
};
DeliveryRule forWorldArgument(int argument) {
    DeliveryRule rule;
    rule.worldArgument = argument;
    return rule;
}
const QHash<QByteArray, QHash<QByteArray, DeliveryRule>> CHECKED_DELIVERIES {
    { "EntityScriptingInterface", {
        { "mousePressOnEntity", { { 0 } } }, { "mouseDoublePressOnEntity", { { 0 } } },
        { "mouseMoveOnEntity", { { 0 } } }, { "mouseReleaseOnEntity", { { 0 } } },
        { "clickDownOnEntity", { { 0 } } }, { "holdingClickOnEntity", { { 0 } } }, { "clickReleaseOnEntity", { { 0 } } },
        { "hoverEnterEntity", { { 0 } } }, { "hoverOverEntity", { { 0 } } }, { "hoverLeaveEntity", { { 0 } } },
        { "enterEntity", { { 0 } } }, { "leaveEntity", { { 0 } } },
        { "addingEntity", { { 0 } } }, { "deletingEntity", { { 0 } } },
        { "collisionWithEntity", { { 0, 1 } } },
        { "webEventReceived", { { 0 }, true } }, { "fromQml", { { 0 }, true } } } },
    // the 3D overlays are local entities (Overlays is the app's own class, listed by name)
    { "Overlays", {
        { "mousePressOnOverlay", { { 0 } } }, { "mouseDoublePressOnOverlay", { { 0 } } },
        { "mouseReleaseOnOverlay", { { 0 } } }, { "mouseMoveOnOverlay", { { 0 } } },
        { "hoverEnterOverlay", { { 0 } } }, { "hoverOverOverlay", { { 0 } } }, { "hoverLeaveOverlay", { { 0 } } },
        { "overlayDeleted", { { 0 } } } } },
    // the entity the app or the visitor's own scripts turned hand touch off for (MyAvatar is the app's own class)
    { "MyAvatar", { { "disableHandTouchForIDChanged", { { 0 } } } } },
    // an entity script finished loading in this engine: the visitor's own entities' scripts share the world's engine
    { "ScriptEngine", { { "entityScriptPreloadFinished", { { 0 } } } } },
    // where the visitor goes next is the visitor's: a world's script hears that the visitor is leaving
    // (hostChanged, without the address: content that tidies up on it keeps working) and may connect to the two
    // signals that only carry the address, of which none arrives. A path or a position inside the world
    // (pathChangeRequired, locationChangeRequired) arrives until the visitor looks another address up (from then on
    // it may be a path in another world; the script still reads the avatar's position). That a lookup finished
    // still arrives
    { "AddressManager", {
        { "hostChanged", { {}, false, false, true } },
        { "possibleDomainChangeRequired", { {}, false, true } },
        { "possibleDomainChangeRequiredViaICEForID", { {}, false, true } },
        { "pathChangeRequired", { {}, false, false, false, true } },
        { "locationChangeRequired", { {}, false, false, false, true } } } },
    // the app connected to a world: that it did, without the world's address (as hostChanged)
    { "WindowScriptingInterface", { { "domainChanged", { {}, false, false, true } } } },
    // the world's chat: a world's script hears the lines everyone in the world sees. A line shown to the visitor
    // alone (the app's answers to what the visitor typed, a line one of the visitor's own scripts shows) is the
    // visitor's own
    { "ChatScriptingInterface", { { "messageReceived", { {}, false, false, false, false, true } } } },
    // a selection list changed: a world's script hears only its own lists (Selection is the app's own class, listed
    // by name)
    { "SelectionScriptingInterface", { { "selectedItemsListChanged", forWorldArgument(1) } } }
};
// Checked and left as they are: the sender's session id (Chat.messageReceived, Messages.messageReceived/dataReceived),
// the visitor's worn entities (addingWearable, deletingWearable: avatar entities, which a world reads anyway).

const DeliveryRule* deliveryRuleFor(const QMetaObject* meta, const QByteArray& name) {
    for (const QMetaObject* cls = meta; cls; cls = cls->superClass()) {
        auto found = CHECKED_DELIVERIES.constFind(QByteArray(cls->className()));
        if (found != CHECKED_DELIVERIES.constEnd()) {
            auto rule = found->constFind(name);
            return rule != found->constEnd() ? &rule.value() : nullptr;
        }
    }
    return nullptr;
}

// An id as a signal carries it: an EntityItemID or a QUuid (the WebAssembly host's relay), or its text (QtScript)
QUuid idOf(const QVariant& value) {
    if (value.userType() == qMetaTypeId<EntityItemID>()) {
        return value.value<EntityItemID>();
    }
    if (value.userType() == QMetaType::QUuid) {
        return value.toUuid();
    }
    return QUuid(value.toString());
}

template <typename Table>
const QSet<QByteArray>* entryFor(const Table& table, const QMetaObject* meta, const QMetaObject** owner = nullptr) {
    for (const QMetaObject* cls = meta; cls; cls = cls->superClass()) {
        auto found = table.constFind(QByteArray(cls->className()));
        if (found != table.constEnd()) {
            if (owner) {
                *owner = cls;
            }
            return &found.value();
        }
    }
    return nullptr;
}

template <typename Table>
bool listed(const Table& table, const QMetaObject* meta, const QByteArray& name) {
    for (const QMetaObject* cls = meta; cls; cls = cls->superClass()) {
        auto found = table.constFind(QByteArray(cls->className()));
        if (found != table.constEnd() && found->contains(name)) {
            return true;
        }
    }
    return false;
}

// The address a world's entity scripts read from the location object (location, Window.location, AddressManager):
// live while the visitor is in the world, and the world's own, fixed, from the moment the address is about to
// change (AddressManager::setBeforeAddressChange), so that a script still running when the visitor moves on reads
// where it is, never where the visitor goes. The first copy stays: a lookup that ends in the same world, or a move
// that fails, leaves a script reading what was true, and nothing is undone. Only the worlds of entities engines
// are listed (noteEntitiesWorld): an avatar's scripts and Make's travel with the visitor and read the live address.
// What a world's script reads live even then: whether the app is connected, and the path (the avatar's position
// and facing, which it reads from MyAvatar anyway).
const QVector<QByteArray> FIXED_ADDRESS_READS { "hostname", "protocol", "placename", "domainID", "worldName",
                                                "worldAuthor", "worldDescription" };
const QByteArray ADDRESS_HREF = "href";
struct FixedAddress {
    QHash<QByteArray, QVariant> reads;   // FIXED_ADDRESS_READS
    QUrl world;                           // href without its path
};
QReadWriteLock worldAddressLock;    // read: a script's read of the address, start to end; write: fixing, listing
QHash<int, std::shared_ptr<const FixedAddress>> worldAddresses;    // an entities engine's world; null: still live

bool isLocationObject(const QMetaObject* meta) {
    for (const QMetaObject* cls = meta; cls; cls = cls->superClass()) {
        if (QByteArray(cls->className()) == "AddressManager") {
            return true;
        }
    }
    return false;
}

} // namespace

void ScriptApiPolicy::noteEntitiesWorld(int world) {
    if (world <= 0) {
        return;
    }
    static std::once_flag hooked;
    std::call_once(hooked, [] { AddressManager::setBeforeAddressChange(&ScriptApiPolicy::fixWorldAddresses); });
    QWriteLocker locker(&worldAddressLock);
    if (!worldAddresses.contains(world)) {
        worldAddresses.insert(world, nullptr);
    }
}

void ScriptApiPolicy::fixWorldAddresses() {
    auto addressManager = DependencyManager::get<AddressManager>();
    if (!addressManager) {
        return;
    }
    // waits for the reads under way (none of them waits for this thread, which is the main thread or the thread of
    // the script whose own call changes the address and so holds no read), so none straddles the change
    QWriteLocker locker(&worldAddressLock);
    std::shared_ptr<FixedAddress> copy;
    for (auto world = worldAddresses.begin(); world != worldAddresses.end();) {
        if (ScriptCaller::isRetired(world.key())) {
            world = worldAddresses.erase(world);
            continue;
        }
        if (!world.value()) {
            if (!copy) {
                copy = std::make_shared<FixedAddress>();
                for (const QByteArray& name : FIXED_ADDRESS_READS) {
                    copy->reads.insert(name, addressManager->property(name.constData()));
                }
                copy->world = addressManager->currentShareableAddress(true);
            }
            world.value() = copy;
        }
        ++world;
    }
}

bool ScriptApiPolicy::fixesAddressRead(const QByteArray& name) {
    return name == ADDRESS_HREF || FIXED_ADDRESS_READS.contains(name);
}

bool ScriptApiPolicy::worldAddressIsFixed(int world) {
    QReadLocker locker(&worldAddressLock);
    return worldAddresses.value(world) != nullptr;
}

bool ScriptApiPolicy::readsWorldAddress(QObject* object, const QMetaObject* meta, const QByteArray& name, QVariant& value) {
    if (!object || !fixesAddressRead(name) || !isLocationObject(meta)) {
        return false;
    }
    // the lock is held over the live read too: the address changes only after fixWorldAddresses had the lock
    QReadLocker locker(&worldAddressLock);
    const std::shared_ptr<const FixedAddress> fixed = worldAddresses.value(ScriptCaller::world());
    if (!fixed) {
        value = object->property(name.constData());
        return true;
    }
    if (name == ADDRESS_HREF) {
        QUrl url = fixed->world;
        auto addressManager = qobject_cast<AddressManager*>(object);
        if (addressManager && url.scheme() == URL_SCHEME_HIFI) {
            url.setPath(addressManager->currentPath());
        }
        value = url;
    } else {
        value = fixed->reads.value(name);
    }
    return true;
}

bool ScriptApiPolicy::allowsGlobal(const QString& name) {
    return ALLOWED_GLOBALS.contains(name);
}

bool ScriptApiPolicy::allowsClass(const QMetaObject* meta) {
    for (const QMetaObject* cls = meta; cls; cls = cls->superClass()) {
        if (ALLOWED_CLASSES.contains(QByteArray(cls->className()))) {
            return true;
        }
    }
    return false;
}

bool ScriptApiPolicy::deniesMethod(const QMetaObject* meta, const QByteArray& name) {
    if (!allowsClass(meta)) {
        return true;
    }
    if (entryFor(ALLOWED_METHODS, meta)) {
        return !listed(ALLOWED_METHODS, meta, name);
    }
    return listed(DENIED_METHODS, meta, name);
}

bool ScriptApiPolicy::allowsForWornAvatarScripts(const QMetaObject* meta, const QByteArray& name) {
    return listed(ALLOWED_FOR_WORN_AVATAR_SCRIPTS, meta, name);
}

bool ScriptApiPolicy::deniesPropertyWrite(const QMetaObject* meta, const QByteArray& name) {
    if (!allowsClass(meta)) {
        return true;
    }
    if (entryFor(ALLOWED_METHODS, meta)) {
        return !listed(ALLOWED_PROPERTY_WRITES, meta, name);
    }
    return listed(DENIED_PROPERTY_WRITES, meta, name);
}

bool ScriptApiPolicy::deniesPropertyRead(const QMetaObject* meta, const QByteArray& name) {
    return !allowsClass(meta) || listed(DENIED_PROPERTY_READS, meta, name);
}

bool ScriptApiPolicy::deniesSignal(const QMetaObject* meta, const QByteArray& name) {
    return !allowsClass(meta) || listed(DENIED_SIGNALS, meta, name);
}

bool ScriptApiPolicy::checksDelivery(const QMetaObject* meta, const QByteArray& name) {
    return deliveryRuleFor(meta, name) != nullptr;
}

bool ScriptApiPolicy::deliversBare(const QMetaObject* meta, const QByteArray& name) {
    const DeliveryRule* rule = deliveryRuleFor(meta, name);
    return rule && rule->bare;
}

bool ScriptApiPolicy::holdsBackDelivery(const QMetaObject* meta, const QByteArray& name, const QVariantList& arguments) {
    const DeliveryRule* rule = deliveryRuleFor(meta, name);
    if (rule && rule->never) {
        return true;
    }
    if (rule && rule->ownAddressOnly) {
        ScriptCaller::WorldScope world(true);
        return ScriptCaller::isRetired() || worldAddressIsFixed(ScriptCaller::world());
    }
    if (rule && rule->publicLinesOnly) {
        ScriptCaller::WorldScope world(true);
        if (ScriptCaller::isRetired()) {
            return true;    // a world that was left hears nothing of the chat of the world the visitor is in now
        }
        // the line's own mark (ChatScriptingInterface sets "local" on a line for the visitor alone and takes it off
        // every line that came through the world); a line that is not a map carries nothing to hear
        const QVariant line = arguments.value(0);
        return line.userType() != QMetaType::QVariantMap || line.toMap().value("local").toBool();
    }
    if (rule && rule->worldArgument >= 0) {
        // for one world: asked as the world's script the delivery is for, on its thread
        ScriptCaller::WorldScope world(true);
        bool ok = false;
        const int forWorld = arguments.value(rule->worldArgument).toInt(&ok);
        return ScriptCaller::isRetired() || !ok || forWorld != ScriptCaller::world();
    }
    auto entities = DependencyManager::get<EntityScriptingInterface>();
    if (!rule || !entities) {
        return false;
    }
    // asked as the world's script the delivery is for (it runs on that script's thread, outside any call of its own)
    ScriptCaller::WorldScope world(true);
    if (ScriptCaller::isRetired()) {
        return true;    // a world that was left hears nothing more
    }
    for (int index : rule->ids) {
        const QUuid id = idOf(arguments.value(index));
        if (id.isNull()) {
            continue;
        }
        if (entities->forWorldRead(id).isNull() || (rule->worldsOwnOnly && !entities->worldMayUse(id))) {
            return true;
        }
    }
    return false;
}

bool ScriptApiPolicy::allowsAfterWorldLeft(const QMetaObject* meta, const QByteArray& name) {
    for (const QMetaObject* cls = meta; cls; cls = cls->superClass()) {
        auto found = ALLOWED_AFTER_WORLD_LEFT.constFind(QByteArray(cls->className()));
        if (found != ALLOWED_AFTER_WORLD_LEFT.constEnd()) {
            return found->isEmpty() || found->contains(name);
        }
    }
    return false;
}

bool ScriptApiPolicy::keepsDeliveryAfterWorldLeft(const QMetaObject* meta, const QByteArray& name) {
    return listed(KEPT_DELIVERIES_AFTER_WORLD_LEFT, meta, name);
}

bool ScriptApiPolicy::notesClass(const QMetaObject* meta) {
    for (const QMetaObject* cls = meta; cls; cls = cls->superClass()) {
        if (NOTED_CALLS.contains(QByteArray(cls->className()))) {
            return true;
        }
    }
    return false;
}

void ScriptApiPolicy::noteCall(const QMetaObject* meta, const QByteArray& method, const QVariantList& arguments) {
    if (!listed(NOTED_CALLS, meta, method)) {
        return;
    }
    const CallNoter& noter = callNoter();
    if (noter) {
        noter(ScriptCaller::world(), method, arguments);
    }
}

void ScriptApiPolicy::setCallNoter(CallNoter noter) {
    // once, at the app's start, before any script runs
    callNoter() = std::move(noter);
}

QString ScriptApiPolicy::refusalLine(const QString& object, const QString& member) {
    return QString("%1%2 is for the visitor's own scripts; a world's script may not use it")
        .arg(object, member.isEmpty() ? QString() : "." + member);
}
