//
//  Panels.h
//  interface/src/ui
//
//  The window's panels by name, for the bar's buttons (tivoli-scripts' ButtonManager.addQmlButton), View > Panels and
//  scripts ("Panels"): Darkride's QML panels in dock panels (ui/QmlDock.h: Settings, Avatar, People, Explore, Radio), chat's,
//  My Files, the scripting console, and Build mode's Hierarchy and Inspector. Each opens floating the first time, docks or tabs where the player drags it, and comes back where the
//  window's saved layout has it (ui/WindowLayout.h). Open is "not hidden": a panel tabbed behind another is still
//  open. Dockable panels, step 2 (Caity's "go step 2", 2026-10-26; team/editor-ui/DOCKING-STEP2-PLAN.md).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_Panels_h
#define hifi_Panels_h

#include <QtCore/QHash>
#include <QtCore/QMutex>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QSize>

#include <atomic>
#include <functional>

#include <DependencyManager.h>

class QDockWidget;
class QQuickItem;
class QQuickWindow;
class QWidget;
class ScreenHome;

/**jsdoc
 * The window's panels, by name: Darkride's QML panels and chat. On the desktop each can float, dock beside the 3D view
 * or be tabbed with another panel.
 * @namespace Panels
 *
 * @hifi-interface
 * @hifi-client-entity
 * @hifi-avatar
 */
class Panels : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

