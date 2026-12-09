//
//  ForwardOnlyView.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-12-09.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The render method a view is drawn with, where the graphics backend of this run has only the forward renderer.
//  The deferred renderer draws with OpenGL alone: on another backend its view is black. So the method a person
//  chose (Settings > Displays > Renderer, the Developer menu's item, a script) is kept and stored as it is, and
//  the method APPLIED to the render tasks is forward for as long as such a backend draws the view. With OpenGL the
//  two are the same.
//

#ifndef hifi_graphics_ForwardOnlyView_h
#define hifi_graphics_ForwardOnlyView_h

#include <gpu/BackendChoice.h>

namespace graphics {

// The rule alone: the method to apply for a chosen one. `forward` is the forward method's number.
inline int appliedRenderMethod(int chosen, bool forwardOnly, int forward) {
    return forwardOnly ? forward : chosen;
}

// Whether this run's view is drawn by a backend that has only the forward renderer. True when another backend than
// OpenGL was chosen at start-up and has not been given up: the process's backend record is filled then, and it is
// emptied when that backend's start fails and the view starts on OpenGL (gpu/BackendChoice.h). The view starts
// before the settings are loaded, so from the first load of the render method to the quit the answer is the same.
// One test of a kept value: nothing is read from disk. Main thread. Plain C++: no slot, no property, nothing a
// script or a page can read or set.
inline bool viewDrawsForwardOnly() {
    return static_cast<bool>(gpu::backendChoice().startBackend);
}

}   // namespace graphics

#endif   // hifi_graphics_ForwardOnlyView_h
