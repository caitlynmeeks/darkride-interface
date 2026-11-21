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
#include <QtCore/QStringList>

namespace graphics {

// Once, from main(), after the single-instance check (a launch that only hands its address to a running client
// never probes) and before the Application exists. asked: ClientOptions::graphicsBackend.
void chooseBackend(const QString& asked);

// The one line every start-up log carries: "Graphics backend: OpenGL", or what a Vulkan probe found.
QString backendChoiceLine();

// THE FIRST STATEMENT OF main(), before any thread, child process or Qt object exists (the main thread). A build
// that can run Vulkan removes every environment variable whose name starts with VK_ or MVK_ (libraries/vk
// Environment.h: a loader's or a driver's steering is not the person's shell's to give, and the app's helper
// processes inherit what is left); the Vulkan library is opened only after this ran. The test shape
// (DARKRIDE_VULKAN_SDK_LOADER) removes nothing. A build that cannot run Vulkan does nothing here.
void clearVulkanEnvironment();

// What a build that can run Vulkan says about its start besides the "Graphics backend:" line: how many variables
// were removed, or that it is the test shape. None of them begins "Graphics backend:". Empty in a build that cannot
// run Vulkan. Said by chooseBackend, and again by the start-up once the log file exists.
QStringList startUpNotes();

// THE START-UP LINES' WORDS (pure text; in every build shape, so the unit test pins them). A log holds exactly ONE
// distinct "Graphics backend:" start-up line, and kits read it by its beginning (team/performance's backend-check.sh;
// the signed paper VULKAN-PRODUCT-STEP-1.md):
//   "Graphics backend: OpenGL"                       nothing asked
//   "Graphics backend: Vulkan, <GPU>, ..."           the view REALLY started on Vulkan; written only after that start;
//                                                    never ends in "OpenGL"
//   "Graphics backend: Vulkan asked, ... OpenGL"     every fall-back: asked, and the launch draws with OpenGL
// What the probe found and chose is NOT a "Graphics backend:" line: it is said once as "Graphics choice: ...", before
// the view's start, and the line above that follows it tells how the start went.
namespace lines {
// "Vulkan asked, <GPU>, driver <driver>, layers <layers>, probe <ms> ms; backend "<name>" chosen for the view"
QString chosen(const QString& gpu, const QString& driver, const QString& layers, const QString& probeMs, const QString& backend);
// "Graphics choice: <chosen>"
QString choice(const QString& chosen);
// "Graphics backend: Vulkan, <GPU>, driver <driver>, layers <layers>, probe <ms> ms; backend "<name>" started for the view"
QString started(const QString& gpu, const QString& driver, const QString& layers, const QString& probeMs, const QString& backend);
// "Graphics backend: <chosen>; <what happened>: OpenGL"
QString fellBack(const QString& chosen, const QString& whatHappened);
// "Graphics test shape: ..." (begins exactly so: a kit reads the prefix and treats the log as void for timing)
QString testShape();
// "Graphics environment: <n> VK_ or MVK_ variable(s) removed before the start" (the count only, never a name), and
// where the thread count was read (the Mac; threads > 0) ", <t> thread(s) in the process at that moment": 1 is the
// main thread alone
QString environmentCleared(int removed, int threads);
// "Graphics environment: the VK_ and MVK_ variables could not all be removed ...; Vulkan is not used in this run"
QString environmentNotCleared();
// "Graphics backend: Vulkan asked, the graphics card text asked for is not 1 to 64 plain characters; OpenGL"
QString cardTextRefused();
// "; card asked for by name: "<text>"": the end of the "Graphics choice:" line of a start that asked for a card
QString cardAskedFor(const QString& text);
}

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
