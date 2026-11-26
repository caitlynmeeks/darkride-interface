//
//  FocusClick.h
//  interface/src/ui
//
//  The click that brings Darkride to the front only brings it to the front. When the app was behind another app and a
//  left click on the 3D view makes it the active one, nothing in the world acts on that click (nor Build mode's tools):
//  the next click does. The app's own controls act on the first click as always: the bar, the menus and the docked
//  panels are not the view, and a panel, card or popup the app draws in the view is let through. A right-button press
//  goes through too (a camera drag starts at once). Moving inside the app (from Chat, a panel or a text field to the
//  view) is not coming to the front: those clicks act. The same on every system, no setting, nothing shown.
//  A window a world put in the view (a world's script's box, a page a world's script opened in the desktop tablet) waits
//  like the world. A tap on a touchscreen isn't covered yet.
//
//  Two more things the same filter keeps right. A mouse button let go where the view never heard of it (behind another
//  app, outside the window) is no longer held by the camera: at the next move with no button down, the camera's device
//  forgets it. And a double press over a window drawn in the view stays with that window; the world behind it doesn't
//  hear it.
//
//  Costs nothing per frame: one line at each change of the app's state, a look at each mouse press on the view, and
//  at each move with no button down a look at the three mouse buttons the camera's device may hold.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_FocusClick_h
#define hifi_FocusClick_h

class QWidget;

namespace focusclick {

// At the start, on the main thread, after the 3D view's widget exists.
void install(QWidget* view);

}

#endif // hifi_FocusClick_h
