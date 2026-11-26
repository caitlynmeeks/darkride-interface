//
//  VrScreen.cpp
//  interface/src/ui
//
//  See VrScreen.h.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VrScreen.h"

#include <memory>

#include <QtCore/QThread>
#include <QtGui/QGuiApplication>
#include <QtGui/QInputMethodQueryEvent>
#include <QtGui/QStyleHints>
#include <QtGui/QWheelEvent>
#include <QtQml/QQmlContext>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtGui/QPointingDevice>
#endif

#include <AbstractViewStateInterface.h>

#include <EntityScriptingInterface.h>
#include <EntityTreeRenderer.h>
#include <GeometryCache.h>
#include <GLMHelpers.h>
#include <NumericalConstants.h>
#include <RenderableWebEntityItem.h>
#include <shared/LocalFileAccessGate.h>
#include <SharedUtil.h>
#include <SpatiallyNestable.h>
#include <controllers/Actions.h>
#include <controllers/StandardControls.h>
#include <controllers/UserInputMapper.h>
#include <controllers/impl/Endpoint.h>
#include <controllers/impl/Mapping.h>
#include <controllers/impl/Route.h>
#include <PointerManager.h>
#include <ui/OffscreenQmlSurface.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "KeyboardFocus.h"
#include "avatar/AvatarManager.h"
#include "avatar/MyAvatar.h"
#include "scripting/HMDScriptingInterface.h"
#include "ui/Keyboard.h"
#include "ui/Panels.h"
#include "ui/ScreenHooks.h"

using namespace vrscreen;

namespace {

const QString SLOT_LEFT_URL = "qrc:///qml/darkride/ScreenSlotLeft.qml";
const QString SLOT_MIDDLE_URL = "qrc:///qml/darkride/ScreenSlotMiddle.qml";
const QString SLOT_RIGHT_URL = "qrc:///qml/darkride/ScreenSlotRight.qml";
const QString GRAB_BAR_URL = "qrc:///qml/darkride/ScreenGrabBar.qml";
// the screen's own keyboard: one page, its keys and the suggestion strip above them
const QString KEYS_URL = "qrc:///qml/darkride/ScreenKeys.qml";
const glm::vec2 KEYS_PIXELS { 680.0f, 300.0f };
// the middle slot's tab for the tablet's content, a script's page (Panels' TABLET_TAB)
const QString TABLET_TAB = "Tablet";
// where the keyboard first comes up in a show: this much below the screen's middle, at the nearest the screen can be
// (where a lap keyboard is; windowslab's draft, as Caity tried it 11-25)
const float KEYS_BELOW_DEGREES = 20.0f;
// a key's press, felt in the hand that pressed it: a short tick, softer than the menu hold's
const float KEY_PULSE_STRENGTH = 0.6f;
const float KEY_PULSE_MS = 13.0f;
// the keyboard's page comes within this of its first raise (one surface and a small page), or it failed
const int KEYS_LOAD_LIMIT_MS = 3000;
const glm::vec2 GRAB_BAR_PIXELS { 240.0f, 35.0f };
const char* SLOT_RIGHT = "right";
const float PIECE_THICKNESS = 0.01f;
// A surface only redraws when its page changes, but each redraw syncs on the main thread: the panel you use gets the
// tablet's rate, and the side panels and the bar a rate that costs next to nothing while they animate (timing run, 11-01)
const int MIDDLE_MAX_FPS = 90;
const int SIDE_MAX_FPS = 30;
const int DRAG_INTERVAL_MS = 11;     // about 90 Hz, only while the bar or a grip is held
// A moved screen eases toward where the hand wants it (exponential smoothing by the time since the last tick, so it
// feels the same whatever the timer's drift): about 38 ms behind, a quarter of the way each 11 ms tick (Caity, 11-25:
// a hand's little twitches juddered the screen). A tick later than this counts as this (a stall doesn't jump it).
const float DRAG_EASE_MS = 38.0f;
const float DRAG_EASE_LONGEST_TICK_MS = 100.0f;
// the hand's push in or out counts only past this (metres of hand): the depth gain triples a twitch
const float DRAG_DEPTH_DEAD_ZONE = 0.015f;
// The grip, as the hand controllers' scripts read it (controllerDispatcherUtils.js: a grab starts above BUMPER_ON_VALUE
// and ends below TRIGGER_OFF_VALUE)
const float GRIP_ON_VALUE = 0.5f;
const float GRIP_OFF_VALUE = 0.1f;
// a laser just past a panel's edge still has it
const float POINT_MARGIN = 0.02f;
// A squeeze next to something the hand can pick up picks it up, as ever: the near grab's reach (nearGrabEntity.js: its
// bounding box within NEAR_GRAB_DISTANCE of the hand, its centre within NEAR_GRAB_RADIUS), and its laser leaves the screen
const float NEAR_GRAB_DISTANCE = 0.14f;
const float NEAR_GRAB_RADIUS = 1.0f;
const int REMAKE_DELAY_MS = 500;
// The warm-up (the surface pool; performance's placement, 11-01 20:3x). At headset entry it runs back to back, a step
// per event-loop turn, inside the entry's own gap: the runtime shows its transition until our first frame. A step makes
// one surface (~7-19 ms on the main thread, its first sync ~35 ms follows on its own) or one page (editor-ui's, ~50-70
// ms). What comes later (the pages after sign-in, the radio's slot) is staggered instead, one step per WARM_STEP_MS, and
// never while the avatar rides or stands in a moving frame (the vehicle rule: nothing new shares a ride's frame).
const int WARM_START_DELAY_MS = 0;       // the next turn after entering
const int WARM_STEP_MS = 150;
const int WARM_RETRY_MS = 500;           // on a ride or moving: wait until off it and still
// The settle step: time for the draws (the pages' first sync in their slots) before the surfaces are paused, in ticks.
// Nothing shows a kept surface's picture while the screen is hidden, and a surface draws again only once its last
// picture has been taken (SharedObject::onTimer: one frame queued at a time), so each tick but the last two takes it and
// gives it back to the texture cache; the last 200 ms leave the newest picture, pages and all, for the first show.
const int WARM_SETTLE_TICK_MS = 100;
const int WARM_SETTLE_TICKS = 5;         // 500 ms
const float WARM_MOVING_SPEED = 0.3f;    // m/s
const uint64_t MIN_TOGGLE_INTERVAL_USECS = 300 * USECS_PER_MSEC;
// the menu button held this long brings up Home (a long press's usual length); a shorter press toggles as it's let go
const int MENU_HOLD_MS = 500;
// the buzz that says the hold was taken: the controller scripts' own short tick (controllerDispatcherUtils.js)
const float MENU_HOLD_PULSE_STRENGTH = 1.0f;
const float MENU_HOLD_PULSE_MS = 13.0f;

// The app's own QML, made from C++. A Web entity reads this at creation (WebEntityItem.cpp); it's up only for the call
// that creates the entity, with no events processed inside, so nothing else can be made under it.
class AppMadeEntityScope {
public:
    AppMadeEntityScope() { ::hifi::scripting::setLocalAccessSafeThread(true); }
    ~AppMadeEntityScope() { ::hifi::scripting::setLocalAccessSafeThread(false); }
};

float degreesPerPixel() {
    static const float value = [] {
        bool ok = false;
        const float fromEnvironment = qEnvironmentVariable("DARKRIDE_VR_SCREEN_DEGREES_PER_PIXEL").toFloat(&ok);
        return ok && fromEnvironment > 0.0f ? fromEnvironment : DEFAULT_DEGREES_PER_PIXEL;
    }();
    return value;
}

// tests: DARKRIDE_VR_SCREEN_WARM_DELAY_MS puts the warm-up where a timing run can see it, in a settled world
int warmStartDelay() {
    static const int value = [] {
        bool ok = false;
        const int fromEnvironment = qEnvironmentVariable("DARKRIDE_VR_SCREEN_WARM_DELAY_MS").toInt(&ok);
        return ok && fromEnvironment >= 0 ? fromEnvironment : WARM_START_DELAY_MS;
    }();
    return value;
}

glm::vec2 toVec2(const QSize& size) {
    return glm::vec2(size.width(), size.height());
}

}   // namespace

bool VrScreen::isOn() {
    static const bool onInDesktop = qEnvironmentVariableIsSet("DARKRIDE_VR_SCREEN");
    return onInDesktop || qApp->isHMDMode();
}

VrScreen::VrScreen() {
    _dragTimer.setInterval(DRAG_INTERVAL_MS);
    connect(&_dragTimer, &QTimer::timeout, this, &VrScreen::dragTick);
    _stickTimer.setInterval(DRAG_INTERVAL_MS);
    connect(&_stickTimer, &QTimer::timeout, this, &VrScreen::stickTick);
    _warmTimer.setSingleShot(true);
    connect(&_warmTimer, &QTimer::timeout, this, &VrScreen::warmStep);
    // entering and leaving the headset (the warm-up, and hiding as it comes off); a Desktop test warms at its first
    // display. Connected now, as the app is made: the first display starts before anything shows the screen.
    connect(qApp, &Application::activeDisplayPluginChanged, this, &VrScreen::displayChanged);
    // the kept surfaces go before QML stops, as any hidden piece's would (connected before any surface's own quit)
    connect(qApp, &QCoreApplication::aboutToQuit, this, &VrScreen::stopKeeping);
    _keysLoadTimer.setSingleShot(true);
    _keysLoadTimer.setInterval(KEYS_LOAD_LIMIT_MS);
    connect(&_keysLoadTimer, &QTimer::timeout, this, &VrScreen::keysDidntLoad);
    _menuHoldTimer.setSingleShot(true);
    _menuHoldTimer.setInterval(MENU_HOLD_MS);
    connect(&_menuHoldTimer, &QTimer::timeout, this, &VrScreen::menuHeld);
    Panels::setScreenWindowCheck([](QQuickWindow* window) {
        auto screen = DependencyManager::get<VrScreen>();
        return screen && screen->ownsWindow(window);
    });
    Panels::setScreenShowInFront(
        [](bool dialogOnly) {
            if (auto screen = DependencyManager::get<VrScreen>()) {
                screen->showInFront(dialogOnly);
            }
        },
        [] {
            if (auto screen = DependencyManager::get<VrScreen>()) {
                screen->dialogOnlyDone();
            }
        });
    // the middle slot's close box (ui/ScreenHooks.h): put away as the menu button does, so a dialog over the middle is
    // answered Cancel first rather than hidden with the screen, and with the same repeat guard (toggle)
    Panels::setScreenClose([] {
        auto screen = DependencyManager::get<VrScreen>();
        if (screen && screen->isShown()) {
            screen->toggle();
        }
    });
    // HMD.openTablet and closeTablet: apps call them to bring up what they've just opened
    // A dialog-only screen (a world's dialog) isn't the tablet shown: an app's openTablet brings the whole screen then
    connect(DependencyManager::get<HMDScriptingInterface>().data(), &HMDScriptingInterface::showTabletChanged, this, [this](bool show) {
        if (!isOn()) {
            return;
        }
        if (show) {
            this->show();
        } else if (_shown && !_dialogOnly) {
            hide();
        }
    });
}

