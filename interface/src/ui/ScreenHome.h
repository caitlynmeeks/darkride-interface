//
//  ScreenHome.h
//  interface/src/ui
//
//  The VR screen's Home (ScreenHome.qml, in the middle slot): what its grid shows and what a tile's press does.
//  Darkride's own panels and buttons first, in fixed places; then one group for each script the visitor runs that
//  added buttons, under a heading the app writes (TabletButtonOrigin). Handed only to the screen's own middle slot
//  (Panels), never to a script engine or another surface: no script reads the list or presses a tile. Main thread.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScreenHome_h
#define hifi_ScreenHome_h

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtGui/QColor>

class Panels;
class TabletProxy;

class ScreenHome : public QObject {
    Q_OBJECT
    /// the groups, in order: { own (true for Darkride's, the first), heading (plain text, the app's words for the
    /// script that added a visitor's group's buttons; "" for Darkride's own), tiles: [ { id, label, icon, ownIcon,
    /// open, desktopOnly } ] }; icon: its picture's address ("" for none); ownIcon: the name to ask icon() for when
    /// the picture is one of Darkride's line icons, which take the theme's colour ("" otherwise); letter: shown on
    /// a script's tile that has no picture ("" for none); open: the panel
    /// is open, or the button is lit as the bar shows it; desktopOnly: it can't be used in the headset yet (shown
    /// dimmed). Changes only when something in it really changed
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    /// whether Home is in view: the front of the middle slot of a screen that is shown (the slot says so). The list
    /// is only built again while it is; a change before then waits for the next time Home comes into view
    Q_PROPERTY(bool watched READ watched WRITE setWatched)
    /// a line of words for the visitor after a press that can't do what was asked ("" when there is none); it goes
    /// by itself after a few seconds
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)

public:
    explicit ScreenHome(Panels* panels);

    /// the system tablet, whose buttons are the tiles that aren't panels (Chat, Snap, the visitor's scripts' own)
    void setTablet(TabletProxy* tablet);

    QVariantList groups() const { return _groups; }
    bool watched() const { return _watched; }
    void setWatched(bool watched);
    QString notice() const { return _notice; }

    /// One of Darkride's own line icons (drawn in white) in a colour of the theme, as a picture's address (the
    /// file's text with the colour put in): "Home" for the house, "Keyboard" for the slot's keyboard button, or a
    /// fixed tile's ownIcon. "" for any other name
    /// or a file that isn't there
    Q_INVOKABLE QString icon(const QString& name, const QColor& color) const;

    /// a tile pressed: only an id that groups() gives now does anything. A panel's tile opens it; it never closes it.
    /// A button's tile presses the button, as the bar does
    Q_INVOKABLE void press(const QString& id);

signals:
    void groupsChanged();
    void noticeChanged();

private:
    void setNotice(const QString& notice);
    QVariantList build() const;   // the list as it is now
    void watchButtons();          // each button's changes (its light, its words) ask for a refresh
    void queueRefresh();          // one refresh for a burst of changes, and none while Home is out of view
    void refresh();               // groupsChanged only when the list differs
    Panels* _panels;
    QPointer<TabletProxy> _tablet;
    QVariantList _groups;
    bool _refreshQueued { false };
    bool _watched { false };
    bool _stale { false };   // something changed while Home was out of view
    QString _notice;
    mutable QHash<QString, QString> _icons;   // icon()'s answers, by name and colour (a handful: one per scheme used)
    int _noticeTurn { 0 };   // only the newest notice's timer clears it
};

#endif // hifi_ScreenHome_h
