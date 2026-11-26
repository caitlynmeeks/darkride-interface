//
//  VrScreen.h
//  interface/src/ui
//
//  The VR screen's headset side (team/editor-ui/VR-SCREEN-PLAN.md): the menu button brings it up in front of you or hides
//  it, its grab bar or either hand's grip on any panel moves it (and pushes it away or pulls it in), and it stays where
//  you put it in your play space. Its pieces are local Web entities under
//  the avatar's sensor-to-world joint, made only while it's shown: anything under the avatar is refreshed every frame, so
//  hiding deletes them. Their QML surfaces are made ahead, at headset entry, and kept paused while the screen is hidden
//  (a surface pool): making one and its first draw block the main thread. Panels moves the pages in and out of the slots.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <array>
#include <atomic>
#include <memory>

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QPointF>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QSharedPointer>
#include <QtCore/QSize>
#include <QtCore/QString>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <QtCore/QUuid>

#include <DependencyManager.h>
#include <PointerEvent.h>
#include <EntityItemID.h>
#include <controllers/Forward.h>
#include <controllers/Pose.h>

#include "KeyboardFocus.h"
#include "VrScreenLayout.h"

class OffscreenQmlSurface;
class QQuickItem;
class QQuickWindow;

class VrScreen : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

public:
    VrScreen();

    /// The screen in place of the tablet: in the headset. DARKRIDE_VR_SCREEN also turns it on in Desktop, for tests.
    static bool isOn();

    /// the menu button: up in front of you, or hidden
    void toggle();
    /// The menu button's press and release (Actions.ContextMenu, ApplicationStartup.cpp), in the headset: let go within
    /// MENU_HOLD_MS it toggles the screen as before; held that long, a short buzz and the screen comes up on its Home
    /// (Panels::showHome), shown first if it was hidden; a dialog over the middle is answered Cancel first, as a press
    /// does. Nothing runs per frame: one single-shot timer per press. Main thread.
    void menuButton(bool down);
    void show();
    /// Up and in front of you wherever it was (a dialog that needs you). dialogOnly (a world's dialog): if it was hidden,
    /// only the middle slot comes up, never the side panels, until the visitor opens the screen. Main thread.
    void showInFront(bool dialogOnly = false);
    /// a dialog-only screen's dialog has been answered: it hides again
    void dialogOnlyDone();
    void hide();
    bool isShown() const { return _shown; }

    /// one of the slots' surfaces, or the keyboard panel's while it's up, by the window object itself (Panels refuses a
    /// host in any other)
    bool ownsWindow(QQuickWindow* window) const;
    /// The screen's own keyboard (ScreenKeys.qml) up or down, for Keyboard::setPanelHandler (main thread): false while
    /// the screen isn't up, or is up for a world's dialog alone (the 3D keyboard does it then). It comes up under the
    /// screen at its first raise in a show and keeps its place until the screen hides; the visitor's grip moves it alone.
    /// Its surface is made at the first raise (none before) and kept paused while it's down, as the slots' are
    bool showKeys(bool raised);
    /// For the keyboard panel's text and keys (ScreenKeysHook), before each: whether the line its page shows still names
    /// where the typing would go now (the target KeyboardFocus::typingTarget() just gave, which the caller then delivers
    /// to). If not, the page is told again on the next turn and the caller drops this one. Main thread
    bool keysTargetCurrent(const KeyboardFocus::TypingTarget& now);

    // The pieces' QML surfaces, for the app's acquire and release operators (ApplicationStartup.cpp). Making a surface
    // and its first draw block the main thread about 5 + 20-35 ms each, 130-190 ms for a show (results/20261101-1511-joint,
    // 20261101-1528-screen2). So they're made at headset entry, a step at a time, and kept paused while hidden. Main thread.

    /// one of the pieces' QML addresses
    static bool isPieceUrl(const QString& url);
    /// a piece's surface: the warm one for its address, or a new one if none is warm yet
    QSharedPointer<OffscreenQmlSurface> takeSurface(const QString& url);
    /// one of the pieces' surfaces, let go by its Web entity: true if it's kept (paused) for the next show; false if the
    /// caller is to delete it as any other (out of the headset, or not one of ours)
    bool keepSurface(const QSharedPointer<OffscreenQmlSurface>& surface);