public:
    Panels();

    /**jsdoc
     * The panels' names, in View > Panels' order.
     * @function Panels.names
     * @returns {string[]} The names: "Settings", "Avatar", "People", "Chat", "Explore", "Radio", "My Files", "Console", and Build
     *     mode's "Entities" and "Inspector" (which open only while it's on).
     */
    Q_INVOKABLE QStringList names() const;

    /**jsdoc
     * Whether a panel is open: shown, or tabbed behind another panel.
     * @function Panels.isOpen
     * @param {string} name - The panel.
     * @returns {boolean} Whether it's open.
     */
    Q_INVOKABLE bool isOpen(const QString& name) const;

    /**jsdoc
     * Opens a panel in front: a floating one in front of the other windows, a tabbed one with its tab in front.
     * @function Panels.open
     * @param {string} name - The panel.
     */
    Q_INVOKABLE void open(const QString& name);

    /**jsdoc
     * Closes a panel.
     * @function Panels.close
     * @param {string} name - The panel.
     */
    Q_INVOKABLE void close(const QString& name);

    /**jsdoc
     * Closes a panel when it's open and in front, else opens it in front.
     * @function Panels.toggle
     * @param {string} name - The panel.
     */
    Q_INVOKABLE void toggle(const QString& name);

    /**jsdoc
     * Opens the People panel in front on someone's profile: the card wherever a name appears (Explore's authors, chat's
     * names).
     * @function Panels.showProfile
     * @param {string} username - Their account name; "" for your own.
     */
    Q_INVOKABLE void showProfile(const QString& username);

    /**jsdoc
     * Shows Home on the VR screen: the grid of every panel and button, in the middle of the screen, the screen brought
     * into view. Does nothing out of the headset, where the bar is the way to everything.
     * @function Panels.showHome
     */
    Q_INVOKABLE void showHome();

    /// whether a panel has a place on the VR screen (Home's tile for it opens it there)
    bool hasScreenSlot(const QString& name) const { return !screenSlotFor(name).isEmpty(); }

    /**jsdoc
     * The mark of an AI resident as it is drawn everywhere, from its host's own word for it: "\u2726 AI · tour guide",
     * or "\u2726 AI resident" when there is no word. The app's one rule for it (ui/AiMark.h).
     * @function Panels.aiMark
     * @param {string} hostsWord - The host's word for the resident, as the server gives it; may be "".
     * @returns {string} The mark, plain text.
     */
    Q_INVOKABLE QString aiMark(const QString& hostsWord) const;

    /// tests only (DARKRIDE_PANEL_TEST_HOOKS set): runs an open panel's own closePanel(), as its page does after a Hop
    Q_INVOKABLE void testClosePage(const QString& name);

    /// Build mode's own panels (Hierarchy, Inspector): they open only while it's on
    static bool isBuildModeOnly(const QString& name);

    /// a panel floating at its first size in the middle of the main window, no bigger than the window less the bar's
    /// room, kept on the window's screen
    static void placeFloating(QDockWidget* panel, QWidget* window, QSize size);

    /// the panel's dock, made (hidden, floating at its first size) the first time it's asked for; null for a name it
    /// doesn't know, or for Build mode's before it has been on. Main thread.
    QDockWidget* dock(const QString& name);

    /// after the window's saved layout is restored (WindowLayout::restore): every panel made, so the layout puts the
    /// open ones back where they were. A hidden panel costs nothing: its QML is made the first time it shows.
    void restore();

    /// at quit, before the QML engine goes (ApplicationShutdown.cpp): the QML panels' pages, made on its engine
    void releaseQml();

    /// the bar's panels closed, floating at their first places (View > Layouts > Reset to Default)
    void resetDocks();

    // ---- the VR screen (team/editor-ui/VR-SCREEN-PLAN.md; vr-screen/PANEL-SURFACE-INTERFACE.md): three slots, "left"
    // (People), "middle" (the other panels, one in front, tabs along its top) and "right" (the Radio, while it's on),
    // each an item in a Qt Quick window of vr's; the panels' pages, made once, move in and out. Main thread ----

    /// a slot's host item (ScreenSlot.qml) says it's ready; refused unless its window is one of the screen's
    Q_INVOKABLE void screenSlotReady(const QString& slot, QQuickItem* host);
    /// a slot's host QML, by its exact address: the app's names (Panels among them) go to that surface's context
    /// (Application::setupQmlSurface). Not a trusted address for Web entities: vr makes the slots as the app's own
    static bool isScreenSlotUrl(const QString& url);
    /// vr's way to bring the screen up in front of the visitor's head (VrScreen::showInFront; dialogOnly: only the
    /// middle slot, for a world's dialog) and to put a dialog-only screen away again once that dialog is answered
    static void setScreenShowInFront(std::function<void(bool dialogOnly)> showInFront, std::function<void()> dialogOnlyDone);
    /// the dialog over the middle slot answered Cancel (the menu button in the headset, as Escape on the desktop); false
    /// when there's none
    bool cancelScreenDialog();
    /// vr's warm-up at headset entry, one step at a time: makes one page the screen's first show will need (People,
    /// then the middle's front panel; the radio's exists while it's on), each about a 50-70 ms block of QML, so the
    /// show itself only moves pages in. False once there's none left to make
    bool makeNextScreenPage();
    /// vr's way to put the screen away as the menu button does (a dialog over the middle answered Cancel first): the
    /// middle slot's close box asks for it (ui/ScreenHooks.h). Not callable from scripts.
    static void setScreenClose(std::function<void()> close);
    static void screenCloseWanted();
    /// vr's check that a window is one of its slots' surfaces; until it's set, every host is refused
    static void setScreenWindowCheck(std::function<bool(QQuickWindow*)> check);
    /// a slot's layout size in panel pixels; empty while it holds nothing (the right one while the radio is off)
    Q_INVOKABLE QSize screenSlotSize(const QString& slot) const;
    /// "down" or "parked" (hiding is releaseScreenSlots); "tablet shown" for scripts follows it
    void setScreenState(const QString& state);
    QString screenState() const { return _screenState; }
    /**jsdoc
     * Whether the VR screen is up (in the headset it stands for the tablet in toolbar mode: tabletUI.js leaves its
     * "shown" alone while it is).
     * @function Panels.isScreenUp
     * @returns {boolean} <code>true</code> while the VR screen is up.
     */
    Q_INVOKABLE bool isScreenUp() const { return _screenUp; }
    /// every page back in its dock (hidden while the headset is on), the slots forgotten: before vr deletes them (the
    /// headset coming off, quit)
    void releaseScreenSlots();
    /// vr's hide in the headset: the pages stay in their kept (paused) slots, the dialogs go back to the desktop, nothing
    /// counts as shown; the next setScreenState("down"/"parked") shows them again as they were
    void hideScreenSlots();
    Q_INVOKABLE void testHideScreenSlots();   // test builds only, as testReleaseScreenSlots
    /// test builds only (DARKRIDE_SCREEN_TEST_SLOTS): a test script's releaseScreenSlots, before it deletes its slots
    Q_INVOKABLE void testReleaseScreenSlots();
    Q_INVOKABLE void testSetScreenState(const QString& state);   // test builds only, as testReleaseScreenSlots
    /// test builds only: the middle slot's dialogs ("" = what's there), "tick" the newest's "no more" tick, "cancel" it
    Q_INVOKABLE QString testScreenDialog(const QString& action);

