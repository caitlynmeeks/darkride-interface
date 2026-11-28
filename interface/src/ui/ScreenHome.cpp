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
#include <QtCore/QAbstractItemModel>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtCore/QUuid>

#include <PathUtils.h>
#include <ui/TabletScriptingInterface.h>

#include "InterfaceLogging.h"
#include "Panels.h"

namespace {
    const QString PANEL_ID = "panel:";
    const QString DESKTOP_ID = "desktop:";
    const QString BUTTON_ID = "button:";
    const int NOTICE_MS = 4000;
    const int PRESS_DELAY_MS = 10;   // as the bar: the button may open a page that takes the pointer
    const int LABEL_LIMIT = 24;      // a script's words for its button, as a tab's label (Panels::tabletScreenChanged)
    const int ICONS_KEPT = 64;       // icon()'s answers kept at most (each a small drawing's text)
    const int ICON_DATA_LIMIT = 32 * 1024;   // a script's picture given in its address itself: no bigger in the list

    // Darkride's own, in mary's order (team/mary/brand/vr-next/VR-HOME-2.png). A panel with a place on the screen
    // opens there; one without (Chat, Snap, My Files) is the app's own button of that name, pressed as on the bar.
    // One that is neither in this build or right now (Make and Code on Qt 5, a button not added) leaves no gap.
    // desktopOnly: shown dimmed, a press says why in its notice (found by this flag, never by a label: a script's own
    // button called "Build" is no concern of it). Chat and My Files open as docks of the computer's window, which a
    // headset doesn't show, so in the headset they are desktop-only too
    const QString BUILD_NOTICE = "Build mode works on the desktop for now.";   // mary's words (11-25)
    const QString CHAT_NOTICE = "Chat works on the desktop for now.";
    const QString FILES_NOTICE = "My Files works on the desktop for now.";
    struct Fixed {
        QString name;
        bool desktopOnly;
        QString notice;   // a desktop-only tile's sentence
    };
    const QList<Fixed> FIXED {
        { "Explore", false, {} }, { "People", false, {} }, { "Chat", true, CHAT_NOTICE }, { "Avatar", false, {} },
        { "Radio", false, {} }, { "Snap", false, {} }, { "Make", false, {} }, { "Code", false, {} },
        { "My Files", true, FILES_NOTICE }, { "Settings", false, {} }, { "Build", true, BUILD_NOTICE },
    };

    // the bar's line icon for a name ("My Files": icons/bar/my-files.svg), "" where there is none
    // (looked for once a name for the run: the list is read again whenever a panel opens or closes. Main thread)
    QString iconFor(const QString& name) {
        static QHash<QString, QString> found;
        auto it = found.constFind(name);
        if (it == found.constEnd()) {
            const QString path = "icons/bar/" + name.trimmed().toLower().replace(' ', '-') + ".svg";
            it = found.insert(name, QFile::exists(PathUtils::resourcesPath() + path)
                                        ? PathUtils::resourcesUrl(path).toString() : QString());
        }
        return it.value();
    }

    QVariantMap tile(const QString& id, const QString& label, bool open, bool desktopOnly) {
        const QString icon = iconFor(label);
        return { { "id", id }, { "label", label }, { "icon", icon }, { "ownIcon", icon.isEmpty() ? QString() : label },
                 { "letter", QString() }, { "open", open }, { "desktopOnly", desktopOnly } };
    }

    // a script's own picture for its button, as an address Home may show, by the bar's rule (SystemToolbar's
    // drawIcon): a picture in the address itself, a file on this computer, or one of the app's resources. A web
    // address is never fetched for a button ("": the tile shows the label's first letter)
    QString scriptIcon(const QString& source) {
        if (source.isEmpty()) {
            return QString();
        }
        if (source.startsWith("data:")) {
            return source.startsWith("data:image/") && source.size() <= ICON_DATA_LIMIT ? source : QString();
        }
        const QUrl url(source);
        if (url.isLocalFile() || url.scheme() == "qrc") {
            return url.toString();
        }
        if (url.scheme().length() > 1) {
            return QString();
        }
        if (QFileInfo(source).isRelative()) {
            return PathUtils::resourcesUrl(source).toString();
        }
        return QUrl::fromLocalFile(source).toString();
    }