void VrScreen::connectOnce() {
    if (_connected) {
        return;
    }
    _connected = true;
    // the keyboard: while the screen is up, its own panel takes every raise and lower (Keyboard asks on the main thread)
    DependencyManager::get<Keyboard>()->setPanelHandler([](bool raised) {
        auto screen = DependencyManager::get<VrScreen>();
        return screen && screen->showKeys(raised);
    });
    // the stick scroll: a device's default mapping comes back AT THE FRONT when it's reloaded (a controller reconnects),
    // just before this signal, so while pointing the stick's own mapping goes back in front of it (scripting, 11-26);
    // and the dominant hand changed in Settings: off, and its next hover reads the other stick (V18)
    connect(DependencyManager::get<UserInputMapper>().data(), &UserInputMapper::hardwareChanged, this, [this] {
        if (_stickOn) {
            auto mapper = DependencyManager::get<UserInputMapper>();
            mapper->disableMapping(_stickMapping);
            mapper->enableMapping(_stickMapping);
        }
    });
    connect(DependencyManager::get<AvatarManager>()->getMyAvatar().get(), &MyAvatar::dominantHandChanged, this, [this] {
        _stickHovers.clear();
        setStickScroll(false);
    });
    connect(DependencyManager::get<Panels>().data(), &Panels::screenSlotSizeChanged, this, &VrScreen::slotSizeChanged);
    connect(DependencyManager::get<Panels>().data(), &Panels::screenSlotFilled, this, &VrScreen::slotFilled);
    // the pages can't be made before sign-in: once Panels has restored, the ones still missing, staggered
    connect(DependencyManager::get<Panels>().data(), &Panels::restored, this, [this] {
        if (!_keeping) {
            return;
        }
        _warmPages = true;
        _warmAnnounce = true;
        // a warm-up still pending (the entry's) makes them in its own mode; otherwise staggered
        if (!_warmTimer.isActive()) {
            warmLater();
        }
    });
}

void VrScreen::toggle() {
    // a second guard, beside the rule on worlds' mappings: nothing (a stuck button, a mapping) can make the screen rebuild
    // its surfaces in a loop, on a ride or anywhere
    const uint64_t now = usecTimestampNow();
    if (now - _lastToggle < MIN_TOGGLE_INTERVAL_USECS) {
        return;
    }
    _lastToggle = now;
    // the menu button answers a dialog first (Cancel), as Escape does on the desktop; the screen stays
    auto panels = DependencyManager::get<Panels>();
    if (_shown && panels->cancelScreenDialog()) {
        return;
    }
    if (_shown) {
        hide();
    } else {
        show();
    }
}

void VrScreen::menuButton(bool down) {
    if (down) {
        _menuDown = true;
        _menuHeld = false;
        _menuHoldTimer.start();
        return;
    }
    if (!_menuDown) {
        return;   // a release whose press this didn't take (before the headset, or on the arrival screen)
    }
    _menuDown = false;
    _menuHoldTimer.stop();
    if (!_menuHeld) {
        toggle();
    }
}

void VrScreen::menuHeld() {
    if (!_menuDown || !isOn()) {
        return;   // let go, or the headset came off while it was held
    }
    _menuHeld = true;   // its release does nothing more
    // the dialog first, as a press does (Cancel; the screen stays)
    auto panels = DependencyManager::get<Panels>();
    if (_shown && panels->cancelScreenDialog()) {
        return;
    }
    // felt in the hand that holds the menu button: the other one from the dominant hand (Y or B, standard.json)
    auto myAvatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const bool leftHanded = myAvatar && myAvatar->getDominantHand() == myAvatar->DOMINANT_LEFT_HAND;
    DependencyManager::get<UserInputMapper>()->triggerHapticPulse(MENU_HOLD_PULSE_STRENGTH, MENU_HOLD_PULSE_MS,
                                                                  leftHanded ? controller::Hand::RIGHT : controller::Hand::LEFT);
    if (!_shown) {
        show();   // first: before the screen's first show in a session the middle slot doesn't exist yet
    }
    panels->showHome();
}

void VrScreen::show() {
    if (_shown) {
        if (_dialogOnly) {
            showInFront(false);   // the whole screen, around the dialog that's up
        }
        return;
    }
    showPieces(false);
}

void VrScreen::showPieces(bool dialogOnly) {
    if (_shown) {
        return;
    }
    _dialogOnly = dialogOnly;
    connectOnce();
    // only while shown: a world change deletes thousands of entities, and none of them should reach a hidden screen
    auto entities = DependencyManager::get<EntityScriptingInterface>();
    _entityConnections = {
        connect(entities.data(), &EntityScriptingInterface::deletingEntity, this, &VrScreen::entityDeleted),
        connect(entities.data(), &EntityScriptingInterface::mousePressOnEntity, this, &VrScreen::mousePressed),
        connect(entities.data(), &EntityScriptingInterface::mouseReleaseOnEntity, this, &VrScreen::mouseReleased),
        // a press's moves, for a scroll by a drag (one comparison unless a press on a page is held)
        connect(entities.data(), &EntityScriptingInterface::mouseMoveOnEntity, this, &VrScreen::mouseMoved),
        // the bar's capsule brightens while a laser is on it (ScreenGrabBar.qml); a panel the dominant hand points at
        // takes that hand's stick for scrolling
        connect(entities.data(), &EntityScriptingInterface::hoverEnterEntity, this, [this](const EntityItemID& id, const PointerEvent& event) {
            barHovered(id, true);
            stickHover(id, event, true);
        }),
        connect(entities.data(), &EntityScriptingInterface::hoverLeaveEntity, this, [this](const EntityItemID& id, const PointerEvent& event) {
            barHovered(id, false);
            stickHover(id, event, false);
        }),
        // the grips: the input mapper says when one changes (nothing polls them)
        connect(DependencyManager::get<UserInputMapper>().data(), &UserInputMapper::inputEvent, this, &VrScreen::gripChanged)
    };
    if (_gripInputs[0] == -1) {
        auto mapper = DependencyManager::get<UserInputMapper>();
        _gripInputs[0] = (int)mapper->findDeviceInput("Standard.LeftGrip").getID();
        _gripInputs[1] = (int)mapper->findDeviceInput("Standard.RightGrip").getID();
    }
    // A trigger's pull tips the hand, and its laser moved past Qt's drag distance (10 pixels) before the release, so a list
    // or a page took the press as the start of a drag and the row or button under it took no click (Caity, 11-25: the
    // menu's rows, Settings' graphics choices). While the screen is up a press must move further to be a drag. It's the
    // whole app's while the screen is up (the desktop docks' pages too), and put back at the hide
    if (_savedDragDistance < 0) {
        _savedDragDistance = QGuiApplication::styleHints()->startDragDistance();
        QGuiApplication::styleHints()->setStartDragDistance(SCREEN_DRAG_DISTANCE);
    }
    // a grip already squeezed before the show (or let go while hidden) is no new squeeze
    _gripHeld[0] = _gripHeld[1] = false;
    faceHead();
    _shown = true;
    // what isn't warm yet is made now, as before, and kept at the next hide
    _warmTimer.stop();

    const Arrangement places = arrangement();
    makePiece(Middle, places);
    if (!dialogOnly) {
        makeOtherPieces(places);
    }
    tellState();
    if (!dialogOnly) {
        DependencyManager::get<HMDScriptingInterface>()->setShouldShowTablet(true);
    }
    qCDebug(interfaceapp) << "VR screen: shown, yaw" << _yaw << (dialogOnly ? "(dialog only)" : "");
}

void VrScreen::makeOtherPieces(const Arrangement& places) {
    makePiece(Left, places);
    if (DependencyManager::get<Panels>()->screenSlotSize(SLOT_RIGHT).isValid()) {
        makePiece(Right, places);
    }
    makePiece(Bar, places);
}

void VrScreen::showInFront(bool dialogOnly) {
    if (!isOn()) {
        return;   // nothing pops the screen on a plain desktop (editor-ui's guard, again here)
    }
    if (!_shown) {
        showPieces(dialogOnly);
        return;
    }
    endDrag();
    faceHead();
    movePieces();
    tellCovered();
    if (_dialogOnly && !dialogOnly) {
        _dialogOnly = false;
        makeOtherPieces(arrangement());
        DependencyManager::get<HMDScriptingInterface>()->setShouldShowTablet(true);
    }
    tellState();
}

void VrScreen::dialogOnlyDone() {
    if (_dialogOnly) {
        hide();
    }
}

void VrScreen::faceHead() {
    updateHead();
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    glm::quat orientation = avatar->getHMDSensorOrientation();
    if (!qApp->isHMDMode()) {
        // Desktop tests (DARKRIDE_VR_SCREEN): there's no head pose, so the camera stands in for it
        orientation = glm::inverse(glmExtractRotation(avatar->getSensorToWorldMatrix())) * qApp->getCamera().getOrientation();
    }
    _yaw = yawOf(orientation * glm::vec3(0.0f, 0.0f, -1.0f));
    _pitch = DEFAULT_PITCH_DEGREES;
}

void VrScreen::hide() {
    if (!_shown) {
        return;
    }
    endDrag();
    endPress();
    _stickHovers.clear();
    setStickScroll(false);
    if (_savedDragDistance >= 0) {
        QGuiApplication::styleHints()->setStartDragDistance(_savedDragDistance);
        _savedDragDistance = -1;
    }
    _shown = false;
    _dialogOnly = false;
    tellCovered();   // nothing hides the kept slots now
    for (const QMetaObject::Connection& connection : _entityConnections) {
        disconnect(connection);
    }
    // the pages first. While the surfaces are kept (in the headset) the pages stay in their slots, unseen, so the next
    // show only resumes them; otherwise they go home before their hosts die
    if (_keeping) {
        DependencyManager::get<Panels>()->hideScreenSlots();
    } else {
        DependencyManager::get<Panels>()->releaseScreenSlots();
    }
    _changing = true;
    for (int piece = 0; piece < PIECE_COUNT; ++piece) {
        deletePiece((Piece)piece);
    }
    _changing = false;
    // the keyboard went with the other pieces (its surface is kept, paused); the next show's first raise places it
    // afresh. The Keyboard is told before it's lowered, which the panel no longer takes (the screen isn't up)
    _keysPlaced = false;
    _keysLoadTimer.stop();
    DependencyManager::get<Keyboard>()->setPanelEntity(QUuid());
    DependencyManager::get<Keyboard>()->setRaised(false);
    // and no slot still says it's up (kept slots come back with the next show): the Keyboard is asked to lower again
    // by each, which the panel no longer takes either
    ScreenSlotHook::lowerAll();
    DependencyManager::get<HMDScriptingInterface>()->setShouldShowTablet(false);
    if (_keeping && (!_toWarm.isEmpty() || _warmLoaded || _warmDrawing || !_warmUnpaused.isEmpty())) {
        warmLater();
    }
    qCDebug(interfaceapp) << "VR screen: hidden";
}

