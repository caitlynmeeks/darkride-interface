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
//  backend compiled in. Asking for Vulkan (--graphics-backend vulkan, or DARKRIDE_GRAPHICS_BACKEND=vulkan; or, on a
//  platform whose panels and menus are drawn in Vulkan, the Vulkan checkbox) looks for the system's Vulkan library
//  and a GPU and says what it found in one log line; found, the 3D view's start tries Vulkan first (the record in
//  gpu/BackendChoice.h is filled here, the one place). A start that fails leaves the launch on OpenGL, said in the
//  same line, or, where this launch's panels are no longer OpenGL's (the Mac), ends the launch. Who asked, what is
//  stored and said, and when the start mark is cleared: the rules of graphics/VulkanStartDecision.h. With nothing
//  asked and nothing ticked no Vulkan library is opened and no code of the Vulkan libraries runs.
//
//  A build that cannot (the option off: every build that ships until its platform's step) links neither Vulkan
//  library of ours and holds no code that opens one. Asking it for Vulkan, by the option or the variable, is refused
//  here with one fixed sentence to the terminal and the log, and the client carries on with OpenGL.
//
#ifndef hifi_GraphicsBackendChoice_h
#define hifi_GraphicsBackendChoice_h

#include <cstdint>

#include <QtCore/QString>
#include <QtCore/QStringList>

class QDialog;

