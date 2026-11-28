//
//  ScreenPageNames.h
//  interface/src/ui
//
//  What the VR screen's slots say is in front of them, for the keyboard panel's "Typing in ..." line: the decisions
//  alone, with no window, no QML and no app, so a unit test can call them (tests/screen-page-names). Panels sets the
//  slots' pageName, pageFromWorld and pageWorld from these; nothing here comes from text a page or a world wrote.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScreenPageNames_h
#define hifi_ScreenPageNames_h

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

namespace ScreenPageNames {

inline const QString HOME = QStringLiteral("Home");
inline const QString TABLET = QStringLiteral("Tablet");   // the tablet's tab: a script's page or a world's
// the screen type the tablet's own QML reports for a page a world's script opened (TabletRoot.qml, WindowRoot.qml:
// set from ScriptCaller::isWorld() on the calling thread, never by the page)
inline const QString WORLD_WEB = QStringLiteral("WorldWeb");

// The slot's pageName: Darkride's own name of the page in front, only ever one from the app's own table (its panels'
// names, "Home", "Tablet"); anything else, a page's own title included, is "".
inline QString pageName(const QString& front, const QStringList& panels) {
    return front == HOME || front == TABLET || panels.contains(front) ? front : QString();
}

// The tablet's page is a world's: by the screen type the tablet reported with it.
inline bool tabletPageIsWorlds(const QString& screenType) {
    return screenType == WORLD_WEB;
}

// The slot's pageFromWorld: the page in front is one a world's script opened (only the tablet's tab can hold one).
inline bool pageFromWorld(const QString& front, bool tabletPageIsWorlds) {
    return front == TABLET && tabletPageIsWorlds;
}

// One dialog over the middle slot: showing or not, and the world the app marked it with as it made it for a world's
// script ("" for the app's and the visitor's own).
struct Dialog {
    bool visible;
    QString world;
};

// The slot's pageWorld: the mark of the newest showing dialog a world asked for, "" with none. Not "" means the
// typing goes to a world's dialog whatever page is under it; the line never shows this text.
inline QString dialogsWorld(const QList<Dialog>& oldestFirst) {
    QString world;
    for (const Dialog& dialog : oldestFirst) {
        if (dialog.visible && !dialog.world.isEmpty()) {
            world = dialog.world;
        }
    }
    return world;
}

}

#endif // hifi_ScreenPageNames_h
