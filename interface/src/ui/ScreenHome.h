//
//  ScreenHome.h
//  interface/src/ui
//
//  The VR screen's Home (ScreenHome.qml, in the middle slot): what its grid shows and what a tile's press does.
//  Darkride's own panels, in fixed places. Handed only to the screen's own middle slot (Panels), never to a script
//  engine or another surface: no script reads the list or presses a tile. Main thread.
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
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtGui/QColor>

class Panels;

class ScreenHome : public QObject {
    Q_OBJECT
    /// the groups, in order: { heading (plain text, "" for Darkride's own), tiles: [ { id, label, icon, ownIcon, open,
    /// desktopOnly } ] }; icon: its picture's address ("" for none); ownIcon: the name to ask icon() for when the
    /// picture is one of Darkride's line icons, which take the theme's colour ("" otherwise); open: the panel is
    /// open; desktopOnly: it can't be used in the headset yet (shown dimmed)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    /// a line of words for the visitor after a press that can't do what was asked ("" when there is none); it goes
    /// by itself after a few seconds
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)

public:
    explicit ScreenHome(Panels* panels);

    QVariantList groups() const;
    QString notice() const { return _notice; }

    /// One of Darkride's own line icons (drawn in white) in a colour of the theme, as a picture's address (the
    /// file's text with the colour put in): "Home" for the house, or a fixed tile's ownIcon. "" for any other name
    /// or a file that isn't there
    Q_INVOKABLE QString icon(const QString& name, const QColor& color) const;

    /// a tile pressed: only an id that groups() gives now does anything. A panel's tile opens it; it never closes it
    Q_INVOKABLE void press(const QString& id);

signals:
    void groupsChanged();
    void noticeChanged();

private:
    void setNotice(const QString& notice);
    Panels* _panels;
    QString _notice;
    mutable QHash<QString, QString> _icons;   // icon()'s answers, by name and colour (a handful: one per scheme used)
    int _noticeTurn { 0 };   // only the newest notice's timer clears it
};

#endif // hifi_ScreenHome_h