bool VrScreen::ownsWindow(QQuickWindow* window) const {
    if (!window) {
        return false;
    }
    // a kept slot surface, hidden or shown: in the headset the pages stay in them while the screen is hidden. Only
    // surfaces VrScreen made are here, never a world's Web entity
    for (auto it = _surfaceUrls.cbegin(); it != _surfaceUrls.cend(); ++it) {
        if (Panels::isScreenSlotUrl(it.value()) && it.key()->getWindow() == window) {
            return true;
        }
    }
    if (!_shown) {
        return false;
    }
    auto entities = qApp->getEntities();
    if (!entities) {
        return false;
    }
    // the keyboard's too, while it's up: Panels gives its page the app's hook for its keys only in the screen's window
    for (Piece piece : { Left, Middle, Right, Keys }) {
        if (_pieces[piece].isNull()) {
            continue;
        }
        auto web = std::dynamic_pointer_cast<render::entities::WebEntityRenderer>(
            entities->renderableForEntityId(EntityItemID(_pieces[piece])));
        if (web && web->getEventHandler() == window) {
            return true;
        }
    }
    return false;
}

Arrangement VrScreen::arrangement() const {
    auto panels = DependencyManager::get<Panels>();
    SlotPixels pixels;
    pixels.left = toVec2(panels->screenSlotSize("left"));
    pixels.middle = toVec2(panels->screenSlotSize("middle"));
    pixels.right = toVec2(panels->screenSlotSize(SLOT_RIGHT));
    return arrange(pixels, degreesPerPixel(), _distance);
}

Pose VrScreen::placedPiece(const Arrangement& places, Piece piece) const {
    if (piece == Keys) {
        return placed(keysArranged(), _keysHead, _keysYaw, _keysPitch);
    }
    const Pose& arranged = piece == Left ? places.left : piece == Middle ? places.middle : piece == Right ? places.right : places.bar;
    return placed(arranged, _head, _yaw, _pitch);
}

Pose VrScreen::keysArranged() const {
    // as big as its pixels would be at the screen's own distance, wherever it's put (nearer, it looks bigger)
    Pose keys;
    keys.size = glm::vec2(metresForDegrees(KEYS_PIXELS.x * degreesPerPixel()), metresForDegrees(KEYS_PIXELS.y * degreesPerPixel()));
    keys.position = glm::vec3(0.0f, 0.0f, -_keysDistance);
    return keys;
}

void VrScreen::makePiece(Piece piece, const Arrangement& places) {
    if (!_pieces[piece].isNull()) {
        return;
    }
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const Pose pose = placedPiece(places, piece);
    const glm::mat4 sensorToWorld = avatar->getSensorToWorldMatrix();
    const float scale = avatar->getSensorToWorldScale();
    const PieceSpec spec = pieceSpec(piece, places);

    EntityItemProperties properties;
    properties.setType(EntityTypes::Web);
    properties.setName(spec.name);
    properties.setSourceUrl(spec.url);
    properties.setParentID(AVATAR_SELF_ID);
    properties.setParentJointIndex(SENSOR_TO_WORLD_MATRIX_INDEX);
    properties.setPosition(transformPoint(sensorToWorld, pose.position));
    properties.setRotation(glmExtractRotation(sensorToWorld) * pose.rotation);
    properties.setDimensions(glm::vec3(spec.metres, PIECE_THICKNESS * scale));
    properties.setDPI((uint16_t)spec.dpi);
    properties.setMaxFPS(spec.fps);
    properties.setPrimitiveMode(PrimitiveMode::SOLID);
    // the screen is the visitor's own, not part of the world: no shadow of it on the floor or a car (and no draw of it in
    // the shadow pass; an entity casts one by default)
    properties.setCanCastShadow(false);
    // the bar is a capsule on nothing (ScreenGrabBar.qml), the keyboard a rounded panel: drawn blended, their surfaces'
    // clear is see-through
    properties.setTransparentBackground(piece == Bar || piece == Keys);
    properties.getGrab().setGrabbable(false);
    properties.setIgnorePickIntersection(false);
    // no gold frame around the piece a press gives the typing to (KeyboardFocus's highlight, for a world's Web entities):
    // the laser and the page itself show it (Caity, 11-25)
    properties.setShowKeyboardFocusHighlight(false);
    properties.setAlpha(1.0f);
    properties.setVisible(true);

    auto entities = DependencyManager::get<EntityScriptingInterface>();
    {
        AppMadeEntityScope appMade;
        _pieces[piece] = entities->addEntityInternal(properties, entity::HostType::LOCAL);
    }
    // before the renderer exists: it builds its surface at once, and it's made on a later update (addingEntity is queued)
    render::entities::WebEntityRenderer::setAppSurface(_pieces[piece], true);
}

VrScreen::PieceSpec VrScreen::pieceSpec(Piece piece, const Arrangement& places) const {
    static const char* NAMES[] = { "left", "middle", "right" };
    const Pose arranged = piece == Keys ? keysArranged() : piece == Left ? places.left : piece == Middle ? places.middle :
        piece == Right ? places.right : places.bar;
    const float scale = DependencyManager::get<AvatarManager>()->getMyAvatar()->getSensorToWorldScale();
    PieceSpec spec;
    glm::vec2 pixels = GRAB_BAR_PIXELS;
    spec.url = GRAB_BAR_URL;
    spec.name = "VR screen grab bar";
    if (piece == Keys) {
        pixels = glm::round(KEYS_PIXELS * textureScale(degreesPerPixel()));
        spec.url = KEYS_URL;
        spec.name = "VR screen keyboard";
    } else if (piece != Bar) {
        pixels = glm::round(toVec2(DependencyManager::get<Panels>()->screenSlotSize(NAMES[piece])) * textureScale(degreesPerPixel()));
        spec.url = piece == Left ? SLOT_LEFT_URL : piece == Middle ? SLOT_MIDDLE_URL : SLOT_RIGHT_URL;
        spec.name = QString("VR screen ") + NAMES[piece];
    }
    spec.dpi = dpiForWidth(pixels.x, arranged.size.x * scale);
    // Half a pixel more than asked for. The renderer works the surface's pixels out again on every update, from the
    // entity's metres x its parent's scale (taken from the sensor-to-world matrix, so it wobbles in its last digits as
    // the avatar moves) x the dpi, and cuts the fraction off. Metres for exactly N pixels land a hair under or over N, so
    // the surface flipped between N - 1 and N pixels and was resized, and laid out again, while shown. N + 0.5 cuts to N
    // every time (and in surfaceSize below); the piece is 0.5 / N wider than its page, too little to see. The half pixel
    // covers a wobble of up to 1 part in 2N: a real change of the avatar's scale still resizes the surface, as it should.
    // It doesn't help a piece over the renderer's 4096 limit (its longest side is scaled back to a whole 4096); none is.
    const glm::vec2 STEADY_HALF_PIXEL(0.5f);
    spec.metres = metresForPixels(pixels + STEADY_HALF_PIXEL, spec.dpi);
    spec.fps = piece == Middle ? MIDDLE_MAX_FPS : SIDE_MAX_FPS;
    return spec;
}

QSize VrScreen::surfaceSize(const PieceSpec& spec) {
    // as WebEntityRenderer::getWindowSize works it out from the entity (its metres x inches x whole-number dpi, the
    // longest side at most 4096), so a warm surface needs no new size, and no new layout, at the show
    const float MAX_WINDOW_SIZE = 4096.0f;
    glm::vec2 window = spec.metres;
    window *= METRES_TO_INCHES * (float)(uint16_t)spec.dpi;
    const float longest = std::max(window.x, window.y);
    if (longest > MAX_WINDOW_SIZE) {
        window *= MAX_WINDOW_SIZE / longest;
    }
    return QSize(window.x, window.y);
}

bool VrScreen::isPieceUrl(const QString& url) {
    return url == SLOT_LEFT_URL || url == SLOT_MIDDLE_URL || url == SLOT_RIGHT_URL || url == GRAB_BAR_URL || url == KEYS_URL;
}

QSharedPointer<OffscreenQmlSurface> VrScreen::makeSurface(const QString& url, bool warm) {
    // as the app's acquire operator makes its own QML surfaces (ApplicationStartup.cpp)
    QSharedPointer<OffscreenQmlSurface> surface(new OffscreenQmlSurface(), [](OffscreenQmlSurface* surface) {
        AbstractViewStateInterface::instance()->sendLambdaEvent([surface] {
            delete surface;
        });
    });
    QObject::connect(surface.data(), &hifi::qml::OffscreenSurface::rootContextCreated, [surface = surface.data(), warm] {
        Application::setupQmlSurface(surface->getSurfaceContext(), true);
        // made while hidden: the slot doesn't tell Panels it's ready (it would be refused); VrScreen does at the show
        surface->getSurfaceContext()->setContextProperty("screenSlotWarm", warm);
    });
    if (url == KEYS_URL) {
        // the keyboard's page, made at its first raise: told where the typing goes as soon as it's there
        QObject::connect(surface.data(), &hifi::qml::OffscreenSurface::rootItemCreated, this, [this] {
            _keysLoadTimer.stop();
            tellKeysLater();
        });
    } else if (Panels::isScreenSlotUrl(url)) {
        // a slot's page giving the typing to another box with no press (a world's dialog that opens with its field
        // focused, a password box among them): the slot's keyboardRaised stays true, so nothing else would say so. While
        // the keyboard is up it's told again (queued and coalesced; a focus change is rare)
        QObject::connect(surface.data(), &hifi::qml::OffscreenSurface::rootItemCreated, this, [this, surface = surface.data()] {
            if (QQuickWindow* window = surface->getWindow()) {
                connect(window, &QQuickWindow::focusObjectChanged, this, [this] {
                    if (_shown && !_pieces[Keys].isNull()) {
                        tellKeysLater();
                    }
                });
            }
            // a slot's page arriving while the keyboard is up: what it hides, once the page is the piece's
            QMetaObject::invokeMethod(this, [this] {
                if (_shown && !_pieces[Keys].isNull()) {
                    tellCovered();
                }
            }, Qt::QueuedConnection);
        });
    }
    {
        AppMadeEntityScope appMade;
        surface->load(url);
    }
    _surfaceUrls.insert(surface.data(), url);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // who holds a press on this page (a scroll by a drag never takes one its holder keeps): its own mouse device says,
    // only when a grab changes (a press, a release, a list or a slider taking it over)
    const QPointingDevice* device = surface->mouseDevice();
    connect(device, &QPointingDevice::grabChanged, this,
            [this, device](QObject* grabber, QPointingDevice::GrabTransition transition, const QPointerEvent*, const QEventPoint&) {
        if (transition == QPointingDevice::GrabExclusive) {
            _pressHolders.insert(device, grabber);
        } else if ((transition == QPointingDevice::UngrabExclusive || transition == QPointingDevice::CancelGrabExclusive) &&
                   _pressHolders.value(device) == grabber) {
            _pressHolders.remove(device);
        }
    });
    connect(device, &QObject::destroyed, this, [this, device] { _pressHolders.remove(device); });
#endif
    return surface;
}

