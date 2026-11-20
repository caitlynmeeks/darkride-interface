//
//  GraphicsBackendChoice.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Which graphics backend this run was asked for, and what came of it. The client draws with OpenGL. Our own Vulkan
//  backend is compiled in and not selected: asking for Vulkan (--graphics-backend vulkan, or
//  DARKRIDE_GRAPHICS_BACKEND=vulkan) only looks for the system's Vulkan library and a GPU, says what it found in one
//  log line, and the client carries on with OpenGL. With nothing asked, chooseBackend returns at its first test: no
//  Vulkan library is opened and no code of the Vulkan libraries runs. There is no setting and no menu for this.
//
#ifndef hifi_GraphicsBackendChoice_h
#define hifi_GraphicsBackendChoice_h

#include <QtCore/QString>

namespace graphics {

// Once, from main(), after the single-instance check (a launch that only hands its address to a running client
// never probes) and before the Application exists. asked: ClientOptions::graphicsBackend.
void chooseBackend(const QString& asked);

// The one line every start-up log carries: "Graphics backend: OpenGL", or what a Vulkan probe found.
QString backendChoiceLine();

// A backend chosen in place of OpenGL could not start for the view (Application::initializeViewWithoutOpenGL): the
// launch carries on with OpenGL, and the line says so. Main thread, start-up. (No backend is chosen in this step:
// nothing calls it yet.)
void backendCouldNotStart();

}

#endif // hifi_GraphicsBackendChoice_h
