//
//  WalkThroughWallsItem.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WalkThroughWallsItem.h"

#include <QAction>   // Qt 6 keeps it in QtGui, Qt 5 in QtWidgets

#include <ui/Menu.h>

namespace walkthroughwalls {

QAction* addItem(ui::Menu& menu, MenuWrapper* navigateMenu, const QString& name, const QKeySequence& shortcut,
                 bool ticked, const std::function<void(bool)>& handler) {
    QAction* action = menu.addCheckableActionToQMenuAndActionHash(navigateMenu, name, handler, shortcut, ticked);
    // Without this the menus would save the tick every few seconds and at quit, whatever turned collisions off at that
    // moment (sitting, a vehicle's seat, a script), and the next start would trigger the item from that saved tick.
    action->setProperty(ui::Menu::TICK_NOT_SAVED, true);
    return action;
}

}  // namespace walkthroughwalls