private:
    enum Piece { Left = 0, Middle, Right, Bar, Keys, PIECE_COUNT };

    // what a piece's Web entity is made with
    struct PieceSpec {
        QString url;
        QString name;
        glm::vec2 metres { 0.0f };
        float dpi { 0.0f };
        int fps { 0 };
    };
    PieceSpec pieceSpec(Piece piece, const vrscreen::Arrangement& places) const;
    static QSize surfaceSize(const PieceSpec& spec);
    /// warm: made ahead, while hidden (its slot leaves telling Panels it's ready to VrScreen, at the show)
    QSharedPointer<OffscreenQmlSurface> makeSurface(const QString& url, bool warm);
    void startWarming();
    void warmLater();
    bool warmMustWait() const;
    void warmStep();
    void slotFilled(const QString& slot);
    void startSettling();
    void takeWarmPictures();
    void stopKeeping();

    void connectOnce();
    void showPieces(bool dialogOnly);
    void makeOtherPieces(const vrscreen::Arrangement& places);
    vrscreen::Arrangement arrangement() const;
    vrscreen::Pose placedPiece(const vrscreen::Arrangement& arrangement, Piece piece) const;
    // the keyboard's piece before it's placed around the head: its size, at its own distance
    vrscreen::Pose keysArranged() const;
    void makePiece(Piece piece, const vrscreen::Arrangement& arrangement);
    void deletePiece(Piece piece);
    // the pieces sent where they are: the screen's (Left to Bar), the keyboard's, or both
    void movePieces(bool screen = true, bool keys = true);
    void updateHead();
    void faceHead();
    void slotSizeChanged(const QString& slot);
    void entityDeleted(const EntityItemID& id);
    void displayChanged();

    void barHovered(const EntityItemID& id, bool hovered);
    void mousePressed(const EntityItemID& id, const PointerEvent& event);
    void mouseReleased(const EntityItemID& id, const PointerEvent& event);
    // A trigger press on a page scrolls it once it's a mostly up-or-down drag (isScrollDrag) that nothing on the page
    // keeps for itself (a slider being dragged, text being selected, a list already flicking): wheel events at the laser
    void mouseMoved(const EntityItemID& id, const PointerEvent& event);
    void endPress();
    void sendScroll(QQuickWindow* window, const QPointF& at, int pixels, Qt::ScrollPhase phase);
    // the item holding the press on one of the pages, by its window (Qt 6 keeps a grab on the event's device, and each
    // page sends its mouse events as a device of its own: QQuickWindow::mouseGrabberItem() outside an event is the real
    // mouse's)
    QObject* pressHolder(QQuickWindow* window) const;
    OffscreenQmlSurface* surfaceOf(QQuickWindow* window) const;
    QQuickWindow* pageWindow(Piece piece) const;
    // The stick scroll (V8, V18): the dominant hand's up-and-down stick scrolls the panel that hand points at. A mapping
    // of VrScreen's own takes that stick only while one of that hand's pointers is on a panel (hover enter and leave),
    // and an 11 ms tick scrolls only then; standard.json is untouched and the walking stick is never taken
    void stickHover(const EntityItemID& id, const PointerEvent& event, bool entered);
    void setStickScroll(bool on);
    void startStickTick();
    void stickTick();
    int seatState() const;
    void endStickScroll();
    bool dominantRightHand() const;
    // the grip: a hand's grip squeezed while its laser is on the screen moves it, as the bar does
    void gripChanged(int input, float value);
    int pointedPiece(bool rightHand) const;
    // the piece the hand's laser points at (pointedAmong), and the spot on it: -0.5 to 0.5 across and up
    int pointedSpot(bool rightHand, glm::vec2& spot) const;
    bool nearGrabbable(bool rightHand) const;
    glm::vec3 headNow() const;
    // how far the hand is out from the head, along the moved piece's direction (yaw, pitch)
    float handPush(const controller::Pose& hand, float yaw, float pitch) const;
    void beginDrag();
    // keys: the keyboard alone (its own grip), not the screen
    void startDrag(bool rightHand, bool byGrip, bool keys);
    void dragTick();
    void endDrag();
    void tellState();
    void menuHeld();
    // The keyboard's page told where the typing goes (its hasBox, panelName, password and numbers), on the next turn:
    // a raise or a press can come from inside a page's own event, under the Web entity renderer's lock. Coalesced
    void tellKeysLater();
    void tellKeys();
    // what the keyboard's page says about where the typing goes: its line, and whether it offers words
    struct KeysLine {
        bool hasBox { false };
        bool password { false };
        bool numbers { false };
        bool multiLine { false };
        bool worldDialog { false };
        bool scriptPage { false };
        QString panelName;
        QString scriptName;
        bool operator==(const KeysLine& other) const {
            return hasBox == other.hasBox && password == other.password && numbers == other.numbers &&
                multiLine == other.multiLine && worldDialog == other.worldDialog && scriptPage == other.scriptPage &&
                panelName == other.panelName && scriptName == other.scriptName;
        }
    };
    KeysLine describeKeys(const KeyboardFocus::TypingTarget& target) const;
    // each slot's coveredBelow: how much of it the keyboard hides from the head (ScreenSlot.qml)
    void tellCovered();
    void keysDidntLoad();
    QQuickItem* keysRoot() const;

    bool _connected { false };
    bool _shown { false };
    bool _dialogOnly { false };   // only the middle slot is up, for a world's dialog
    bool _changing { false };   // our own deletes, as against someone else's
    bool _wasHeadset { false };
    uint64_t _lastToggle { 0 };
    // the menu button held: its press seen (a release without one does nothing), and the hold already acted on
    QTimer _menuHoldTimer;
    bool _menuDown { false };
    bool _menuHeld { false };
    std::array<QUuid, PIECE_COUNT> _pieces;
    std::array<QMetaObject::Connection, 7> _entityConnections;

    // the screen's place, in the play space: the head it's arranged around, its turn around that head and how far it is
    // (kept from show to show: how far you like it; DEFAULT_DISTANCE until the first push or pull)
    glm::vec3 _head { 0.0f };
    float _yaw { 0.0f };
    float _pitch { vrscreen::DEFAULT_PITCH_DEGREES };
    float _distance { vrscreen::DEFAULT_DISTANCE };
    // the keyboard's own place, around its own head (the screen's when it first comes up in a show, then yours wherever
    // its grip lets go, as the screen's does): under the screen and nearer at its first raise in a show (where a lap
    // keyboard is), then where the visitor's grip puts it, until the screen hides. Moving the screen doesn't move it
    bool _keysPlaced { false };
    bool _keysTellPending { false };
    // the keyboard's page didn't come (its QML failed): the 3D keyboard does the typing from then on, this session
    QTimer _keysLoadTimer;
    bool _keysFailed { false };
    bool _keysResetPending { false };   // a new raise: the page back to its letters, as it comes up
    // where the typing went when the page was last told, and what its line said about it
    KeyboardFocus::TypingTarget _keysTarget;
    KeysLine _keysLine;
    glm::vec3 _keysHead { 0.0f };
    float _keysYaw { 0.0f };
    float _keysPitch { vrscreen::DEFAULT_PITCH_DEGREES };
    float _keysDistance { vrscreen::MIN_DISTANCE };

    // the surface pool: every surface of the screen's (handed out or kept), and the kept ones by address
    bool _keeping { false };   // in the headset, or a Desktop test
    QHash<OffscreenQmlSurface*, QString> _surfaceUrls;
    QHash<QString, QSharedPointer<OffscreenQmlSurface>> _kept;
    // the warm-up: back to back at headset entry, staggered later (one step per timer shot, each blocking the main
    // thread once, never on a ride)
    QTimer _warmTimer;
    QList<Piece> _toWarm;
    bool _warmBackToBack { false };
    bool _warmPages { false };      // editor-ui's pages still to make ahead
    bool _warmPrograms { false };   // the Web entities' programs still to compile (once per headset entry)
    bool _warmSettling { false };
    int _warmSettleTicks { 0 };     // the settle step's ticks to go (WARM_SETTLE_TICKS)
    bool _warmAnnounce { false };   // the kept slots still to be announced to Panels (filled with their pages)
    QSharedPointer<OffscreenQmlSurface> _warmLoaded;    // staggered: made; no draw yet while its render thread starts up
    QSharedPointer<OffscreenQmlSurface> _warmDrawing;   // staggered: drawing its first frame; paused at the next step
    QList<QSharedPointer<OffscreenQmlSurface>> _warmUnpaused;   // back to back: drawing; paused at the settle step
    int _warmFps { 0 };

    // a drag: only while the bar or a grip is held does anything here run per frame
    QTimer _dragTimer;
    bool _dragging { false };
    bool _dragByGrip { false };   // the grip's release ends it, not the trigger's (and the other way round)
    bool _dragRightHand { true };
    bool _dragKeys { false };     // the keyboard alone: the start, wanted and sent places below are its own
    float _dragStartHandYaw { 0.0f };
    float _dragStartHandPitch { 0.0f };
    float _dragStartHandPush { 0.0f };
    float _dragStartYaw { 0.0f };
    float _dragStartPitch { 0.0f };
    float _dragStartDistance { vrscreen::DEFAULT_DISTANCE };
    // where the hand wants it now; the screen eases toward it each tick, by the time since the last (_dragClock)
    float _dragWantedYaw { 0.0f };
    float _dragWantedPitch { 0.0f };
    float _dragWantedDistance { vrscreen::DEFAULT_DISTANCE };
    QElapsedTimer _dragClock;
    // where the moved pieces were last sent: a tick sends them again only once they've moved from there
    float _sentYaw { 0.0f };
    float _sentPitch { vrscreen::DEFAULT_PITCH_DEGREES };
    float _sentDistance { vrscreen::DEFAULT_DISTANCE };

    // a trigger press on a page (V6): its piece (-1: none), its page's window, where it began and was last scrolled to
    // (the page's pixels), whether it's a scroll now, or its holder's until the release
    int _pressPiece { -1 };
    uint32_t _pressPointer { 0 };     // the laser's pointer (the other hand's is another)
    QPointer<QObject> _pressWindow;   // a QQuickWindow
    float _pressPixelsPerMetre { 0.0f };
    QPointF _pressStart;
    QPointF _pressAt;                 // the laser's last spot, where the scroll's end goes
    float _pressLastY { 0.0f };
    bool _pressScrolling { false };
    bool _pressTheirs { false };
    // each page's press holder, by its mouse device (Qt 6), as the device tells it
    QHash<const QObject*, QPointer<QObject>> _pressHolders;
    // Qt's drag distance before the screen came up (V7), put back at the hide; -1 while it's Qt's own
    int _savedDragDistance { -1 };

    // the stick scroll (V8): the dominant hand's pointers on a panel, as (pointer, piece); the mapping (made here, so in
    // no by-name list a script could switch), whether it's on and which hand's stick it reads; the stick's value as its
    // endpoint stores it (inside the mapper's run, so it only stores); the scroll under way
    QSet<QPair<uint32_t, int>> _stickHovers;
    controller::MappingPointer _stickMapping;
    bool _stickOn { false };
    bool _stickRightHand { true };
    int _stickSeat { 0 };   // the avatar's seat (seatState) when it came on: a change turns it off (physics)
    // shared with the mapping's endpoint, which runs inside the input mapper's update (the main thread, with the
    // mapper's lock held): it only stores the value, and asks for the tick once when the stick leaves its dead zone
    struct StickShared {
        std::atomic<float> value { 0.0f };
        std::atomic<bool> ticking { false };
    };
    std::shared_ptr<StickShared> _stick { std::make_shared<StickShared>() };
    QTimer _stickTimer;   // only while the stick is pushed past its dead zone
    QElapsedTimer _stickClock;
    float _stickRemainder { 0.0f };
    QPointer<QObject> _stickWindow;   // a QQuickWindow, while a scroll is under way
    QPointF _stickAt;

    // the grips, Standard.LeftGrip and RightGrip, heard only while the screen is shown: held, by hand
    int _gripInputs[2] { -1, -1 };
    bool _gripHeld[2] { false, false };
};
