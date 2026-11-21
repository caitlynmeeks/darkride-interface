//
//  GraphicsBackendChoice.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Which graphics backend this run was asked for, and what came of it. Unless asked otherwise, and whenever what
//  was asked for cannot be had, the client draws with OpenGL.
//
//  A build that CAN run Vulkan (the top CMakeLists' DARKRIDE_VULKAN_BACKEND option, off by default) has our own Vulkan
//  backend compiled in. Asking for Vulkan (--graphics-backend vulkan, or DARKRIDE_GRAPHICS_BACKEND=vulkan) looks for
//  the system's Vulkan library and a GPU and says what it found in one log line; found, the 3D view's start tries
//  Vulkan first (the record in gpu/BackendChoice.h is filled here, the one place), and a start that fails leaves the
//  launch on OpenGL, said in the same line. With nothing asked, chooseBackend returns at its first test: no Vulkan
//  library is opened and no code of the Vulkan libraries runs.
//
//  A build that cannot (the option off: every build that ships until its platform's step) links neither Vulkan
//  library of ours and holds no code that opens one. Asking it for Vulkan, by the option or the variable, is refused
//  here with one fixed sentence to the terminal and the log, and the client carries on with OpenGL.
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
// launch carries on with OpenGL, and the line says so, with the stage and reason the backend gave. Main thread,
// start-up.
void backendCouldNotStart();

// The app's exit after a lost picture, with graphics::EXIT_CODE_AFTER_LOSS: asks the event loop to end and asks
// again four times a second until the shutdown has begun (Application::isShutdownBegun), because an exit asked while
// a start-up dialog's own loop runs ends only that loop. Every exit after a loss goes through here. Main thread only.
void exitAfterLoss();

}

#endif // hifi_GraphicsBackendChoice_h