    // a tile for a button of one of the visitor's scripts: its own words (cut as a tab's label) and its own picture;
    // letter: what stands in for a picture Home can't show, the label's first letter or digit, upper case, "" when
    // it has none (mary, 11-26: as initials in a contacts list; then the plate is empty)
    QVariantMap scriptTile(const QString& id, const QVariantMap& properties) {
        const QString label = properties.value("text").toString().simplified().left(LABEL_LIMIT);
        QString letter;
        for (const QChar& character : label) {
            if (character.isLetterOrNumber()) {
                letter = character.toUpper();
                break;
            }
        }
        return { { "id", id }, { "label", label }, { "icon", scriptIcon(properties.value("icon").toString()) },
                 { "ownIcon", QString() }, { "letter", letter }, { "open", properties.value("isActive").toBool() },
                 { "desktopOnly", false } };
    }

    QList<TabletButtonProxy*> buttonsOf(TabletProxy* tablet) {
        QList<TabletButtonProxy*> result;
        QAbstractItemModel* model = tablet ? tablet->getButtons() : nullptr;
        for (int row = 0; model && row < model->rowCount(); row++) {
            if (auto proxy = model->data(model->index(row, 0), Qt::UserRole).value<TabletButtonProxy*>()) {
                result.append(proxy);
            }
        }
        return result;
    }

    QString buttonId(TabletButtonProxy* button) {
        return BUTTON_ID + button->getUuid().toString();
    }

    const QString HOUSE = "Home";
    const QString KEYBOARD = "Keyboard";   // the slot's keyboard button
    bool isOwnIcon(const QString& name) {
        if (name == HOUSE || name == KEYBOARD) {
            return true;
        }
        for (const Fixed& fixed : FIXED) {
            if (fixed.name == name) {
                return true;
            }
        }
        return false;
    }
}

ScreenHome::ScreenHome(Panels* panels) : QObject(panels), _panels(panels) {
    // only a panel that has a tile changes the list (its open mark): the console opening doesn't
    connect(panels, &Panels::openChanged, this, [this](const QString& name) {
        for (const Fixed& fixed : FIXED) {
            if (!fixed.desktopOnly && fixed.name == name && _panels->hasScreenSlot(name)) {
                queueRefresh();
                return;
            }
        }
    });
    _groups = build();   // (no tablet yet: Darkride's panels; the buttons come with setTablet, marked stale)
}

void ScreenHome::setTablet(TabletProxy* tablet) {
    if (tablet == _tablet) {
        return;
    }
    _tablet = tablet;
    if (tablet) {
        // a button added or removed (the list's only change signal: TabletButtonListModel resets)
        connect(tablet->getButtons(), &QAbstractItemModel::modelReset, this, [this]() {
            watchButtons();
            queueRefresh();
        });
    }
    watchButtons();
    queueRefresh();
}

void ScreenHome::watchButtons() {
    for (TabletButtonProxy* button : buttonsOf(_tablet)) {
        connect(button, &TabletButtonProxy::propertiesChanged, this, &ScreenHome::queueRefresh, Qt::UniqueConnection);
    }
}

void ScreenHome::queueRefresh() {
    // out of view (another page in front, the screen hidden, the headset off) nothing is built: a script may change
    // its button at any rate, on a ride too. The list is brought up to date as Home comes into view (setWatched)
    _stale = true;
    if (!_watched || _refreshQueued) {
        return;
    }
    _refreshQueued = true;
    QTimer::singleShot(0, this, [this]() {
        _refreshQueued = false;
        if (_watched && _stale) {
            refresh();
        }
    });
}

void ScreenHome::refresh() {
    _stale = false;
    // a button changes for many reasons the list doesn't show (its hover picture, its sort place): the page is told
    // only when what it draws differs
    const QVariantList now = build();
    if (now != _groups) {
        _groups = now;
        emit groupsChanged();
    }
}

void ScreenHome::setWatched(bool watched) {
    if (watched == _watched) {
        return;
    }
    _watched = watched;
    if (_watched && _stale) {
        refresh();   // at once: Home comes into view with the list as it is now
    }
}

