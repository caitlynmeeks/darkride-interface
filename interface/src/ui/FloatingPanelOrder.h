//
//  FloatingPanelOrder.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_FloatingPanelOrder_h
#define hifi_FloatingPanelOrder_h

class QDockWidget;
class QWidget;

// Which of the app's floating panels is in front. A floating panel is a tool window: it stays above the main window,
// and a click in the main window (a button on the bar) makes the main window the active one without changing which
// panel is in front. So "the panel is the active window" can't tell whether a bar button's second click should close
// its panel (it raised it again instead); the order in which the floating panels were last shown or used can.
namespace floatingpanelorder {

// Notes the panel as frontmost whenever it's shown or its window becomes active while floating (from now on; a panel
// already floating and shown is noted at once). Once per panel; again is harmless.
void follow(QDockWidget* panel);

// The panel is floating, shown, and the last one noted among the floating panels still shown. Closed and docked
// panels drop out, so closing the front panel leaves the one behind it in front.
bool isFrontmost(const QWidget* panel);

}  // namespace floatingpanelorder

#endif  // hifi_FloatingPanelOrder_h
