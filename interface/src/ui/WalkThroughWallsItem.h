//
//  WalkThroughWallsItem.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Navigate > Walk Through Walls, made apart from the app's menus so its test can make the same item in a menu of its
//  own. Walking through walls lasts until the person quits: the item's tick is never saved, so every start begins
//  with walls solid. A seat, a vehicle or a script turns the avatar's collisions off for a while and the tick follows
//  them; a saved tick brought walk-through back at the next start.
//
#ifndef hifi_WalkThroughWallsItem_h
#define hifi_WalkThroughWallsItem_h

#include <functional>

#include <QtCore/QString>
#include <QtGui/QKeySequence>

class MenuWrapper;
class QAction;
namespace ui {
class Menu;
}

namespace walkthroughwalls {

// Adds the item to `navigateMenu` under `name`, ticked as `ticked`, with `handler` on a person's click or its
// shortcut (QAction::triggered: never a setChecked from code), and keeps its tick out of the saved settings. Returns
// the item.
QAction* addItem(ui::Menu& menu, MenuWrapper* navigateMenu, const QString& name, const QKeySequence& shortcut,
                 bool ticked, const std::function<void(bool)>& handler);

}  // namespace walkthroughwalls

#endif  // hifi_WalkThroughWallsItem_h
