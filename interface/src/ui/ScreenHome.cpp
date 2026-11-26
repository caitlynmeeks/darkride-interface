//
//  ScreenHome.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ScreenHome.h"

#include <QtCore/QFile>
#include <QtCore/QTimer>

#include <PathUtils.h>

#include "InterfaceLogging.h"
#include "Panels.h"

namespace {
    const QString PANEL_ID = "panel:";
    const QString DESKTOP_ID = "desktop:";
    const int NOTICE_MS = 4000;

    // Darkride's own, in mary's order (team/mary/brand/vr-next/VR-HOME-2.png). A panel that has no place on the screen
    // in this build (Make and Code on Qt 5) leaves no gap. desktopOnly: shown dimmed, a press says why (found by this
    // flag, never by a label: a script's own button called "Build" is no concern of it)
    struct Fixed {
        QString name;
        bool desktopOnly;
    };
    const QList<Fixed> FIXED {
        { "Explore", false }, { "People", false }, { "Avatar", false }, { "Radio", false }, { "Make", false },
        { "Code", false }, { "Settings", false }, { "Build", true },
    };
    const QString BUILD_NOTICE = "Build mode works on the desktop for now.";   // mary's words (11-25)

    // the bar's line icon for a name ("My Files": icons/bar/my-files.svg), "" where there is none
    QString iconFor(const QString& name) {
        const QString path = "icons/bar/" + name.trimmed().toLower().replace(' ', '-') + ".svg";
        return QFile::exists(PathUtils::resourcesPath() + path) ? PathUtils::resourcesUrl(path).toString() : QString();
    }

    QVariantMap tile(const QString& id, const QString& label, bool open, bool desktopOnly) {
        return { { "id", id }, { "label", label }, { "icon", iconFor(label) }, { "open", open },
                 { "desktopOnly", desktopOnly } };
    }
}

ScreenHome::ScreenHome(Panels* panels) : QObject(panels), _panels(panels) {
    connect(panels, &Panels::openChanged, this, &ScreenHome::groupsChanged);
}

QVariantList ScreenHome::groups() const {
    QVariantList own;
    for (const Fixed& fixed : FIXED) {
        if (fixed.desktopOnly) {
            own.append(tile(DESKTOP_ID + fixed.name, fixed.name, false, true));
        } else if (_panels->hasScreenSlot(fixed.name)) {
            own.append(tile(PANEL_ID + fixed.name, fixed.name, _panels->isOpen(fixed.name), false));
        }
    }
    return { QVariantMap { { "heading", QString() }, { "tiles", own } } };
}

void ScreenHome::press(const QString& id) {
    for (const Fixed& fixed : FIXED) {
        if (fixed.desktopOnly && id == DESKTOP_ID + fixed.name) {
            qCDebug(interfaceapp) << "Home: a desktop-only tile pressed:" << fixed.name;
            setNotice(BUILD_NOTICE);
            return;
        }
        if (!fixed.desktopOnly && id == PANEL_ID + fixed.name && _panels->hasScreenSlot(fixed.name)) {
            qCDebug(interfaceapp) << "Home: opens the panel" << fixed.name;
            _panels->open(fixed.name);   // always open, never toggle: a tile of the panel under Home must not close it
            return;
        }
    }
}

void ScreenHome::setNotice(const QString& notice) {
    const int turn = ++_noticeTurn;
    if (!notice.isEmpty()) {
        QTimer::singleShot(NOTICE_MS, this, [this, turn] {
            if (turn == _noticeTurn) {
                setNotice(QString());
            }
        });
    }
    if (notice != _notice) {
        _notice = notice;
        emit noticeChanged();
    }
}
