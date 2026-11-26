//
//  LossInputCut.h
//  interface/src/graphics
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  THE CUT after the picture is lost for good (a lost graphics device). From a loss on, the view shows a picture
//  that no longer changes: nothing a person does may reach the world or the app (a click on a button they cannot
//  see, a key that drives a vehicle, a docked panel, a shortcut). ONE event filter on THE APPLICATION OBJECT,
//  installed AT the loss and never before (installed last, so asked first), for the rest of the run: it is asked for
//  every event of every object on the main thread, whatever window it is in (the view, a docked panel's own window,
//  a Qt dock, a menu, a QShortcut, a window made after the loss). It takes the pointer, wheel, touch, tablet,
//  gesture, key, shortcut, text-input, context-menu, drag-and-drop and open-this-address events; everything else
//  passes (timers, queued calls, the quit, resize, focus, close, paint).
//
//  THE ONE EXCEPTION is the closing dialog, known by its own object and nothing else (never a name, a title or a
//  property): the dialog handed to dialogIs, held in a guarded pointer and looked at when each event arrives. An
//  event passes when its receiver is that dialog's own window object, or a widget whose top-level window is that
//  dialog. No dialog handed over, or one that has gone = nothing passes.
//
//  Plain Qt (Core, Gui, Widgets) and nothing of the app, so tests/loss-input-cut compiles this file as it is. The
//  app's one caller is graphics/GraphicsBackendChoice.cpp (the loss's handler; graphics::lossDialogIs and
//  graphics::inputCutAfterLoss pass through to here). It is never undone: install only where the app does not go
//  on. No signal, no slot, no property, nothing a script can find.
//
//  NOTHING ELSE may install a filter on the application object after a loss: Qt asks the filter installed last
//  first, so a later one would see each event before this one takes it. The app has two other such installs, both
//  made before a loss can matter: the application's own at start-up, and Build mode's when it is first switched on,
//  which is why Build mode is not switched on after a loss (Editor::setActive). tests/loss-input-cut lists the
//  installs on the application object by source: a new one stops that row until it is ruled here.
//

#ifndef hifi_LossInputCut_h
#define hifi_LossInputCut_h

class QCoreApplication;
class QDialog;

namespace losscut {

// Installs the filter on `app`, once a run. True when THIS call installed it (the caller then cuts the menus, once);
// false for no app and for every later call. The main thread only.
bool install(QCoreApplication* app);

// Whether the filter is installed: false before install, true from it to the end of the run. Any thread.
bool isOn();

// The closing dialog: the one object whose input still arrives. A later call replaces the earlier dialog; null, or a
// dialog that has been destroyed, lets nothing through. May be called before or after install. The main thread only.
void dialogIs(QDialog* dialog);

}   // namespace losscut

#endif // hifi_LossInputCut_h