namespace graphics {

// Once, from main(), after the single-instance check (a launch that only hands its address to a running client
// never probes) and before the Application exists. asked: ClientOptions::graphicsBackend. beforeProbe: called once,
// right before the Vulkan library is first opened, ONLY for a start asked by the Vulkan checkbox (main.cpp hands in
// the Windows join of its TLS warm-up); may be null.
void chooseBackend(const QString& asked, void (*beforeProbe)() = nullptr);

// THE START'S WATCH (graphics/VulkanStartDecision.h, StartWatch), the application's two lines. Main thread. Each
// is one test and a return with OpenGL, and an empty function in a build with no Vulkan backend compiled in.
// worldPresented: the arrival gate. At the first arrival of a run the watch's timer is stopped and deleted; for a
// start asked by the checkbox whose mark is not cleared yet, ONE single shot is left to fire once, within five
// seconds (two loads and at most an unwaited clear of the mark). Later arrivals, and false: one pointer test.
// quit: Application::onAboutToQuit, after its first line: the watch's timers go, and the mark is cleared (unwaited,
// written by the quit's own settings save) only by the rules' quit().
void startWatchWorldPresented(bool presented);
void startWatchQuit();

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Windows (master plan entry 63). The place of the 3D view's graphics card in Windows' list of cards
// (IDXGIFactory1::EnumAdapters1 counted from 0) and the card's id, for main's one start block. False unless this
// launch chose Vulkan AND the probe found the panels drawable on that card; then the place is 0 or more. Main thread.
bool panelsCard(int& listPlace, uint32_t& luidLow, int32_t& luidHigh);

// Windows (entry 63, N5c). VULKAN IS GIVEN UP BEFORE THE VIEW: for main's one start block ONLY, when the view's card
// could not be named for the panels. START-ONLY: main thread, before the application object, so before any Qt
// object, panel, view or frame; called later (an application object exists) or with the panels already switched
// (hifi::qml::panelsOnDirect3D()) it writes one critical line and changes nothing. What it does is the "goes on
// with OpenGL" path of a view that could not start cleanly, by that path's own function and its one saved write
// (no settings handle of its own): the card given to Qt is put back, a start asked by the checkbox is unticked and
// its mark cleared, the CouldNotStart notice is kept for the app; then the record is emptied and the one
// "Graphics backend: ...: OpenGL" line is written. `why`: a fixed text of ours for that line, never a card's or a
// driver's words. Nothing if this launch did not choose Vulkan.
void vulkanGivenUpBeforeTheView(const char* why);
#endif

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

// The closing dialog after a lost picture: the ONE object whose input still arrives from the loss on. The dialog's
// own code (ui/VulkanMenuItem.cpp) calls this just before it shows a closing dialog, and for nothing else. Kept as a
// guarded pointer: a dialog that has gone lets nothing through. Main thread only; a no-op in a build without the
// setting.
void lossDialogIs(QDialog* dialog);

// Whether the input cut after a lost picture is on: true from the moment the app-wide filter is installed to the end
// of the run, false before and always false in a build without the setting. From then on no question can be put to
// a person but the closing dialog (editor-ui's quit check asks nothing once this is true). Main thread only.
bool inputCutAfterLoss();

// Pipeline build-ahead (entry 57; gpu/BuildAhead.h), the application's three lines. Each is one test and a return
// where the backend does not build ahead (OpenGL): no list, no timer, no line; and an empty function in a build
// with no Vulkan backend compiled in.
//
// startBuildAhead: once, on the main thread, right after the render engine is built. It names the MAIN VIEW's drain
// job to the list (List::setDrainOwner with the address of the job's config object, found by the job's full path:
// every view's task carries such a job and only this one may drain) and says so in one line either way; then it starts the "a ride is in view" timer: four times a second
// the function given is called and its answer stored in the list's flag (the call and one store, no line).
// In a build with the Use Vulkan setting it also starts the "shaders show plain" timer: once a second, one read of
// the backend's count of shaders drawn plain in place of a builder's code (gpu::vk::textShaderCounts, an atomic),
// handed to VulkanNotices::noteShadersDrawnPlain only when it has grown. Main thread; nothing per frame.
// (Whether the main view draws forward is not said at the start: the switch still holds its built value there.)
// worldPresented: the arrival gate, false as well as true. On true it also writes ONE line an arrival: the main
// view draws forward now, or (a warning) it does not, so nothing is built ahead: one read of the switch's branch,
// fixed words and the branch number only. (The list's "presented" is the one source of the drain's
// take size, the budget's rule and the ride rule; a second arrival must put it back to false).
// endBuildAhead: the end, in this order: the timers are stopped and deleted, THEN the list is closed (every Pipeline
// it holds is let go). Called by the shutdown before the entities go and long before the backend and its device,
// and wherever the start-up record is emptied. Safe to call twice and with nothing started.
void startBuildAhead(bool (*rideInView)());
void buildAheadWorldPresented(bool presented);
void endBuildAhead();
// THE HOLD (entry 57 commit 6; gpu::buildahead::ArrivalHold). Main thread, the arrival gate's alone.
// arrivalReady: asked by the gate when its other conditions are met, LAST. True at once with OpenGL (one pointer
// read) and whenever nothing waits to be built. Otherwise the loading screen stays while the pipelines asked before
// that moment are built, never past the gate's own ceiling (the caller says when that has passed) nor 5 s. ONE line
// an arrival that was held, when the hold ends: "held the arrival X ms, N built, M left at the ceiling, asked after
// the hold began K" (counts only).
// newWorld: where the old world's content has just gone, before the new world's arrives: the list lets go of every
// pair it held and its count starts again (List::newVisit); a hold is forgotten.
// traceText: for the arrival trace's line (TIVOLI_ARRIVAL_TRACE only): " buildAhead=waiting/handed/done", or nothing.
// holding: a hold has begun in this arrival and has not ended (false with OpenGL: one pointer read). The gate reads
// it FIRST and, while it is true, does not run its texture test again (servers, 11-22): that test keeps state on
// every call, so the texture gate opens once, its reason and counters stay as they were when it opened, and the
// hold alone decides from there, bounded by its own 5 s and the gate's ceiling.
// arrivalPassedOver: the gate was passed WITHOUT asking the hold (Show me now, the loading time limit, no loading
// screen). A hold that has begun and not ended ends here and its one line is written, with "; ended by the gate,
// which was passed without it" (performance, 11-22). With OpenGL, or no hold begun: one pointer read, nothing more.
bool buildAheadArrivalReady(bool gateCeilingPassed);
void buildAheadArrivalPassedOver();
bool buildAheadHolding();
void buildAheadNewWorld();
QString buildAheadTraceText();

}

#endif // hifi_GraphicsBackendChoice_h
