//
//  MenuCut.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The menus after the picture is lost for good (a lost graphics device): the view shows a picture that no longer
//  changes and the app is about to close, so nothing in a menu may act any more, by a click or by its shortcut.
//  Every item under the menu bar is disabled for the rest of the run, EXCEPT Quit (the item with Qt's quit role), so
//  the person can still close the app from the menu or by its shortcut. A menu's own title stays enabled: on Windows
//  and Linux it is the way to Quit, and every item inside it is disabled. Items added later, and items something
//  enables again (a script's Menu calls), are disabled as they come. A disabled item has no shortcut, on every
//  platform, and on macOS the system's menu bar greys it: no event filter reaches that bar, so this is the cut there.
//
//  Plain Qt Widgets, the main thread only. It is never undone: call it only where the app does not go on.
//  This is about what a person can press. A trigger() called in code on a disabled item (a script's Menu call) does
//  nothing either: Qt ignores it, with no signal and no change of tick (a row in tests/menu-cut). An item is kept
//  only by Qt's quit role, never by its name: one a script adds named "Quit" is disabled like the rest.
//

#ifndef hifi_MenuCut_h
#define hifi_MenuCut_h

class QMenuBar;

namespace menucut {

// Disables every item under `menuBar` but Quit, now and for the rest of the run. A second call does nothing.
void cutAllButQuit(QMenuBar* menuBar);

// Whether cutAllButQuit has been called in this run.
bool isCut();

}   // namespace menucut

#endif // hifi_MenuCut_h
