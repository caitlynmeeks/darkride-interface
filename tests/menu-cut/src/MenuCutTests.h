//
//  MenuCutTests.h
//  tests/menu-cut/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MenuCutTests_h
#define hifi_MenuCutTests_h

#include <QtCore/QObject>

class MenuCutTests : public QObject {
    Q_OBJECT
private slots:
    // ONE test: the cut is made once in a run (a process), so every row reads the same cut menu bar
    void testEveryItemButQuit();
    // the closing dialog's own right-button menus (menucut::noContextMenus)
    void testNoContextMenus();
    // BY SOURCE (reads Editor.cpp's text, runs none of it): Build mode's guard stands before the one place the
    // editor's app-wide event filter is installed
    void testBuildModeStaysOffBySource();
};

#endif // hifi_MenuCutTests_h