QSharedPointer<OffscreenQmlSurface> VrScreen::takeSurface(const QString& url) {
    QSharedPointer<OffscreenQmlSurface> surface = _kept.take(url);
    if (!surface) {
        // not warm yet (a show before the warm-up got to it, or the radio's slot): made now, kept after; its slot tells
        // Panels it's ready itself
        return makeSurface(url, false);
    }
    if (surface == _warmLoaded) {
        _warmLoaded.reset();
    }
    if (surface == _warmDrawing) {
        _warmDrawing.reset();
    }
    _warmUnpaused.removeAll(surface);
    // A slot tells Panels it's ready as its QML is made, which for a warm one was while the screen was hidden (refused).
    // It's the screen's now: Panels takes it on the next turn, by when the Web entity's renderer holds this surface.
    if (Panels::isScreenSlotUrl(url)) {
        auto announce = [](QQuickItem* root) {
            DependencyManager::get<Panels>()->screenSlotReady(root->property("slot").toString(), root);
        };
        if (QQuickItem* root = surface->getRootItem()) {
            announce(root);
        } else {
            // still loading (handed over the moment it was made): once its root item is there
            auto once = std::make_shared<QMetaObject::Connection>();
            *once = QObject::connect(surface.data(), &hifi::qml::OffscreenSurface::rootItemCreated, this, [once, announce](QQuickItem* root) {
                QObject::disconnect(*once);
                announce(root);
            });
        }
    }
    return surface;
}

bool VrScreen::keepSurface(const QSharedPointer<OffscreenQmlSurface>& surface) {
    auto found = _surfaceUrls.find(surface.data());
    if (found == _surfaceUrls.end()) {
        return false;
    }
    const QString url = found.value();
    // out of the headset, a second one for the same address, or not on the main thread: deleted as any other
    if (!_keeping || _kept.contains(url) || QThread::currentThread() != thread()) {
        _surfaceUrls.erase(found);
        return false;
    }
    surface->pause();
    _kept.insert(url, surface);
    return true;
}

void VrScreen::startWarming() {
    connectOnce();
    _keeping = true;
    _warmAnnounce = true;
    _toWarm = { Middle, Left, Bar, Right };
    _warmBackToBack = true;
    _warmPages = true;
    _warmPrograms = true;
    _warmTimer.start(warmStartDelay());
}

void VrScreen::warmLater() {
    // staggered from here on; the timer may be running already
    _warmBackToBack = false;
    _warmAnnounce = true;
    if (_keeping && !_shown && !_warmTimer.isActive()) {
        _warmTimer.start(WARM_STEP_MS);
    }
}

bool VrScreen::warmMustWait() const {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    return !avatar->getParentID().isNull() || glm::length(avatar->getWorldVelocity()) > WARM_MOVING_SPEED;
}

void VrScreen::warmStep() {
    if (!_keeping || _shown) {
        return;
    }
    if (_warmDrawing) {
        _warmDrawing->pause();
        _warmDrawing.reset();
    }
    if (!_warmBackToBack && warmMustWait()) {
        _warmTimer.start(WARM_RETRY_MS);
        return;
    }
    const int step = _warmBackToBack ? 0 : WARM_STEP_MS;
    if (_warmLoaded) {
        // its render thread has started up by now, off the main thread: its first draw (the main thread waits for the
        // first sync only)
        qCDebug(interfaceapp) << "VR screen: warm-up: first draw";
        _warmLoaded->setMaxFps(_warmFps);
        _warmDrawing = _warmLoaded;
        _warmLoaded.reset();
        _warmTimer.start(step);
        return;
    }
    if (_warmPrograms) {
        // the Web entities' programs, compiled by the next frame on the GPU thread (the WarmWebBrowserPipelines job), so
        // the first show doesn't compile them (~7 ms of its frame on the Mac); nothing is drawn
        _warmPrograms = false;
        GeometryCache::warmWebBrowserPrograms();
    }
    const Arrangement places = arrangement();
    while (!_toWarm.isEmpty()) {
        const Piece piece = _toWarm.takeFirst();
        if (piece == Right && !DependencyManager::get<Panels>()->screenSlotSize(SLOT_RIGHT).isValid()) {
            continue;   // the radio's off: made if it's on at a show, kept after
        }
        const PieceSpec spec = pieceSpec(piece, places);
        if (_kept.contains(spec.url)) {
            continue;
        }
        qCDebug(interfaceapp) << "VR screen: warm-up: making" << spec.name << surfaceSize(spec)
                              << (_warmBackToBack ? "(at entry)" : "(staggered)");
        auto surface = makeSurface(spec.url, true);
        surface->resize(surfaceSize(spec));
        _kept.insert(spec.url, surface);
        if (_warmBackToBack) {
            // drawn as soon as its render thread is up; paused once they've all had time (the settle step)
            surface->setMaxFps(spec.fps);
            _warmUnpaused.append(surface);
        } else {
            surface->setMaxFps(0);   // no draw while its render thread starts up: the next step allows it
            _warmLoaded = surface;
            _warmFps = spec.fps;
        }
        _warmTimer.start(step);
        return;
    }
    // then the pages the first show will move in, one per step (editor-ui's: People, then the middle's front panel),
    // so the first show doesn't make them (~50-70 ms each). None before sign-in: Panels' restore brings them later
    if (_warmPages && DependencyManager::get<Panels>()->makeNextScreenPage()) {
        _warmTimer.start(step);
        return;
    }
    _warmPages = false;
    if (_warmAnnounce) {
        // the kept slots to Panels, which fills them with their pages on the next turn (screenSlotFilled): their first
        // sync with the pages happens now, before the settle step pauses them
        _warmAnnounce = false;
        auto panels = DependencyManager::get<Panels>();
        for (auto it = _kept.cbegin(); it != _kept.cend(); ++it) {
            QQuickItem* root = Panels::isScreenSlotUrl(it.key()) ? it.value()->getRootItem() : nullptr;
            if (root) {
                panels->screenSlotReady(root->property("slot").toString(), root);
                // drawing until the settle step, so the page moved in syncs now (a paused surface wouldn't until the show)
                it.value()->resume();
                if (!_warmUnpaused.contains(it.value())) {
                    _warmUnpaused.append(it.value());
                }
            }
        }
        startSettling();
        return;
    }
    if (!_warmUnpaused.isEmpty()) {
        if (!_warmSettling) {
            startSettling();
            return;
        }
        if (--_warmSettleTicks > 0) {
            if (_warmSettleTicks > 1) {
                takeWarmPictures();
            }
            _warmTimer.start(WARM_SETTLE_TICK_MS);
            return;
        }
        for (const auto& surface : _warmUnpaused) {
            if (surface && _kept.values().contains(surface)) {
                surface->pause();
            }
        }
        _warmUnpaused.clear();
    }
    _warmSettling = false;
    qCDebug(interfaceapp) << "VR screen: surfaces warm:" << _kept.size();
}

void VrScreen::slotFilled(const QString& slot) {
    if (_shown || !_keeping) {
        return;
    }
    const QString url = slot == "left" ? SLOT_LEFT_URL : slot == "middle" ? SLOT_MIDDLE_URL : slot == SLOT_RIGHT ? SLOT_RIGHT_URL : QString();
    auto surface = _kept.value(url);
    if (!surface) {
        return;
    }
    // a page moved into a hidden slot: drawn once now, so its first sync there isn't at the show, then paused again
    surface->resume();
    if (!_warmUnpaused.contains(surface)) {
        _warmUnpaused.append(surface);
    }
    startSettling();
}

void VrScreen::startSettling() {
    _warmSettling = true;
    _warmSettleTicks = WARM_SETTLE_TICKS;
    takeWarmPictures();
    _warmTimer.start(WARM_SETTLE_TICK_MS);
}

void VrScreen::takeWarmPictures() {
    // the pictures the drawing kept surfaces made, which nothing shows while the screen is hidden: back to the texture
    // cache, so they draw again (OffscreenSurface::getDiscardLambda is the Web entity renderer's own way to give one back)
    static const auto giveBack = OffscreenQmlSurface::getDiscardLambda();
    for (const auto& surface : _warmUnpaused) {
        OffscreenQmlSurface::TextureAndFence picture;
        if (surface && surface->fetchTexture(picture)) {
            giveBack(picture.first, picture.second);
        }
    }
}

void VrScreen::stopKeeping() {
    // the pages kept in the slots go home before their surfaces go (the headset off, or quitting)
    if (_keeping) {
        if (auto panels = DependencyManager::get<Panels>()) {
            panels->releaseScreenSlots();
        }
    }
    _keeping = false;
    _warmAnnounce = false;
    _warmTimer.stop();
    _toWarm.clear();
    _warmLoaded.reset();
    _warmDrawing.reset();
    _warmUnpaused.clear();
    _warmSettling = false;
    _warmPages = false;
    for (auto it = _kept.cbegin(); it != _kept.cend(); ++it) {
        _surfaceUrls.remove(it.value().data());
    }
    _kept.clear();   // their deleter deletes them on a later turn
}

void VrScreen::deletePiece(Piece piece) {
    if (_pieces[piece].isNull()) {
        return;
    }
    // a panel pointed at goes (the radio turned off under the laser): its hovers go with it, and no leave will come
    for (auto it = _stickHovers.begin(); it != _stickHovers.end();) {
        it = it->second == piece ? _stickHovers.erase(it) : std::next(it);
    }
    setStickScroll(_shown && !_stickHovers.isEmpty());
    const QUuid id = _pieces[piece];
    _pieces[piece] = QUuid();
    render::entities::WebEntityRenderer::setAppSurface(id, false);
    DependencyManager::get<EntityScriptingInterface>()->deleteEntity(id);
}

