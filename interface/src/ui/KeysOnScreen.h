//
//  KeysOnScreen.h
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  View > Show Keys on Screen (Caity's ask, 11-13, like Blender's Screen Keys; 1.1.5.1): the keys and mouse buttons
//  you press, as labels at the bottom centre of your own window, for whoever watches a stream, a recording or a
//  screen share. What the labels say and when: KeysOnScreenRow.h. The drawing: darkride/KeysOnScreen.qml.
//
//  Where the keys come from: the stream scripts receive (Controller's key, mouse and wheel signals), which the app
//  sends only after a web page in the world, the sign-in page and Build mode have had their turn; and Build mode's
//  own keys and clicks, which it hands here itself while it's on (editorTook). No event filter of its own.
//
//  TYPED TEXT IS NEVER DRAWN (security's rules, 11-29):
//  - nothing while the focused object takes text (a field in a panel, the overlay, a dialog, a web page's field: the
//    input method's own question, Qt::ImEnabled), asked for every event from every source; nothing at all while the
//    sign-in page shows; a web page in the world that holds the keyboard takes its keys before the stream;
//  - a quick run of letters typed into the 3D view shows "Typing" (KeysOnScreenRow.h);
//  - nothing is stored, logged or sent; the 2D layer that draws it is left out of Snap's pictures, and it's hidden
//    in a headset.
//  No script can turn it on, off or read it: the item is a plain action off the menu's table of named options, its
//  setting is under the private/ settings no network script reads or writes, and its object is on no script engine
//  and no shared QML context (only the row's own item sees it).
//
//  Cost (performance's read, team/performance/KEYS-ON-SCREEN-PERF-REVIEW.md): off, and in a headset, nothing is
//  connected and nothing is made. On, the signals are connected and the drawing is made at the first key; it
//  changes only on a key, a click or a label's own deadline.
//

#ifndef hifi_KeysOnScreen_h
#define hifi_KeysOnScreen_h

class QAction;
class QEvent;

namespace keysonscreen {

// Makes `action` the menu item and adds it to the menu it was made for (MenuWrapper::newAction: its parent is the
// real menu), then starts if the setting is on
void addItem(QAction* action);

// Build mode took this key press or release, mouse press or release, or wheel turn (Editor.cpp): shown as the
// stream's are, under the same rules. Called only by Build mode while it's on, for events it took.
void editorTook(QEvent* event);

}

#endif  // hifi_KeysOnScreen_h