QVariantList ScreenHome::build() const {
    // each button read once: who added it, its words, its light
    struct Button {
        TabletButtonProxy* proxy;
        QVariantMap properties;
        QString text;
    };
    QList<Button> buttons;
    for (TabletButtonProxy* proxy : buttonsOf(_tablet)) {
        const QVariantMap properties = proxy->getProperties();
        buttons.append({ proxy, properties, properties.value("text").toString() });
    }

    // Darkride's own first, in fixed places
    QVariantList own;
    for (const Fixed& fixed : FIXED) {
        if (fixed.desktopOnly) {
            own.append(tile(DESKTOP_ID + fixed.name, fixed.name, false, true));
        } else if (_panels->hasScreenSlot(fixed.name)) {
            own.append(tile(PANEL_ID + fixed.name, fixed.name, _panels->isOpen(fixed.name), false));
        } else {
            // the app's own button of that name; a visitor's script's button of the same name is not it
            for (const Button& button : buttons) {
                if (button.text == fixed.name && button.proxy->origin() == TabletButtonOrigin::APP) {
                    own.append(tile(buttonId(button.proxy), fixed.name, button.properties.value("isActive").toBool(),
                                    false));
                    break;
                }
            }
        }
    }
    QVariantList result { QVariantMap { { "own", true }, { "heading", QString() }, { "tiles", own } } };

    // then one group for each script the visitor runs, in the order the scripts' first buttons stand; the heading is
    // the app's (TabletButtonOrigin: the script's file name, or its host and file name), never the script's. A button
    // that is neither the app's nor a visitor's with a script to name is left out (none today)
    QStringList keys;
    QHash<QString, QVariantList> tiles;
    QHash<QString, QString> headings;
    for (const Button& button : buttons) {
        const QString key = button.proxy->groupKey();
        if (button.proxy->origin() != TabletButtonOrigin::VISITOR || key.isEmpty()) {
            continue;
        }
        if (!tiles.contains(key)) {
            keys.append(key);
            headings.insert(key, button.proxy->heading());
        }
        tiles[key].append(scriptTile(buttonId(button.proxy), button.properties));
    }
    for (const QString& key : keys) {
        result.append(QVariantMap { { "own", false }, { "heading", headings.value(key) }, { "tiles", tiles.value(key) } });
    }
    return result;
}

QString ScreenHome::icon(const QString& name, const QColor& color) const {
    if (!isOwnIcon(name) || !color.isValid()) {
        return QString();
    }
    const QString key = name + ' ' + color.name(QColor::HexArgb);
    auto it = _icons.constFind(key);
    if (it == _icons.constEnd()) {
        // the bar's icons are white strokes (icons/bar/*.svg): the same drawing with the colour in the white's place
        QString picture;
        QFile file(PathUtils::resourcesPath() + "icons/bar/" + name.toLower().replace(' ', '-') + ".svg");
        if (file.open(QFile::ReadOnly)) {
            QString drawing = QString::fromUtf8(file.readAll());
            drawing.replace("#ffffff", color.name(QColor::HexRgb), Qt::CaseInsensitive);
            if (color.alpha() < 255) {
                drawing.replace("<svg ", QString("<svg opacity=\"%1\" ").arg(color.alphaF()));
            }
            picture = "data:image/svg+xml;utf8," + QString::fromLatin1(QUrl::toPercentEncoding(drawing));
        }
        // the colour is the caller's to choose, so the answers kept are few: all dropped at the limit and made again
        // as asked for (a theme uses a handful)
        if (_icons.size() >= ICONS_KEPT) {
            _icons.clear();
        }
        it = _icons.insert(key, picture);
    }
    return it.value();
}

void ScreenHome::press(const QString& id) {
    for (const Fixed& fixed : FIXED) {
        if (fixed.desktopOnly && id == DESKTOP_ID + fixed.name) {
            qCDebug(interfaceapp) << "Home: a desktop-only tile pressed:" << fixed.name;
            setNotice(fixed.notice);
            return;
        }
        if (!fixed.desktopOnly && id == PANEL_ID + fixed.name && _panels->hasScreenSlot(fixed.name)) {
            qCDebug(interfaceapp) << "Home: opens the panel" << fixed.name;
            _panels->open(fixed.name);   // always open, never toggle: a tile of the panel under Home must not close it
            return;
        }
    }
    if (!id.startsWith(BUTTON_ID)) {
        return;
    }
    // a button's tile: only one the list shows now (so never one of the app's buttons that has no tile: the
    // microphone's, the menu's), found again by its own id among the buttons there are now
    bool shown = false;
    for (const QVariant& group : _groups) {
        for (const QVariant& tile : group.toMap().value("tiles").toList()) {
            shown = shown || tile.toMap().value("id").toString() == id;
        }
    }
    if (!shown) {
        return;
    }
    for (TabletButtonProxy* button : buttonsOf(_tablet)) {
        if (buttonId(button) == id) {
            qCDebug(interfaceapp) << "Home: presses a button of" << button->origin();   // never its words or address
            QPointer<TabletButtonProxy> weak(button);
            QTimer::singleShot(PRESS_DELAY_MS, this, [weak]() {
                if (weak) {
                    emit weak->clicked();
                }
            });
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