void VrScreen::movePieces(bool screen, bool keys) {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const glm::mat4 sensorToWorld = avatar->getSensorToWorldMatrix();
    const glm::quat sensorToWorldRotation = glmExtractRotation(sensorToWorld);
    const Arrangement places = arrangement();
    auto entities = DependencyManager::get<EntityScriptingInterface>();
    for (int piece = 0; piece < PIECE_COUNT; ++piece) {
        if (_pieces[piece].isNull() || !(piece == Keys ? keys : screen)) {
            continue;
        }
        const Pose pose = placedPiece(places, (Piece)piece);
        EntityItemProperties properties;
        properties.setPosition(transformPoint(sensorToWorld, pose.position));
        properties.setRotation(sensorToWorldRotation * pose.rotation);
        entities->editEntity(_pieces[piece], properties);
    }
}

glm::vec3 VrScreen::headNow() const {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    return qApp->isHMDMode() ? avatar->getHMDSensorPosition()
        : transformPoint(glm::inverse(avatar->getSensorToWorldMatrix()), qApp->getCamera().getPosition());
}

void VrScreen::updateHead() {
    _head = headNow();
}

void VrScreen::slotSizeChanged(const QString& slot) {
    if (slot != SLOT_RIGHT) {
        return;
    }
    if (!_shown) {
        // the radio turned on while the screen's hidden: its slot's surface is made ahead too, staggered
        if (_keeping && DependencyManager::get<Panels>()->screenSlotSize(SLOT_RIGHT).isValid() && !_kept.contains(SLOT_RIGHT_URL) &&
            !_toWarm.contains(Right)) {
            _toWarm.append(Right);
            warmLater();
        }
        return;
    }
    if (_dialogOnly) {
        return;
    }
    // the radio on or off: the right slot's entity comes and goes, and nothing else moves. By the time it's off, its
    // page has gone back to its dock (Panels' close path)
    if (DependencyManager::get<Panels>()->screenSlotSize(SLOT_RIGHT).isValid()) {
        makePiece(Right, arrangement());
    } else {
        _changing = true;
        deletePiece(Right);
        _changing = false;
    }
}

void VrScreen::entityDeleted(const EntityItemID& id) {
    if (_changing || !_shown) {
        return;
    }
    bool ours = false;
    for (const QUuid& piece : _pieces) {
        ours = ours || piece == id;
    }
    if (!ours) {
        return;
    }
    // someone else's delete (the whole entity tree cleared): the pages out at once, then the screen again where it was
    qCDebug(interfaceapp) << "VR screen: a piece was deleted from outside; bringing the screen back";
    const float yaw = _yaw, pitch = _pitch;
    const glm::vec3 head = _head;
    hide();
    QTimer::singleShot(REMAKE_DELAY_MS, this, [this, yaw, pitch, head] {
        if (_shown) {
            return;
        }
        show();
        _yaw = yaw;
        _pitch = pitch;
        _head = head;
        movePieces();
        tellState();
    });
}

void VrScreen::displayChanged() {
    const bool headset = qApp->isHMDMode();
    if (_wasHeadset && !headset) {
        hide();
        stopKeeping();
    }
    _wasHeadset = headset;
    if (!_keeping && isOn()) {
        startWarming();
    }
}

void VrScreen::barHovered(const EntityItemID& id, bool hovered) {
    if (!_shown || id != EntityItemID(_pieces[Bar])) {
        return;
    }
    for (auto it = _surfaceUrls.cbegin(); it != _surfaceUrls.cend(); ++it) {
        QQuickItem* root = it.value() == GRAB_BAR_URL ? it.key()->getRootItem() : nullptr;
        if (root && root->property("hovered").toBool() != hovered) {
            root->setProperty("hovered", hovered);
        }
    }
}

void VrScreen::mousePressed(const EntityItemID& id, const PointerEvent& event) {
    if (!_shown || event.getButton() != PointerEvent::PrimaryButton) {
        return;
    }
    if (!_dragging && id == EntityItemID(_pieces[Bar])) {
        beginDrag();
        return;
    }
    if (!_pieces[Keys].isNull() && id == EntityItemID(_pieces[Keys])) {
        // a press on the keyboard, felt in the hand that pressed it (mary's short buzz; the click sound comes later)
        auto pointers = DependencyManager::get<PointerManager>();
        const bool right = pointers->isRightHand(event.getID());
        if (right || pointers->isLeftHand(event.getID())) {
            DependencyManager::get<UserInputMapper>()->triggerHapticPulse(KEY_PULSE_STRENGTH, KEY_PULSE_MS,
                                                                          right ? controller::Hand::RIGHT : controller::Hand::LEFT);
        }
        return;
    }
    // a press on a page, one at a time (the other hand's press while one is held is the page's alone). The page has had
    // it already (its own handler is connected first), so its holder, if any, is known
    if (_pressPiece >= 0) {
        return;
    }
    for (Piece piece : { Left, Middle, Right }) {
        if (_pieces[piece].isNull() || id != EntityItemID(_pieces[piece])) {
            continue;
        }
        QQuickWindow* window = pageWindow(piece);
        if (!window) {
            return;
        }
        _pressPiece = piece;
        _pressPointer = event.getID();
        _pressWindow = window;
        // the page's own pixels, as its Web entity sends the laser's spot to it
        _pressPixelsPerMetre = METRES_TO_INCHES * (float)(uint16_t)pieceSpec(piece, arrangement()).dpi;
        _pressStart = QPointF(event.getPos2D().x * _pressPixelsPerMetre, event.getPos2D().y * _pressPixelsPerMetre);
        _pressLastY = (float)_pressStart.y();
        _pressScrolling = false;
        _pressTheirs = false;
        // while the keyboard is up, a press on a panel may choose a box to type in (or another): its page is told
        if (!_pieces[Keys].isNull()) {
            tellKeysLater();
        }
        return;
    }
}

namespace {
// Whether an item keeps a press for itself (a slider being dragged, text being selected, a list flicking). A Qt Quick
// Controls ScrollView's own list doesn't count: it takes the press from the row under it, but the ScrollView swallows a
// mouse's moves on their way to it (qquickscrollview.cpp childMouseEventFilter: only touch drags it), so it never moves,
// and every panel page is one (panel/Page.qml). Those pages scroll by the wheel here (editor-ui's read of Qt 6.11 and an
// offscreen test, 11-26: a 150 px drag from a row scrolled a plain Flickable 979 px and the ScrollView 0)
bool keepsPress(QQuickItem* item) {
    if (!item->keepMouseGrab()) {
        return false;
    }
    QQuickItem* parent = item->parentItem();
    const bool scrollViewsList = parent && parent->inherits("QQuickScrollView") &&
        qvariant_cast<QQuickItem*>(parent->property("contentItem")) == item;
    return !scrollViewsList;
}
}

void VrScreen::mouseMoved(const EntityItemID& id, const PointerEvent& event) {
    if (_pressPiece < 0 || _pressTheirs || event.getID() != _pressPointer || id != EntityItemID(_pieces[_pressPiece]) ||
        !(event.getButtons() & PointerEvent::PrimaryButton)) {
        return;
    }
    QQuickWindow* window = qobject_cast<QQuickWindow*>(_pressWindow.data());
    if (!window) {
        endPress();
        return;
    }
    const QPointF at(event.getPos2D().x * _pressPixelsPerMetre, event.getPos2D().y * _pressPixelsPerMetre);
    if (!_pressScrolling) {
        // never a press its holder keeps (a slider being dragged, text being selected), or a list it sits in keeps (a
        // list flicking by itself): it stays theirs until the release, whatever the laser does. A list marks itself on
        // the move that first passes the drag distance, the same move as ours, and takes the press from the item under
        // the laser only on the next (editor-ui's read of Qt 6.11's qquickflickable.cpp drag() and filterPointerEvent)
        QQuickItem* holder = qobject_cast<QQuickItem*>(pressHolder(window));
        for (QQuickItem* item = holder; item; item = item->parentItem()) {
            if (keepsPress(item)) {
                _pressTheirs = true;
                return;
            }
        }
        const QPointF moved = at - _pressStart;
        if (!isScrollDrag((float)moved.x(), (float)moved.y())) {
            return;
        }
        // a scroll: whatever the press began on lets it go (cancelled, not clicked), and the page scrolls from here
        if (holder) {
            holder->ungrabMouse();
        }
        _pressScrolling = true;
        _pressLastY = (float)_pressStart.y();
        sendScroll(window, at, 0, Qt::ScrollBegin);
    }
    // the page follows the laser: down the panel, the page comes down with it
    const int pixels = (int)std::round((float)at.y() - _pressLastY);
    if (pixels != 0) {
        _pressLastY += (float)pixels;
        sendScroll(window, at, pixels, Qt::ScrollUpdate);
    }
    _pressAt = at;
}

void VrScreen::mouseReleased(const EntityItemID& id, const PointerEvent& event) {
    if (event.getButton() != PointerEvent::PrimaryButton) {
        return;
    }
    if (_pressPiece >= 0 && event.getID() == _pressPointer) {
        endPress();
    }
    if (_dragging && !_dragByGrip && id == EntityItemID(_pieces[Bar])) {
        endDrag();
    }
}

void VrScreen::endPress() {
    QQuickWindow* window = qobject_cast<QQuickWindow*>(_pressWindow.data());
    if (_pressScrolling && window) {
        sendScroll(window, _pressAt, 0, Qt::ScrollEnd);
    }
    _pressPiece = -1;
    _pressWindow = nullptr;
    _pressScrolling = false;
    _pressTheirs = false;
}

void VrScreen::sendScroll(QQuickWindow* window, const QPointF& at, int pixels, Qt::ScrollPhase phase) {
    const QPoint delta(0, pixels);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // as the page's own mouse, never the real one (whose last position it would move)
    OffscreenQmlSurface* surface = surfaceOf(window);
    if (!surface) {
        return;
    }
    QWheelEvent wheel(at, at, delta, delta, Qt::NoButton, Qt::NoModifier, phase, false, Qt::MouseEventNotSynthesized,
                      surface->mouseDevice());
#else
    QWheelEvent wheel(at, at, delta, delta, Qt::NoButton, Qt::NoModifier, phase, false);
#endif
    QCoreApplication::sendEvent(window, &wheel);
}

