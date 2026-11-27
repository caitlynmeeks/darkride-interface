//
//  QuitCheckMenus.h
//  interface/src/ui
//
//  macOS: a quit first ends the tracking of any menu that is open (QuitCheckMac.mm). Its own small header, so that the
//  files including QuitCheck.h are not touched by it.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_QuitCheckMenus_h
#define hifi_QuitCheckMenus_h

#include <QtCore/QtGlobal>

#if defined(Q_OS_MACOS)
namespace quitcheck {
namespace mac {
// Every menu of the menu bar, and every submenu under them, told to end its tracking (AppKit's cancelTracking, as Qt's
// own dismiss of a native menu does). A menu still open when the app quits keeps the main thread in AppKit's menu loop,
// and Qt 6's event loop can't end under it: the quit would never finish. A menu that isn't tracking ignores it.
// Main thread. Returns how many menus were told.
int endMenuTracking();
}
}
#endif

#endif  // hifi_QuitCheckMenus_h
