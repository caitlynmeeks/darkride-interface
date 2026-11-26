//
//  PanelPictures.h
//  libraries/qml/src/qml
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_qml_PanelPictures_h
#define hifi_qml_PanelPictures_h

#include <QtCore/QtGlobal>

namespace hifi { namespace qml {

// How this run's panels (the HUD, Web entities, every offscreen QML surface) hand their pictures to the 3D view.
//
// Every run but one: Qt Quick draws a panel with OpenGL into a GL texture the view samples (SharedObject.cpp).
// The one: the Mac with Qt 6 when the 3D view is drawn with Vulkan (master plan entry 61). There Qt Quick draws
// with Metal into shared surfaces (impl/MetalSurfaces.h) and the view imports them.
//
// ONE value says which, for the whole run. It is set at most once, by main(), together with
// QQuickWindow::setGraphicsApi(Metal), before the application object exists: so before any QQuickWindow, any panel
// surface and any thread that reads it. It is never set back. Every place that differs between the two ways tests
// panelsOnMetal(): one load of a global and one branch, no call, no once-guard, no environment read. Off the Mac and
// on Qt 5 the test is the constant false and the compiler removes the other way's code.
//
// The value is DEFINED once, in PanelPictures.cpp of this library. Nothing but setPanelsOnMetal() writes it.

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

extern bool panelsOnMetalValue;

inline bool panelsOnMetal() {
    return panelsOnMetalValue;
}

// Main thread, from main() only, BEFORE the application object is made. Called once the application object exists
// (so a QQuickWindow or a panel surface may exist and Qt Quick's graphics API may be in use), it writes one warning
// and changes nothing: the run keeps the way it has. The caller reads panelsOnMetal() afterwards and names Metal to
// Qt Quick only if it is true.
void setPanelsOnMetal();

#else

inline bool panelsOnMetal() {
    return false;
}

#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

// WINDOWS' TWIN (master plan entry 63): the run's ONE value when the 3D view is drawn with Vulkan on Windows with
// Qt 6: Qt Quick draws a panel with Direct3D 11 into shared textures (impl/D3D11Surfaces.h) and the view imports
// them. The same rules as the Mac's value above: set at most once, by main(), together with
// QQuickWindow::setGraphicsApi(Direct3D11) and the panels' graphics card (impl::setPanelsAdapter), before the
// application object exists; never set back; tested by one load and one branch. Declared on Windows + Qt 6 ONLY:
// every place that tests it is under the same guard, and no other build sees a line of this.
// THE VALUE IS THE PROGRAM'S OWN. On Windows our libraries are static, so a plug-in library that links this one (the
// headset plug-ins do) carries a copy of this value that nobody sets: it reads false there. That copy is never
// asked: the plug-ins make no panel surface, and what they call on the app's (its window, unfocusWindows, a warning
// box) passes none of the places that test the value. That is the whole reason: their input side loads and runs in
// a Vulkan run too. A plug-in that came to call a tested place (a panel's size, pause, picture) would need the value
// handed to it; it must not grow its own. A unit row lists the plug-ins' calls on the app's surfaces by source.
extern bool panelsOnDirect3DValue;

inline bool panelsOnDirect3D() {
    return panelsOnDirect3DValue;
}

// Main thread, from main() only, BEFORE the application object is made; called later it writes one warning and
// changes nothing.
void setPanelsOnDirect3D();

#endif

}}  // namespace hifi::qml

#endif