OffscreenQmlSurface* VrScreen::surfaceOf(QQuickWindow* window) const {
    for (auto it = _surfaceUrls.cbegin(); it != _surfaceUrls.cend(); ++it) {
        if (it.key()->getWindow() == window) {
            return it.key();
        }
    }
    return nullptr;
}

QQuickWindow* VrScreen::pageWindow(Piece piece) const {
    auto renderer = qApp->getEntities();
    if (_pieces[piece].isNull() || !renderer) {
        return nullptr;
    }
    auto web = std::dynamic_pointer_cast<render::entities::WebEntityRenderer>(
        renderer->renderableForEntityId(EntityItemID(_pieces[piece])));
    return web ? qobject_cast<QQuickWindow*>(web->getEventHandler()) : nullptr;
}

namespace {
const float STICK_LONGEST_TICK_MS = 100.0f;   // a later tick counts as this (a stall doesn't jump the page)
}

bool VrScreen::dominantRightHand() const {
    return DependencyManager::get<AvatarManager>()->getMyAvatar()->getDominantHand() != QStringLiteral("left");
}

void VrScreen::stickHover(const EntityItemID& id, const PointerEvent& event, bool entered) {
    int piece = -1;
    for (Piece slot : { Left, Middle, Right }) {
        if (!_pieces[slot].isNull() && id == EntityItemID(_pieces[slot])) {
            piece = slot;
        }
    }
    if (piece < 0) {
        return;
    }
    const QPair<uint32_t, int> hover(event.getID(), piece);
    if (entered) {
        // a pointer of the dominant hand (its pick's hand, as the pointer was made: nothing a script sets later)
        auto pointers = DependencyManager::get<PointerManager>();
        const bool ofDominantHand = dominantRightHand() ? pointers->isRightHand(event.getID()) : pointers->isLeftHand(event.getID());
        if (!ofDominantHand) {
            return;
        }
        _stickHovers.insert(hover);
    } else {
        _stickHovers.remove(hover);
    }
    setStickScroll(_shown && !_stickHovers.isEmpty());
}

int VrScreen::seatState() const {
    // sat on a seat (a chair's script, MyAvatar.beginSit), riding a vehicle (vehicles.js parents the avatar to it) or
    // driving one (it turns off the avatar's own walking): any change of these turns the stick scroll off
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    return (avatar->isSeated() ? 1 : 0) | (!avatar->getParentID().isNull() ? 2 : 0) |
        (avatar->isDriveKeyDisabled(MyAvatar::TRANSLATE_Z) ? 4 : 0);
}

void VrScreen::setStickScroll(bool on) {
    if (on == _stickOn) {
        return;   // one enable per on: a second would add the route twice (scripting's MUST 1)
    }
    auto mapper = DependencyManager::get<UserInputMapper>();
    if (!on) {
        mapper->disableMapping(_stickMapping);
        _stickOn = false;
        _stickTimer.stop();
        _stick->ticking = false;
        endStickScroll();
        return;
    }
    // The dominant hand's up-and-down stick: RY for the right-handed (their walking is the left stick), LY for the
    // left-handed (their walking is the right stick, standard.json's LeftHandDominant RY to TranslateZ). The mapping is
    // enabled last, so its route joins the FRONT of the mapper's standard routes (_standardRoutes: enableMapping) and
    // reads the stick before standard.json's routes do. It takes it (no peek): in an update where it's on, standard.json's
    // routes FROM that stick get nothing (Standard.RY's to Actions.Up, standard.json :45-57; LY's, :102-114, for the
    // left-handed), and every other route reads what it read before. A conditional reading the stick still sees it (they
    // peek: EndpointConditional.h :20; StandardEndpoint keeps its value, StandardEndpoint.h :38-40), so the walk's
    // "when !Standard.RY" (:4-6) pauses walking while it's pushed, as before. The walking stick is never read. No vehicle
    // input rides either stick (physics, 11-26: vehicles.js reads keyboard keys only). A world's own mapping on that stick,
    // enabled before the pointing began, hears nothing while you point: to it the stick is at rest (security: LOW, and
    // HMD.tabletShown already says the screen is up)
    const bool rightHand = dominantRightHand();
    if (!_stickMapping || _stickRightHand != rightHand) {
        auto source = mapper->endpointFor(UserInputMapper::makeStandardInput(rightHand ? controller::RY : controller::LY));
        if (!source) {
            return;   // no standard controller yet: nothing to read
        }
        auto stick = _stick;
        QPointer<VrScreen> screen(this);
        auto route = std::make_shared<controller::Route>();
        route->source = source;
        // It runs inside the mapper's update, on the main thread, with the mapper's lock held: it stores the value, and
        // once a push begins, queues the tick's start for after the update (it waits on nothing and takes no lock). The
        // value is read and used only by the tick, on the main thread, outside the mapper's lock (physics' MUST 2)
        route->destination = std::make_shared<controller::LambdaEndpoint>([] { return 0.0f; }, [stick, screen](float value) {
            stick->value = value;
            if (std::fabs(value) > STICK_DEAD_ZONE && screen && !stick->ticking.exchange(true)) {
                QMetaObject::invokeMethod(screen.data(), [screen] {
                    if (screen) {
                        screen->startStickTick();
                    }
                }, Qt::QueuedConnection);
            }
        });
        // made here, not by newMapping(): in no by-name list, so no script can switch it, and no world's going removes it
        _stickMapping = std::make_shared<controller::Mapping>("darkride.vrScreen.stickScroll");
        _stickMapping->routes.push_back(route);
        _stickRightHand = rightHand;
    }
    _stick->value = 0.0f;
    _stick->ticking = false;
    _stickSeat = seatState();
    mapper->enableMapping(_stickMapping);
    _stickOn = true;
}

void VrScreen::startStickTick() {
    if (!_stickOn) {
        _stick->ticking = false;
        return;
    }
    _stickRemainder = 0.0f;
    _stickClock.start();
    _stickTimer.start();
    stickTick();
}

void VrScreen::stickTick() {
    // The backstop, at each tick while the stick is pushed: off on any end a leave didn't tell (physics' line: a mapping
    // left on would take a rider's stick). At rest it reads a stick at rest, which nothing else would have heard either;
    // the first push after such an end is taken for one update, then the stick is free again (the headset row). Nothing
    // here takes the mapper's lock but the disable, once
    auto pointers = DependencyManager::get<PointerManager>();
    for (auto it = _stickHovers.begin(); it != _stickHovers.end();) {
        const bool gone = _pieces[it->second].isNull() || !pointers->isPointerEnabled(it->first);
        it = gone ? _stickHovers.erase(it) : std::next(it);
    }
    if (!_shown || _stickHovers.isEmpty() || dominantRightHand() != _stickRightHand || seatState() != _stickSeat) {
        _stickHovers.clear();
        setStickScroll(false);
        return;
    }
    const float tickMs = std::fmin((float)_stickClock.restart(), STICK_LONGEST_TICK_MS);
    const float speed = stickScrollSpeed(_stick->value);
    if (speed == 0.0f) {
        // back at rest: the tick stops until the next push
        endStickScroll();
        _stickTimer.stop();
        _stick->ticking = false;
        return;
    }
    // the panel under the dominant hand's laser now, at the laser's spot (never the bar or the keyboard)
    glm::vec2 spot;
    const int piece = pointedSpot(_stickRightHand, spot);
    QQuickWindow* window = piece == Left || piece == Middle || piece == Right ? pageWindow((Piece)piece) : nullptr;
    if (!window) {
        endStickScroll();
        return;
    }
    if (_stickWindow && _stickWindow != window) {
        endStickScroll();   // on to another panel: that one's scroll begins afresh
    }
    _stickRemainder += speed * tickMs / 1000.0f;
    const int pixels = (int)_stickRemainder;
    _stickRemainder -= (float)pixels;
    _stickAt = QPointF((spot.x + 0.5f) * window->width(), (0.5f - spot.y) * window->height());
    if (!_stickWindow) {
        _stickWindow = window;
        sendScroll(window, _stickAt, 0, Qt::ScrollBegin);
    }
    if (pixels != 0) {
        sendScroll(window, _stickAt, pixels, Qt::ScrollUpdate);
    }
}

void VrScreen::endStickScroll() {
    QQuickWindow* window = qobject_cast<QQuickWindow*>(_stickWindow.data());
    if (window) {
        sendScroll(window, _stickAt, 0, Qt::ScrollEnd);
    }
    _stickWindow = nullptr;
    _stickRemainder = 0.0f;
}

QObject* VrScreen::pressHolder(QQuickWindow* window) const {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    OffscreenQmlSurface* surface = surfaceOf(window);
    return surface ? _pressHolders.value(surface->mouseDevice()).data() : nullptr;
#else
    return window->mouseGrabberItem();
#endif
}

void VrScreen::gripChanged(int input, float value) {
    const int hand = input == _gripInputs[0] ? 0 : input == _gripInputs[1] ? 1 : -1;
    if (hand < 0) {
        return;
    }
    const bool rightHand = hand == 1;
    if (!_gripHeld[hand] && value > GRIP_ON_VALUE) {
        _gripHeld[hand] = true;
        if (!_shown || _dragging) {
            return;
        }
        // the hand whose laser is on any panel or the bar, unless the squeeze is picking something up (once a squeeze, a
        // line for the Quest's logs). On the keyboard it moves the keyboard alone
        const int piece = pointedPiece(rightHand);
        const bool pickUp = piece >= 0 && nearGrabbable(rightHand);
        qCDebug(interfaceapp) << "VR screen: the" << (rightHand ? "right" : "left") << "grip," <<
            (piece < 0 ? "its laser off the screen" : pickUp ? "next to something to pick up" : "on the screen");
        if (piece >= 0 && !pickUp) {
            startDrag(rightHand, true, piece == Keys);
        }
    } else if (_gripHeld[hand] && value < GRIP_OFF_VALUE) {
        _gripHeld[hand] = false;
        if (_dragging && _dragByGrip && _dragRightHand == rightHand) {
            endDrag();
        }
    }
}

int VrScreen::pointedPiece(bool rightHand) const {
    glm::vec2 spot;
    return pointedSpot(rightHand, spot);
}

int VrScreen::pointedSpot(bool rightHand, glm::vec2& spot) const {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const controller::Pose hand = avatar->getControllerPoseInSensorFrame(
        rightHand ? controller::Action::RIGHT_HAND : controller::Action::LEFT_HAND);
    if (!hand.isValid()) {
        return -1;
    }
    // a hand's laser runs along its pose's up axis
    const glm::vec3 direction = hand.getRotation() * Vectors::UP;
    const Arrangement places = arrangement();
    std::array<Pose, PIECE_COUNT> poses;
    std::array<bool, PIECE_COUNT> there;
    for (int piece = 0; piece < PIECE_COUNT; ++piece) {
        there[piece] = !_pieces[piece].isNull();
        poses[piece] = placedPiece(places, (Piece)piece);
    }
    vrscreen::RayHit hit;   // (the physics library has a RayHit of its own)
    const int piece = pointedAmong(poses.data(), there.data(), PIECE_COUNT, hand.getTranslation(), direction, POINT_MARGIN, hit);
    if (piece >= 0) {
        spot = hit.spot;
    }
    return piece;
}

