//
//  PanelsSharedWithView.h
//  libraries/qml/src/qml
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_qml_PanelsSharedWithView_h
#define hifi_qml_PanelsSharedWithView_h

#include "PanelPictures.h"

namespace hifi { namespace qml {

// ONE QUESTION FOR EITHER SYSTEM: does this run's Qt Quick draw the panels into pictures it SHARES with a 3D view
// drawn with Vulkan (PanelPictures.h: Metal's shared surfaces on the Mac, master plan entry 61; Direct3D 11's shared
// textures on Windows, entry 63), in place of OpenGL textures?
//
// It is PanelPictures.h's value of the system the build is for and nothing else: no value of its own, no member, no
// virtual, no call. The Mac with Qt 6: panelsOnMetal(). Windows with Qt 6: panelsOnDirect3D(). Every other build:
// the constant false, and the compiler removes the other way's code.
//
// FOR THE START-UP'S AND THE NOTICES' CODE ONLY, where both systems do the same thing with the answer (which start
// rules apply, whether a Web entity's renderer is given its start function). A place whose lines differ by system,
// and every place in a file of the frozen lists, tests its own system's value in its own block (the twins rule).
inline bool panelsSharedWithView() {
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return panelsOnMetal();
#elif defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return panelsOnDirect3D();
#else
    return false;
#endif
}

}}  // namespace hifi::qml

#endif
