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

}}  // namespace hifi::qml

#endif
