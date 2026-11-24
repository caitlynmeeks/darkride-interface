//
//  PanelPictures.cpp
//  libraries/qml/src/qml
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PanelPictures.h"

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#include <QtCore/QCoreApplication>

#include "Logging.h"

namespace hifi { namespace qml {

// The one definition (PanelPictures.h). A plain bool: written once on the main thread before the application object
// and so before any second reader; read-only from then on.
bool panelsOnMetalValue = false;

void setPanelsOnMetal() {
    // No QWindow, and so no QQuickWindow and no panel surface, can be made before the application object: its
    // absence is the proof that Qt Quick's graphics API is still free to name.
    if (QCoreApplication::instance()) {
        qCWarning(qmlLogging) << "Panels on Metal asked after the application object was made; not changed, panels stay as they are";
        return;
    }
    panelsOnMetalValue = true;
}

}}  // namespace hifi::qml

#endif
