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

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVariant>

class Panels;

class ScreenHome : public QObject {
    Q_OBJECT
    /// the groups, in order: { heading (plain text, "" for Darkride's own), tiles: [ { id, label, icon, open,
    /// desktopOnly } ] }; open: the panel is open; desktopOnly: it can't be used in the headset yet (shown dimmed)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    /// a line of words for the visitor after a press that can't do what was asked ("" when there is none); it goes
    /// by itself after a few seconds
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)

public:
    explicit ScreenHome(Panels* panels);

    QVariantList groups() const;
    QString notice() const { return _notice; }

    /// a tile pressed: only an id that groups() gives now does anything. A panel's tile opens it; it never closes it
    Q_INVOKABLE void press(const QString& id);

signals:
    void groupsChanged();
    void noticeChanged();

private:
    void setNotice(const QString& notice);
    Panels* _panels;
    QString _notice;
    int _noticeTurn { 0 };   // only the newest notice's timer clears it
};

#endif // hifi_ScreenHome_h