bool VrScreen::nearGrabbable(bool rightHand) const {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const controller::Pose hand = avatar->getControllerPoseInSensorFrame(
        rightHand ? controller::Action::RIGHT_HAND : controller::Action::LEFT_HAND);
    auto renderer = qApp->getEntities();
    EntityTreePointer tree = renderer ? renderer->getTree() : nullptr;
    if (!hand.isValid() || !tree) {
        return false;
    }
    const float scale = avatar->getSensorToWorldScale();
    const glm::vec3 grabPoint = transformPoint(avatar->getSensorToWorldMatrix(), hand.getTranslation());
    const float reach = NEAR_GRAB_DISTANCE * scale;
    const float radius = NEAR_GRAB_RADIUS * scale;
    const PickFilter filter(PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
        PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES));
    bool found = false;
    // once, at the squeeze: what's within a hand's reach, as the near grab sees it (entityIsGrabbable)
    tree->withReadLock([&] {
        QVector<QUuid> ids;
        tree->evalEntitiesInSphere(grabPoint, reach, filter, ids);
        for (const QUuid& id : ids) {
            const EntityItemPointer entity = tree->findEntityByID(id);
            if (!entity) {
                continue;
            }
            const EntityTypes::EntityType type = entity->getType();
            const bool grabbable = (entity->getGrabProperties().getGrabbable() && !entity->getLocked() &&
                type != EntityTypes::Unknown && type != EntityTypes::Light && type != EntityTypes::PolyLine &&
                type != EntityTypes::Zone) || entity->getCloneable();
            if (!grabbable || glm::distance(grabPoint, entity->getWorldPosition()) > radius) {
                continue;
            }
            bool success = false;
            const AABox box = entity->getAABox(success);
            if (success && glm::distance(grabPoint, glm::clamp(grabPoint, box.getMinimumPoint(), box.getMaximumPoint())) <= reach) {
                found = true;
                return;
            }
        }
    });
    return found;
}

float VrScreen::handPush(const controller::Pose& hand, float yaw, float pitch) const {
    // how far the hand is out from the head, toward the moved piece
    return glm::dot(hand.getTranslation() - headNow(), directionOf(yaw, pitch));
}

void VrScreen::beginDrag() {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const controller::Pose left = avatar->getControllerPoseInSensorFrame(controller::Action::LEFT_HAND);
    const controller::Pose right = avatar->getControllerPoseInSensorFrame(controller::Action::RIGHT_HAND);
    if (!left.isValid() && !right.isValid()) {
        return;
    }
    // the hand whose laser is nearest the bar (a hand's laser runs along its pose's up axis)
    const glm::vec3 bar = placedPiece(arrangement(), Bar).position;
    auto missBy = [&](const controller::Pose& hand) {
        const glm::vec3 direction = hand.getRotation() * Vectors::UP;
        const glm::vec3 toBar = bar - hand.getTranslation();
        return glm::length(toBar - direction * glm::dot(toBar, direction));
    };
    startDrag(right.isValid() && (!left.isValid() || missBy(right) <= missBy(left)), false, false);
}

void VrScreen::startDrag(bool rightHand, bool byGrip, bool keys) {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const controller::Pose hand = avatar->getControllerPoseInSensorFrame(
        rightHand ? controller::Action::RIGHT_HAND : controller::Action::LEFT_HAND);
    if (!hand.isValid()) {
        return;
    }
    const glm::vec3 direction = hand.getRotation() * Vectors::UP;
    // the screen's place, or the keyboard's alone
    const float yaw = keys ? _keysYaw : _yaw;
    const float pitch = keys ? _keysPitch : _pitch;
    const float distance = keys ? _keysDistance : _distance;
    _dragRightHand = rightHand;
    _dragByGrip = byGrip;
    _dragKeys = keys;
    _dragStartHandYaw = yawOf(direction);
    _dragStartHandPitch = pitchOf(direction);
    _dragStartHandPush = handPush(hand, yaw, pitch);
    _dragStartYaw = yaw;
    _dragStartPitch = pitch;
    _dragStartDistance = distance;
    _dragWantedYaw = yaw;
    _dragWantedPitch = pitch;
    _dragWantedDistance = distance;
    // the pieces are where they are (shown, or last moved, there)
    _sentYaw = yaw;
    _sentPitch = pitch;
    _sentDistance = distance;
    _dragging = true;
    _dragClock.start();
    _dragTimer.start();
    qCDebug(interfaceapp) << "VR screen: moving" << (keys ? "the keyboard" : "the screen") << "by the" << (rightHand ? "right" : "left")
                          << (byGrip ? "grip" : "bar");
}

void VrScreen::dragTick() {
    auto avatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    const controller::Pose hand = avatar->getControllerPoseInSensorFrame(
        _dragRightHand ? controller::Action::RIGHT_HAND : controller::Action::LEFT_HAND);
    if (!hand.isValid()) {
        endDrag();
        return;
    }
    // it follows the hand's laser around the head, and the hand's push away or pull in past a small dead zone, within
    // its bounds, eased
    const glm::vec3 direction = hand.getRotation() * Vectors::UP;
    float& yaw = _dragKeys ? _keysYaw : _yaw;
    float& pitch = _dragKeys ? _keysPitch : _pitch;
    float& distance = _dragKeys ? _keysDistance : _distance;
    _dragWantedYaw = _dragStartYaw + yawDifference(yawOf(direction), _dragStartHandYaw);
    _dragWantedPitch = glm::clamp(_dragStartPitch + pitchOf(direction) - _dragStartHandPitch, MIN_PITCH_DEGREES, MAX_PITCH_DEGREES);
    const float push = handPush(hand, yaw, pitch) - _dragStartHandPush;
    const float steadyPush = std::fabs(push) <= DRAG_DEPTH_DEAD_ZONE ? 0.0f : push - std::copysign(DRAG_DEPTH_DEAD_ZONE, push);
    _dragWantedDistance = pushedDistance(_dragStartDistance, steadyPush);
    const float tickMs = std::fmin((float)_dragClock.restart(), DRAG_EASE_LONGEST_TICK_MS);
    const float ease = 1.0f - std::exp(-tickMs / DRAG_EASE_MS);
    yaw += ease * yawDifference(_dragWantedYaw, yaw);
    pitch += ease * (_dragWantedPitch - pitch);
    distance += ease * (_dragWantedDistance - distance);
    // a still hand: nothing to send (each send is an entity edit per piece on the main thread, about 90 a second while
    // held; the pieces ride the play space as they are, parented to it). Let go, endDrag sends the last place. Only the
    // moved pieces are sent: the screen's four, or the keyboard alone
    if (movedSinceSent(yaw, pitch, distance, _sentYaw, _sentPitch, _sentDistance)) {
        _sentYaw = yaw;
        _sentPitch = pitch;
        _sentDistance = distance;
        movePieces(!_dragKeys, _dragKeys);
    }
}

void VrScreen::endDrag() {
    if (!_dragging) {
        return;
    }
    _dragging = false;
    _dragByGrip = false;
    _dragTimer.stop();
    const bool keys = _dragKeys;
    _dragKeys = false;
    // let go: where the hand last wanted it (the ease's last few centimetres at most; for Caity's headset look, the other
    // choice is to leave it where it has eased to: drop these three lines)
    (keys ? _keysYaw : _yaw) = _dragWantedYaw;
    (keys ? _keysPitch : _pitch) = _dragWantedPitch;
    (keys ? _keysDistance : _distance) = _dragWantedDistance;
    if (keys) {
        // the keyboard alone turns to face you where you are now, and stays; the screen doesn't move
        _keysHead = headNow();
        movePieces(false, true);
        tellCovered();
        qCDebug(interfaceapp) << "VR screen: keyboard put down, yaw" << _keysYaw << "pitch" << _keysPitch << "distance" << _keysDistance;
        return;
    }
    // it turns to face you where you are now, and stays (the keyboard, around its own head, stays where it is)
    updateHead();
    movePieces(true, false);
    tellState();
    tellCovered();
    qCDebug(interfaceapp) << "VR screen: put down, yaw" << _yaw << "pitch" << _pitch << "distance" << _distance;
}

void VrScreen::tellState() {
    DependencyManager::get<Panels>()->setScreenState(isParked(_pitch) ? "parked" : "down");
}

bool VrScreen::showKeys(bool raised) {
    // up for a world's dialog alone, the 3D keyboard does it, as before the panel (the middle slot is all there is);
    // and if the panel's page ever failed to load
    if (!_shown || _dialogOnly || _keysFailed) {
        return false;
    }
    auto keyboard = DependencyManager::get<Keyboard>();
    if (raised) {
        if (!_keysPlaced) {
            // its first raise in this show: under the screen and nearer, facing the same head
            _keysHead = _head;
            _keysYaw = _yaw;
            _keysPitch = glm::clamp(_pitch - KEYS_BELOW_DEGREES, MIN_PITCH_DEGREES, MAX_PITCH_DEGREES);
            _keysDistance = MIN_DISTANCE;
            _keysPlaced = true;
        }
        if (_pieces[Keys].isNull()) {
            makePiece(Keys, arrangement());
            keyboard->setPanelEntity(_pieces[Keys]);
            _keysResetPending = true;
            if (!keysRoot()) {
                _keysLoadTimer.start();   // its first raise: the page is made now
            }
            qCDebug(interfaceapp) << "VR screen: keyboard up, yaw" << _keysYaw << "pitch" << _keysPitch << "distance" << _keysDistance;
        }
        // where the typing goes now (a raise for another box while it's up, too), and what it hides
        tellKeysLater();
        tellCovered();
    } else if (!_pieces[Keys].isNull()) {
        if (_dragging && _dragKeys) {
            endDrag();
        }
        _keysLoadTimer.stop();
        keyboard->setPanelEntity(QUuid());
        _changing = true;
        deletePiece(Keys);
        _changing = false;
        tellCovered();
        // put away by anything (Done, a world's page, the app): no slot still says it's up, so the next box pressed in
        // one raises it again. Each slot's change asks the Keyboard to lower once more, which finds the piece gone
        ScreenSlotHook::lowerAll();
        qCDebug(interfaceapp) << "VR screen: keyboard down";
    }
    return true;
}

