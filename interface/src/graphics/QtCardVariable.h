//
//  QtCardVariable.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-25.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Windows with Qt 6 (master plan entry 63, the two-card laptop). Qt's Direct3D 11 start, and Qt's web engine after
//  it, take their graphics card from the environment variable QT_D3D_ADAPTER_INDEX: the card's place in Windows'
//  list of cards (IDXGIFactory1::EnumAdapters1 counted from 0). A start that chose Vulkan writes the 3D view's
//  card there, so the panels, the menus and the web pages are drawn on the card the view is on.
//
//  The variable is the process's, and child processes copy it. So what the launch had for it is SAVED before the
//  write and PUT BACK when this launch stops being a Vulkan one (the view could not start and the launch goes on
//  with OpenGL). The app never restarts itself, but the Windows updater's installer can open it again after a quit
//  (Restart to Update), and that installer copies this process's environment: so the pin is also PUT BACK at the end
//  of ~Application, right before the hand-over (ApplicationShutdown.cpp), and the next launch chooses its card as one
//  started by hand does.
//
//  Nothing here is Windows' own code, so the no-GPU unit test runs it everywhere; only Windows' start calls it.
//  Called from the main thread only. THAT IS NOT THE WHOLE OF IT, a named limit: the environment is the process's,
//  and Qt's lock covers Qt's own readers and writers only. The pin is written before the application object, with
//  the TLS warm-up joined first (main.cpp), so no other thread of ours runs then UNLESS that join gave up after its
//  15 s and the warm-up thread is still alive. The put-back runs in a live app with many threads. The updater's
//  put-back runs at the end of the quit, when few are left. A thread reading the environment through the C runtime
//  at that instant is the risk: narrow, a crash at worst, never a wrong card.
//
//  On Windows a variable cannot be set and empty (the C runtime's write of an empty text removes it), so a launch
//  that "had an empty text" reads there as a launch that had none, and is put back as none. Qt reads both the same.
//

#ifndef hifi_graphics_QtCardVariable_h
#define hifi_graphics_QtCardVariable_h

namespace graphics { namespace qtcard {

// The variable's name, in one place.
extern const char* const VARIABLE;

// Saves what the launch had (set or not, and its text), then writes the place. A place below 0 is REFUSED: nothing
// is saved, nothing is written, false. (Qt reads a missing or bad value as "the first card listed", which on a
// two-card laptop is the wrong card, silently: so Qt is never handed one by us.) A second pin keeps the FIRST
// save: what the launch had is never replaced by a value of ours.
bool pin(int place);

// Puts back what the launch had: its text, or no variable at all. Nothing when no pin stands. After it, no pin
// stands.
void putBack();

// A pin stands: pin() wrote and putBack() has not run since.
bool pinned();

} }

#endif // hifi_graphics_QtCardVariable_h
