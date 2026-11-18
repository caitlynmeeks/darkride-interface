//
//  WorldHoverCursor.h
//  interface/src/ui
//
//  The system's pointing hand over a thing in a world that answers a click. A world's script says what the pointer is
//  on by keeping it in its Selection list "worldHover" (the list that also gives the thing its hover glow); while any
//  world's "worldHover" list holds something and the pointer is over the 3D view, the window's cursor is the pointing
//  hand (WindowCursor::setWorldHover). The arrow is back when the list empties or goes with its world, in Build mode,
//  when the pointer leaves the view or is over one of the app's panels in the view, and while the right mouse button
//  is held (a camera drag). A web page's own cursor wins over the hand (WindowCursor). Nothing changes where the
//  system cursor is hidden (a headset, the reticle, mouse look). Costs nothing while no list holds anything: the mouse
//  is watched (an event filter on the view) only while one does.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WorldHoverCursor_h
#define hifi_WorldHoverCursor_h

class QWidget;

namespace worldhovercursor {

// At the start, on the main thread, after the 3D view's widget exists.
void install(QWidget* view);

}

#endif // hifi_WorldHoverCursor_h