signals:
    /**jsdoc
     * Triggered when a panel opens or closes, however that happened (its close box, View > Panels, a script).
     * @function Panels.openChanged
     * @param {string} name - The panel.
     * @param {boolean} open - Whether it's open now.
     * @returns {Signal}
     */
    void openChanged(const QString& name, bool open);

    /// the layout's been restored after sign-in: panels can be made from now on (vr's warm-up makes the screen's pages
    /// ahead, makeNextScreenPage, once this has come)
    void restored();

    /// a VR screen slot's size changed (the right one folds while the radio is off), or the screen's state did
    void screenSlotSizeChanged(const QString& slot);
    void screenStateChanged(const QString& state);
    /// a page moved into a slot while the screen isn't shown (vr's warm-up at entry, or a hidden screen: its surface
    /// paused): vr resumes it briefly so the page's first sync happens now, not at the next show
    void screenSlotFilled(const QString& slot);

private:
    enum class Change { Open, Close, Toggle };
    void change(const QString& name, Change how);
    void watch(const QString& name, QDockWidget* dock);
    void setOpen(const QString& name, bool open);
    void styleTabs();   // the tabs of panels docked together, in the skin's colours
    QString screenSlotFor(const QString& name) const;
    void takeScreenSlot(const QString& slot, QQuickItem* host);   // screenSlotReady's, a turn later
    bool putOnScreen(const QString& name);   // the page into its slot, if the screen is up
    void showDockPages();   // the pages in docks shown, or hidden while the headset is on (nobody sees the docks then)
    void displayChanged();   // the headset on or off
    void showHiddenForScreen();   // the docks the screen hid, showing again
    void reportScreenShown(bool shown);   // the system tablet's tabletShown, for scripts, follows the screen
    // the tablet in toolbar mode (vr turns it on in the headset): its window's content is one more middle tab, its
    // empty window kept out of sight (a hidden holder on the desktop's QML) while the headset is on
    void hookTabletWindow();
    Q_INVOKABLE void tabletWindowShownChanged();   // (Q_INVOKABLE: connected by the window's QML notify signal)
    void tabletScreenChanged(const QVariant& type, const QVariant& url);
    void showMiddleTabs();   // the middle slot's tabs and their labels, to its host
    bool putTabletOnScreen();
    bool putHomeOnScreen();   // Home in front in the middle slot (the slot's own page: nothing moves in)
    bool putMiddleFront();   // the middle's page in front put there: Home, the tablet's content or a panel
    void takeTabletOffScreen();
    void tabletBehind();   // another page in front of the tablet's tab in the middle slot
    void hideTabletWindow(bool hide);
    // a dialog in the headset brings the screen up in front of the visitor (vr's showInFront); a world's dialog brings
    // up only the middle slot, with no page in it (the rules for a world's dialogs: ui/WorldDialogs.h), until the
    // dialog is answered or the screen is wanted whole
    void dialogShown(QQuickItem* dialog);
    void screenDialogGone();
    void leaveDialogOnly();
    void showKeptSlots();   // setScreenState after hideScreenSlots
    QString middleFront() const;   // the middle's page to put in front as it fills

    bool _restored { false };   // none opens before the layout's restore (after sign-in)
    QHash<QString, QPointer<QDockWidget>> _docks;
    mutable QMutex _openMutex;   // isOpen is asked from scripts' threads
    QSet<QString> _open;
    QHash<QString, QPointer<QQuickItem>> _screenSlots;
    QString _screenState;
    QStringList _middleTabs;   // the middle slot's panels, the front one last
    QSet<QString> _hiddenForScreen;   // docks that were showing when their page moved to the screen
    QPointer<QQuickItem> _tabletWindow;   // the toolbar window (WindowRoot.qml)
    QPointer<QQuickItem> _tabletLoader;   // its content ("loader"), which moves
    QPointer<QQuickItem> _tabletLoaderParent;   // where the content sits in the window
    QPointer<QQuickItem> _tabletWindowParent;   // where the window sits on the desktop
    QPointer<QQuickItem> _tabletHolder;   // a hidden item on the desktop's QML that keeps the window out of sight
    QSizeF _tabletLoaderSize;
    bool _tabletOnScreen { false };
    QList<QPointer<QQuickItem>> _droppedTabletPages;   // its web pages dropped off the screen, until they're gone
    bool _screenDialogOnly { false };   // the screen is up only for a world's dialog: the middle slot, no page in it
    bool _screenHidden { false };   // vr hid the screen in the headset: its slots and their pages kept, out of view
    std::atomic<bool> _screenUp { false };   // _screenState set, for scripts' threads (isScreenUp)
    QString _tabletLabel { "Apps" };
    ScreenHome* _home { nullptr };   // Home's list and presses, handed to the middle slot only
};

#endif // hifi_Panels_h