void VrScreen::keysDidntLoad() {
    if (!_shown || _pieces[Keys].isNull() || keysRoot()) {
        return;
    }
    // Its page never came (ScreenKeys.qml failed to load: the log above says why). The visitor still types: the 3D
    // keyboard comes up in its place, now and for the rest of the session
    qCWarning(interfaceapp) << "VR screen: the keyboard panel's page didn't load; the 3D keyboard is used instead";
    _keysFailed = true;
    auto keyboard = DependencyManager::get<Keyboard>();
    keyboard->setPanelEntity(QUuid());
    _changing = true;
    deletePiece(Keys);
    _changing = false;
    keyboard->setRaised(true);   // the panel no longer takes it (_keysFailed): the 3D keyboard's own raise
}

void VrScreen::tellKeysLater() {
    if (_keysTellPending) {
        return;
    }
    _keysTellPending = true;
    QMetaObject::invokeMethod(this, [this] {
        _keysTellPending = false;
        tellKeys();
    }, Qt::QueuedConnection);
}

QQuickItem* VrScreen::keysRoot() const {
    // the pool holds one keyboard surface at most (keepSurface keeps no second one for the same address)
    for (auto it = _surfaceUrls.cbegin(); it != _surfaceUrls.cend(); ++it) {
        if (it.value() == KEYS_URL) {
            return it.key()->getRootItem();
        }
    }
    return nullptr;
}

VrScreen::KeysLine VrScreen::describeKeys(const KeyboardFocus::TypingTarget& target) const {
    KeysLine line;
    QQuickItem* field = target.field.data();
    if (!field) {
        return line;   // "Choose a box to type in"
    }
    line.hasBox = true;
    // the field's hints say its kind, for our panels and web pages alike (Qt's password echo and QtWebEngine's <input>
    // types set them): hidden text, numbers only, several lines. A password whenever anything says so (the safe side:
    // no words offered, none kept)
    const int hints = field->inputMethodQuery(Qt::ImHints).toInt();
    line.password = (hints & Qt::ImhHiddenText) != 0;
    line.numbers = (hints & (Qt::ImhDigitsOnly | Qt::ImhFormattedNumbersOnly | Qt::ImhDialableCharactersOnly)) != 0;
    line.multiLine = (hints & Qt::ImhMultiLine) != 0;

    if (target.entity.isNull()) {
        // A field of the app's overlay. In a headset Darkride's own panels are the screen's slots, so an overlay field
        // is never said as ours: inside a dialog a world opened (the world mark WorldDialogs puts on it, a string) or a
        // window showing a page a world's script opened (its showsWorldPage(), as Desktop.qml asks), the world's words;
        // otherwise a script's page (a script's own window in the overlay)
        for (QQuickItem* item = field; item; item = item->parentItem()) {
            const QVariant mark = item->property("world");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            const bool isString = mark.typeId() == QMetaType::QString;
#else
            const bool isString = mark.userType() == QMetaType::QString;
#endif
            if (isString && !mark.toString().isEmpty()) {
                line.worldDialog = true;
                return line;
            }
            if (item->metaObject()->indexOfMethod("showsWorldPage()") >= 0) {
                QVariant showsWorld;
                if (QMetaObject::invokeMethod(item, "showsWorldPage", Q_RETURN_ARG(QVariant, showsWorld)) &&
                    showsWorld.toBool()) {
                    return line;   // "Typing in a page in this world"
                }
            }
        }
        line.scriptPage = true;   // "Typing in a script's page"
        return line;
    }

    // one of the screen's own panels: the slot holds what its text box said as it took the keyboard
    // (OffscreenQmlSurface::setKeyboardRaised: passwordField, punctuationMode) and what page is in front
    QQuickItem* slot = nullptr;
    for (Piece piece : { Left, Middle, Right }) {
        QQuickWindow* window = !_pieces[piece].isNull() && target.entity == _pieces[piece] ? pageWindow(piece) : nullptr;
        OffscreenQmlSurface* surface = window ? surfaceOf(window) : nullptr;
        if (surface) {
            slot = surface->getRootItem();
        }
    }
    if (!slot) {
        // a page in this world, which says a password through Keyboard.password too, as for the 3D keyboard
        line.password = line.password || DependencyManager::get<Keyboard>()->isPassword();
        return line;
    }
    line.password = line.password || slot->property("passwordField").toBool();
    line.numbers = line.numbers || slot->property("punctuationMode").toBool();
    // In order: a world's dialog over the middle (the slot's pageWorld: the newest one's world, '' with none) takes the
    // typing whatever page is under it, said in our own words, never the world's name (a world names itself, and this
    // line is the app's); a page a world's script opened in the tablet's tab (pageFromWorld): a page in this world; a
    // script's page (pageScript: its file name as Darkride writes it); Darkride's own name for the page in front
    // (pageName), else Home, else the middle's tab in front; "this panel" if none says. The tablet's tab holds a
    // script's page with no name
    const QString pageWorld = slot->property("pageWorld").toString();
    const bool pageFromWorld = slot->property("pageFromWorld").toBool();
    const QString pageName = slot->property("pageName").toString();
    const QString pageScript = slot->property("pageScript").toString();
    const QStringList tabs = slot->property("tabs").toStringList();
    const bool middle = slot->property("slot").toString() == "middle";
    if (!pageWorld.isEmpty()) {
        line.worldDialog = true;   // "Typing your answer to this world"
        return line;
    }
    if (pageFromWorld) {
        return line;   // "Typing in a page in this world"
    }
    if (!pageScript.isEmpty()) {
        line.scriptPage = true;
        line.scriptName = pageScript;
        return line;
    }
    if (!pageName.isEmpty()) {
        line.panelName = pageName;
    } else if (slot->property("homeInFront").toBool()) {
        line.panelName = "Home";
    } else if (middle && !tabs.isEmpty()) {
        line.panelName = tabs.last();
    }
    if (middle && line.panelName == TABLET_TAB) {
        line.scriptPage = true;
        line.panelName.clear();
    } else if (line.panelName.isEmpty()) {
        line.panelName = "this panel";
    }
    return line;
}

void VrScreen::tellKeys() {
    QQuickItem* keys = keysRoot();
    if (!_shown || _pieces[Keys].isNull() || !keys) {
        return;   // down, or its page not made yet (it's told as its root item comes: makeSurface)
    }
    // where the typing goes now, decided where the typing is delivered (KeyboardFocus::typingTarget), and what the line
    // says about it: both kept, so each key can check the line still names its target (keysTargetCurrent)
    _keysTarget = qApp->getKeyboardFocus().typingTarget();
    _keysLine = describeKeys(_keysTarget);
    if (_keysResetPending) {
        _keysResetPending = false;
        QMetaObject::invokeMethod(keys, "reset");
    } else {
        // told at a raise, a press on a panel, a panel's focus moving or a target that changed under the line: the box,
        // or the caret in it, may have changed, so the word its suggestions finish starts again
        QMetaObject::invokeMethod(keys, "clearWord");
    }
    keys->setProperty("hasBox", _keysLine.hasBox);
    keys->setProperty("worldDialog", _keysLine.worldDialog);
    keys->setProperty("panelName", _keysLine.panelName);
    keys->setProperty("scriptPage", _keysLine.scriptPage);
    keys->setProperty("scriptName", _keysLine.scriptName);
    keys->setProperty("password", _keysLine.password);
    keys->setProperty("numbers", _keysLine.numbers);
    keys->setProperty("multiLine", _keysLine.multiLine);
}

bool VrScreen::keysTargetCurrent(const KeyboardFocus::TypingTarget& now) {
    if (_shown && !_pieces[Keys].isNull() && now == _keysTarget && describeKeys(now) == _keysLine) {
        return true;
    }
    // the typing would go somewhere the line doesn't say (a press elsewhere moved the focus, the idle clock dropped it,
    // the page went, or the box turned into a password one): the line is told again first, and this key goes nowhere
    tellKeysLater();
    return false;
}

void VrScreen::tellCovered() {
    // How much of each slot the keyboard hides from the head: lines from the head through points along the keyboard's
    // top edge, to each slot's face; how far up the slot the highest one lands that's on the slot and behind the
    // keyboard, in the slot's own layout units from its bottom edge (ScreenSlot.qml's coveredBelow: its page keeps the
    // box being typed in above that line). 0 with the keyboard down. At a raise, a lower, a drag's end, a re-place and
    // a slot's page arriving, never a frame
    const bool keysUp = _shown && !_pieces[Keys].isNull();
    const Arrangement places = arrangement();
    const Pose keys = keysUp ? placedPiece(places, Keys) : Pose();
    static const char* NAMES[] = { "left", "middle", "right" };
    for (Piece piece : { Left, Middle, Right }) {
        QQuickWindow* window = _pieces[piece].isNull() ? nullptr : pageWindow(piece);
        OffscreenQmlSurface* surface = window ? surfaceOf(window) : nullptr;
        QQuickItem* root = surface ? surface->getRootItem() : nullptr;
        if (!root) {
            continue;
        }
        float covered = 0.0f;
        const Pose slot = placedPiece(places, piece);
        if (keysUp && slot.size.y > 0.0f) {
            const glm::vec3 normal = slot.rotation * glm::vec3(0.0f, 0.0f, 1.0f);
            const int SAMPLES = 9;
            for (int i = 0; i < SAMPLES; ++i) {
                const float across = keys.size.x * ((float)i / (float)(SAMPLES - 1) - 0.5f);
                const glm::vec3 point = keys.position + keys.rotation * glm::vec3(across, 0.5f * keys.size.y, 0.0f);
                const glm::vec3 ray = point - _head;
                const float facing = glm::dot(ray, normal);
                if (std::abs(facing) < 1.0e-6f) {
                    continue;
                }
                const float along = glm::dot(slot.position - _head, normal) / facing;
                if (along <= 1.0f) {
                    continue;   // the slot isn't behind the keyboard along this line
                }
                const glm::vec3 onSlot = glm::inverse(slot.rotation) * (_head + along * ray - slot.position);
                if (std::abs(onSlot.x) > 0.5f * slot.size.x) {
                    continue;
                }
                covered = std::max(covered, glm::clamp(onSlot.y + 0.5f * slot.size.y, 0.0f, slot.size.y));
            }
        }
        const int slotUnits = DependencyManager::get<Panels>()->screenSlotSize(NAMES[piece]).height();
        const float units = slot.size.y > 0.0f ? std::round(covered / slot.size.y * (float)slotUnits) : 0.0f;
        if (root->property("coveredBelow").toReal() != (qreal)units) {
            root->setProperty("coveredBelow", units);
        }
    }
}
