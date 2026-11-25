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
//  with OpenGL). The app never restarts itself: a launch either goes on in this process or ends.
//
//  Nothing here is Windows' own code, so the no-GPU unit test runs it everywhere; only Windows' start calls it.
//  The main thread's alone.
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
