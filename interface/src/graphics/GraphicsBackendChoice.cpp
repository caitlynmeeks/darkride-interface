//
//  GraphicsBackendChoice.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See GraphicsBackendChoice.h.
//
#include "GraphicsBackendChoice.h"

#ifndef DARKRIDE_VULKAN_BACKEND
#error "DARKRIDE_VULKAN_BACKEND is defined as 0 or 1 by interface/CMakeLists.txt"
#endif
#ifndef DARKRIDE_VULKAN_SDK_LOADER
#error "DARKRIDE_VULKAN_SDK_LOADER is defined as 0 or 1 by interface/CMakeLists.txt"
#endif
#if DARKRIDE_VULKAN_SDK_LOADER && !DARKRIDE_VULKAN_BACKEND
#error "DARKRIDE_VULKAN_SDK_LOADER=1 needs DARKRIDE_VULKAN_BACKEND=1 (the top CMakeLists refuses the pair too)"
#endif

#include <QtCore/QDebug>
#include <QtCore/QElapsedTimer>
#include <QtCore/QStringList>

#if DARKRIDE_VULKAN_BACKEND
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <AudioClient.h>
#include <DependencyManager.h>
#include <gl/GLWidget.h>
#include <VehicleSimulation.h>

#include "Application.h"
#include "ClientOptions.h"
#include "VulkanSetting.h"

#include <gpu/BackendChoice.h>
#include <gpu/BuildAhead.h>
#include <render/Engine.h>
#include <plugins/Forward.h>
#include <display-plugins-vk/VulkanDisplayPlugin.h>
#include <vk/Environment.h>
#include <vk/CardChoice.h>
#include <vk/Loader.h>
#include <gpu/vk/VKCompiledIn.h>
#if DARKRIDE_VULKAN_BACKEND && DARKRIDE_VULKAN_SETTING
#include <gpu/vk/VKShader.h>   // textShaderCounts: the shaders drawn plain in place of a builder's code
#endif

// the OpenGL display plugins (libraries/display-plugins/src/display-plugins/DisplayPlugin.cpp)
extern DisplayPluginList getDisplayPlugins();
#else
#include <cstdio>
#include <QtCore/QCoreApplication>
#endif

// The build option "this build can run Vulkan", written into the program file in BOTH states (as VulkanSetting.cpp
// does for the setting's option), so the package step reads a positive answer either way and refuses a program that
// shows neither. Nothing reads it while the app runs.
extern "C" {
#if defined(_MSC_VER)
#pragma comment(linker, "/include:darkrideBuildSwitchVulkanBackend")
extern const char darkrideBuildSwitchVulkanBackend[];
#if DARKRIDE_VULKAN_BACKEND
const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=1";
#else
const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=0";
#endif
#else
extern const char darkrideBuildSwitchVulkanBackend[];
#if DARKRIDE_VULKAN_BACKEND
__attribute__((used)) const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=1";
#else
__attribute__((used)) const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=0";
#endif
#endif
}

// The same for the Vulkan TEST SHAPE (the top CMakeLists' DARKRIDE_VULKAN_SDK_LOADER option): in the program file in
// BOTH states and in every build shape, so the package step reads a positive "=0" and refuses "=1" or neither.
extern "C" {
#if defined(_MSC_VER)
#pragma comment(linker, "/include:darkrideBuildSwitchVulkanSdkLoader")
extern const char darkrideBuildSwitchVulkanSdkLoader[];
#if DARKRIDE_VULKAN_SDK_LOADER
const char darkrideBuildSwitchVulkanSdkLoader[] = "DARKRIDE-BUILD-SWITCH VULKAN_SDK_LOADER=1";
#else
const char darkrideBuildSwitchVulkanSdkLoader[] = "DARKRIDE-BUILD-SWITCH VULKAN_SDK_LOADER=0";
#endif
#else
extern const char darkrideBuildSwitchVulkanSdkLoader[];
#if DARKRIDE_VULKAN_SDK_LOADER
__attribute__((used)) const char darkrideBuildSwitchVulkanSdkLoader[] = "DARKRIDE-BUILD-SWITCH VULKAN_SDK_LOADER=1";
#else
__attribute__((used)) const char darkrideBuildSwitchVulkanSdkLoader[] = "DARKRIDE-BUILD-SWITCH VULKAN_SDK_LOADER=0";
#endif
#endif
}

namespace {

QString& choiceLine() {
    static QString line = QStringLiteral("Graphics backend: OpenGL");   // made at the first call, never at launch
    return line;
}

#if DARKRIDE_VULKAN_BACKEND
// the line a good start writes (lines::started), made at the choice from what the probe found
QString& startedLine() {
    static QString line;
    return line;
}
#endif

// what the probe found and chose (lines::chosen), kept for the line the view's start writes; empty until a choice
QString& chosenText() {
    static QString text;
    return text;
}

// where and why a chosen backend's start for the view failed ("at <stage>: <reason>"); empty when none has
QString& startError() {
    static QString error;
    return error;
}

#if DARKRIDE_VULKAN_BACKEND

// The three functions chooseBackend puts into the record (gpu/BackendChoice.h) when Vulkan was asked for and found.
// Main thread, start-up, each once.

bool viewStarted = false;

// ---- A LOST PICTURE (gpu/BackendChoice.h, viewLost; VulkanDisplayPlugin.h) ----

static_assert(graphics::EXIT_CODE_AFTER_LOSS == gpu::ViewLoss::EXIT_CODE, "one exit code after a loss, on both sides of the record");

// The card and the driver as the start's probe named them (chooseBackend), for a loss's details. Main thread.
QString& probedCard() {
    static QString card;
    return card;
}
QString& probedDriver() {
    static QString driver;
    return driver;
}

// NO PERSON AT THIS START: the start had --testScript (the parsed record's testScript, ClientOptions.cpp, read ONCE,
// in chooseBackend, where the record's slots are filled; argv is never looked at again). Written there, before the
// Application exists and before any thread that reads it; nothing changes it afterwards. Such a client closes at
// once after a loss: nobody is there to press a dialog's button, and a kit must end by itself.
bool unattendedStart = false;

// THE CUT. From a loss on, the view shows a picture that no longer changes: nothing a person does to it may reach the
// world (a click on a button they cannot see, a key that drives a vehicle). An event filter on THE VIEW'S WIDGET
// ONLY, installed by the loss's handler below (installed last, so asked first), for the rest of the run. It takes
// that widget's pointer, wheel, touch, gesture, key, shortcut, text-input, context-menu and drag-and-drop events;
// everything else passes (resize, focus, close, paint, the window's own changes). The closing dialog and the
// "Saving your terrain" notice are other objects, so they get their events as always. No signal, no slot, nothing
// a script can find.
class ViewInputCut : public QObject {
public:
    explicit ViewInputCut(QObject* parent) : QObject(parent) {}

    bool eventFilter(QObject*, QEvent* event) override {
        switch (event->type()) {
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
            case QEvent::MouseButtonDblClick:
            case QEvent::MouseMove:
            case QEvent::Wheel:
            case QEvent::TouchBegin:
            case QEvent::TouchUpdate:
            case QEvent::TouchEnd:
            case QEvent::TouchCancel:
            case QEvent::TabletPress:
            case QEvent::TabletMove:
            case QEvent::TabletRelease:
            case QEvent::NativeGesture:
            case QEvent::Gesture:
            case QEvent::GestureOverride:
            case QEvent::KeyPress:
            case QEvent::KeyRelease:
            case QEvent::ShortcutOverride:
            case QEvent::InputMethod:
            case QEvent::ContextMenu:
            case QEvent::DragEnter:
            case QEvent::DragMove:
            case QEvent::DragLeave:
            case QEvent::Drop:
                event->accept();   // taken: it goes no further (a drag is thereby refused)
                return true;
            default:
                return false;
        }
    }
};

// The app closes by itself after a loss, with ONE fixed line saying why (to the log and, flushed, to the terminal):
// the usual shutdown through the event loop's end, with the loss's exit code. The usual shutdown asks nothing of
// Vulkan (VulkanDisplayPlugin.h, "A LOST PICTURE"). `why` is one of this file's fixed strings.
const char* const CLOSE_AT_ONCE_LINE_PREFIX = "Graphics backend: the picture was lost with Vulkan; Darkride closes now";

void closeAtOnce(const char* why) {
    qCritical().noquote().nospace() << CLOSE_AT_ONCE_LINE_PREFIX << " (" << why << "; exit code "
                                    << graphics::EXIT_CODE_AFTER_LOSS << ")";
    fprintf(stderr, "%s (%s; exit code %d)\n", CLOSE_AT_ONCE_LINE_PREFIX, why, graphics::EXIT_CODE_AFTER_LOSS);
    fflush(stderr);
    graphics::exitAfterLoss();
}

// THE LOSS, ON THE MAIN THREAD (the one queued call of viewLost below; at most once in a process). In this order:
//  1. the setting is unticked and SAVED (a build with the setting), before anything a person sees and before any exit;
//  1a. a vehicle this client drives is told its driver has let go (entry 54): it brakes, whatever follows;
//  2. the ways the app closes at once: it is closing already; a build with no closing dialog (the setting is not in
//     it: no setting was read, so none is unticked, and nobody outside the team has such a build); no person at this
//     start; nothing connected to the loss's signal;
//  3. the cut on the view's widget, THEN whatever is held is let go by the calls a focus loss makes (a held key
//     would otherwise drive on: its release can no longer arrive);
//  4. the microphone is silenced for the rest of this run (the audio client's own mute, asked on its thread; NOT the
//     saved mute setting, which the next start reads unchanged), and the fact noted for the dialog's line;
//  5. the kind's signal, to the closing dialog (ui/VulkanMenuItem), whose button saves the terrain and ends the app
//     with graphics::EXIT_CODE_AFTER_LOSS.
// Nothing here waits for the GPU, and nothing here is asked of it.
//
// A LOSS DURING START-UP. The queued call can be delivered before the app's event loop runs (start-up code that
// lets events through while the Application is still being made). Then QCoreApplication::exit would do nothing (it
// ends a loop that runs; the app would stay up with a lost picture and nobody told), and the closing dialog's
// receiver is not connected yet. So step 1 is done at once, and the rest waits, asked again every 50 ms on a
// timer of the main thread, until the loop runs: by then start-up has connected the receiver, and an exit ends
// the app.
void afterTheUntick(const gpu::ViewLoss& loss);

void viewLostOnMain(const gpu::ViewLoss& loss) {
#if DARKRIDE_VULKAN_SETTING
    graphics::untickVulkanSettingAndSave();
#endif
    afterTheUntick(loss);
}

void afterTheUntick(const gpu::ViewLoss& loss) {
    if (QThread::currentThread()->loopLevel() == 0) {
        static const int ASK_AGAIN_MS = 50;
        const gpu::ViewLoss copy = loss;
        QTimer::singleShot(ASK_AGAIN_MS, qApp, [copy] { afterTheUntick(copy); });
        return;
    }
    if (qApp->isShutdownBegun()) {   // from the shutdown's first line: no dialog and no exit request inside its early steps
        qCritical().noquote() << "Graphics backend: the picture was lost with Vulkan while Darkride was closing already; it goes on closing";
        return;
    }
    // THE DRIVER LETS GO (vehicle master plan entry 54, team/physics/ENTRY-54-BRAKE-AT-A-LOST-PICTURE.md). From here
    // every path ends the app (close at once, or the closing dialog), and nobody can see the road any more: a
    // vehicle this client drives eases off and brakes from its next physics step, as the server already does for a
    // driver gone silent. The latch is never cleared, so this call belongs only where the app does not survive.
    VehicleSimulation::localDriverLetGo();
#if !DARKRIDE_VULKAN_SETTING
    Q_UNUSED(loss);
    closeAtOnce("this build has no closing dialog");
#else
    if (unattendedStart) {
        closeAtOnce("no person at this start");
        return;
    }
    graphics::VulkanNotices* notices = graphics::vulkanNotices();
    const bool gpuKind = loss.kind == gpu::ViewLoss::Kind::GpuLost;
    if (!(gpuKind ? notices->gpuLostHasReceiver() : notices->pictureLostHasReceiver())) {
        closeAtOnce("nothing is there to show the closing dialog");
        return;
    }
    if (QWidget* view = qApp->getPrimaryWidget()) {
        view->installEventFilter(new ViewInputCut(view));
    }
    qApp->releaseHeldInput();
    // THE MICROPHONE, for this run only: the call the mute button's path ends in, with its second argument FALSE
    // (true would send muteToggled, which stores the person's saved mute). AudioClient lives on the audio thread:
    // the call is queued there and this thread does not wait. The fact is noted only if the call was accepted.
    if (auto audioClient = DependencyManager::get<AudioClient>()) {
        if (QMetaObject::invokeMethod(audioClient.data(), "setMuted", Q_ARG(bool, true), Q_ARG(bool, false))) {
            notices->noteMicrophoneMutedForThisRun();
        }
    }
    const QStringList details = graphics::lossDetails(QString::fromLatin1(loss.place), loss.result, probedCard(), probedDriver());
    if (gpuKind) {
        notices->noteGpuLost(details);
    } else {
        notices->notePictureLost(details);
    }
#endif
}

// The record's viewLost function: ANY THREAD, possibly under the display path's lock. It only hands the value to the
// main thread. The place is a fixed string of the display path's code, so the copy stays valid.
void viewLost(const gpu::ViewLoss& loss) {
    QCoreApplication* app = QCoreApplication::instance();
    if (!app) {
        return;   // the process is ending: nobody is left to tell
    }
    const gpu::ViewLoss copy = loss;
    QMetaObject::invokeMethod(app, [copy] { viewLostOnMain(copy); }, Qt::QueuedConnection);
}

// A START WHOSE DEVICE STOPPED ANSWERING (vkdisplay::startDeviceStoppedAnswering): the start has taken nothing down,
// so the launch cannot go on to OpenGL on the same window. THIS LAUNCH ENDS HERE, as a start that met a lost device
// always did, now with the setting unticked and saved first (a build with the setting), so the next launch uses its
// usual graphics. One fixed line, to the log and, flushed, to the terminal.
[[noreturn]] void endLaunchAfterFailedStart() {
#if DARKRIDE_VULKAN_SETTING
    graphics::untickVulkanSettingAndSave();
#endif
    static const char* const LINE = "Graphics backend: Vulkan could not start and its graphics device stopped answering; "
                                    "this launch ends here, and the next one uses the usual graphics (OpenGL)";
    qCritical().noquote().nospace() << LINE << " (exit code " << graphics::EXIT_CODE_AFTER_LOSS << ")";
    fprintf(stderr, "%s (exit code %d)\n", LINE, graphics::EXIT_CODE_AFTER_LOSS);
    fflush(stdout);
    fflush(stderr);
    std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);
}

// startBackend: the Vulkan view's start and nothing else (VulkanDisplayPlugin.h, "THE START"). On success, and only
// then, the record's answers that differ from OpenGL's are set: once, before the graphics engine starts.
bool startVulkanView(QWindow* viewWindow, gpu::ViewWindowHooks& hooks) {
    std::string error;
    if (!vkdisplay::startView(viewWindow, hooks, error)) {
        if (vkdisplay::startDeviceStoppedAnswering()) {
            endLaunchAfterFailedStart();
        }
        startError() = QString::fromStdString(error);
        return false;   // nothing left behind; the caller empties the record and calls backendCouldNotStart
    }
    viewStarted = true;
    gpu::BackendChoice& choice = gpu::backendChoice();
    choice.buildsTextShaders = false;      // no shader is built from text at run time on Vulkan at this step
    choice.secondCameraPictures = false;   // its display path cannot read the second camera's picture back
    // it builds its drawing pipelines ahead of their first draw: the process's one list exists from here on (the
    // render tasks, built after this, read the answer; graphics::startBuildAhead marks the job and starts the timer)
    choice.buildsPipelinesAhead = true;
    gpu::buildahead::start();
    // the ONE "Graphics backend:" start-up line of a Vulkan run, written only here, after the view really started
    choiceLine() = startedLine();
    qInfo().noquote() << choiceLine();
    return true;
}

// makeDisplayPlugins: the one Vulkan display plugin, initialized. THE BACKSTOP: the plugin manager makes its list
// once and keeps it, so a list asked for before the view has started (Application::getUserAgent is guarded against
// exactly that) is never answered with a guess: Vulkan is given up before any Vulkan object exists, in this process,
// with one line, and the answer is the OpenGL list. Application::initializeGL then finds an empty record and starts
// the view on OpenGL.
DisplayPluginList makeVulkanDisplayPlugins() {
    if (!viewStarted) {
        gpu::BackendChoice& choice = gpu::backendChoice();
        const gpu::BackendChoice given = std::move(choice);   // holds this call's own slot until the return
        choice = gpu::BackendChoice();
        graphics::endBuildAhead();   // the record is emptied: no list outlives it (none was started on this path)
        choiceLine() = graphics::lines::fellBack(chosenText(), QStringLiteral("its display plug-ins were asked for before the view's start"));
        qWarning().noquote() << choiceLine();
        return getDisplayPlugins();
    }
    DisplayPluginList plugins;
    auto plugin = std::make_shared<VulkanDisplayPlugin>();
    plugin->init();
    plugins.push_back(plugin);
    return plugins;
}

#endif

}   // namespace

// THE ONE WAY THE APP IS ASKED TO END AFTER A LOSS (close-at-once above, and the closing dialog's button after its
// save: the dialog's own code hands this function to its save-then-close step). Main thread only.
void graphics::exitAfterLoss() {
#if !DARKRIDE_VULKAN_BACKEND
    // a build with no Vulkan never loses a picture: the plain request is all it holds. 44 = graphics::EXIT_CODE_AFTER_LOSS
    // (VulkanSetting.h is not read in this shape: this file's unit test builds it without the setting's switch)
    QCoreApplication::exit(44);
#else
    QCoreApplication::exit(graphics::EXIT_CODE_AFTER_LOSS);
    static bool asking = false;   // main thread only; one timer however many callers
    if (asking) {
        return;
    }
    asking = true;
    // THE EXIT IS ASKED AGAIN until the app is really closing. An exit ends the event loops that run NOW: if the one
    // running is a start-up dialog's own loop, entered before the app's main loop (QThread::loopLevel counts it
    // too), only that one ends, start-up carries on, and the main loop, which begins afterwards, never hears of
    // it. So a main-thread timer asks again four times a second and stops at the first tick that finds the
    // shutdown begun (Application::isShutdownBegun, set on onAboutToQuit's FIRST line; isAboutToQuit turns true only
    // after the closing notice's processEvents, the avatar save and the beforeAboutToQuit handlers): it never ends a
    // loop the shutdown itself waits in.
    auto again = new QTimer(qApp);
    again->setInterval(250);
    QObject::connect(again, &QTimer::timeout, again, [again] {
        if (qApp->isShutdownBegun()) {
            again->stop();
            return;
        }
        QCoreApplication::exit(graphics::EXIT_CODE_AFTER_LOSS);
    });
    again->start();
#endif
}

QString graphics::backendChoiceLine() {
    return choiceLine();
}

void graphics::clearVulkanEnvironment() {
#if DARKRIDE_VULKAN_BACKEND
    vkutil::clearVulkanEnvironment();
#endif
}

QStringList graphics::startUpNotes() {
    QStringList notes;
#if DARKRIDE_VULKAN_BACKEND
    if (vkutil::sdkLoaderBuild()) {
        notes << graphics::lines::testShape();
    } else if (vkutil::vulkanEnvironmentCleared()) {
        notes << graphics::lines::environmentCleared(vkutil::vulkanVariablesRemoved(), vkutil::threadsAtClearing());
    } else {
        notes << graphics::lines::environmentNotCleared();
    }
#endif
    return notes;
}

QString graphics::lines::testShape() {
    return QStringLiteral("Graphics test shape: this build opens the Vulkan SDK's loader and keeps the VK_ variables "
                          "(DARKRIDE_VULKAN_SDK_LOADER); not a product build, not for timing");
}

QString graphics::lines::environmentCleared(int removed, int threads) {
    const QString line = QStringLiteral("Graphics environment: %1 VK_ or MVK_ variable(s) removed before the start").arg(removed);
    return threads > 0 ? line + QStringLiteral(", %1 thread(s) in the process at that moment").arg(threads) : line;
}

QString graphics::lines::environmentNotCleared() {
    return QStringLiteral("Graphics environment: the VK_ and MVK_ variables could not all be removed before the start; "
                          "Vulkan is not used in this run");
}

QString graphics::lines::chosen(const QString& gpu, const QString& driver, const QString& layers, const QString& probeMs,
                                const QString& backend) {
    return QStringLiteral("Vulkan asked, %1, driver %2, layers %3, probe %4 ms; backend \"%5\" chosen for the view")
        .arg(gpu, driver, layers, probeMs, backend);
}

QString graphics::lines::cardTextRefused() {
    return QStringLiteral("Graphics backend: Vulkan asked, the graphics card text asked for is not 1 to 64 plain characters; OpenGL");
}

QString graphics::lines::cardAskedFor(const QString& text) {
    return QStringLiteral("; card asked for by name: \"%1\"").arg(text);
}

QString graphics::lines::choice(const QString& chosen) {
    return QStringLiteral("Graphics choice: ") + chosen;
}

QString graphics::lines::started(const QString& gpu, const QString& driver, const QString& layers, const QString& probeMs,
                                 const QString& backend) {
    return QStringLiteral("Graphics backend: Vulkan, %1, driver %2, layers %3, probe %4 ms; backend \"%5\" started for the view")
        .arg(gpu, driver, layers, probeMs, backend);
}

QString graphics::lines::fellBack(const QString& chosen, const QString& whatHappened) {
    return QStringLiteral("Graphics backend: %1; %2: OpenGL").arg(chosen, whatHappened);
}

// ---- pipeline build-ahead: the application's three lines (GraphicsBackendChoice.h) ----
// In a build with no Vulkan backend compiled in, each is an empty function: no list can exist there.

#if DARKRIDE_VULKAN_BACKEND
namespace {
QTimer* rideInViewTimer = nullptr;   // the main thread's alone
#if DARKRIDE_VULKAN_SETTING
QTimer* shadersPlainTimer = nullptr;   // the main thread's alone
#endif
const char* const DRAIN_JOB = "RenderMainView.DeferredForwardSwitch.RenderForwardTask.BuildPipelinesAhead";
const char* const SWITCH_JOB = "RenderMainView.DeferredForwardSwitch";
const int FORWARD_BRANCH = 1;   // RenderViewTask.cpp: addBranch<RenderForwardTask>("RenderForwardTask", 1, ...)
gpu::buildahead::ArrivalHold arrivalHold;   // the main thread's alone (the arrival gate)
}
#endif

void graphics::startBuildAhead(bool (*rideInView)()) {
#if !DARKRIDE_VULKAN_BACKEND
    (void)rideInView;
#else
    if (!gpu::backendChoice().buildsPipelinesAhead) {
        return;
    }
    gpu::buildahead::List* const list = gpu::buildahead::list();
    if (!list || !rideInView || rideInViewTimer) {
        return;
    }
    // THE MAIN VIEW'S MARK. By the job's full path (the second camera's and the mirrors' tasks carry a job of the
    // same name, never marked), not by a render mode. Whether the main view draws forward is NOT said here: the
    // switch still holds its built value at this point (the render-method setting reaches it later,
    // RenderScriptingInterface::setRenderMethod), so that word is said at each arrival (buildAheadWorldPresented).
    bool marked = false;
    if (const auto engine = qApp->getRenderEngine()) {
        if (QObject* const job = engine->getConfiguration()->getConfig(QString::fromLatin1(DRAIN_JOB))) {
            marked = list->setDrainOwner(job);   // the job asks the list with this same address (QObject*)
        }
    }
    if (!marked) {
        qWarning().noquote().nospace() << "Graphics backend: build-ahead: the main view's job was NOT FOUND (" << DRAIN_JOB
                                       << "): nothing will be built ahead; pipelines are made at their first draw";
    } else {
        qInfo().noquote() << "Graphics backend: build-ahead: the main view's job marked";
    }
    // THE RIDE-IN-VIEW TIMER: the callback is the call and one store
    rideInViewTimer = new QTimer();
    rideInViewTimer->setInterval(250);
    QObject::connect(rideInViewTimer, &QTimer::timeout, rideInViewTimer, [list, rideInView] {
        list->setRideInView(rideInView());
    });
    rideInViewTimer->start();
#if DARKRIDE_VULKAN_SETTING
    // THE "SHADERS SHOW PLAIN" NOTICE'S TIMER: once a second, one read of the backend's count (an atomic) and one
    // compare; the notices hear of it only when the count has grown, and not before the corner text listens (it is
    // connected later in the start-up than this: vulkanmenu::install). The count is the RUN's (shaders given the
    // plain template in place of a builder's code since the start; it never falls), so the notice is sent once.
    shadersPlainTimer = new QTimer();
    shadersPlainTimer->setInterval(1000);
    QObject::connect(shadersPlainTimer, &QTimer::timeout, shadersPlainTimer, [] {
        static uint32_t told = 0;
        const uint32_t count = gpu::vk::textShaderCounts().builderText;
        if (count > told && graphics::vulkanNotices()->shadersDrewPlainHasReceiver()) {
            told = count;
            graphics::vulkanNotices()->noteShadersDrawnPlain((int)count);
        }
    });
    shadersPlainTimer->start();
#endif
#endif
}

void graphics::buildAheadWorldPresented(bool presented) {
#if !DARKRIDE_VULKAN_BACKEND
    (void)presented;
#else
    gpu::buildahead::List* const list = gpu::buildahead::list();
    if (!list) {
        return;
    }
    list->setPresented(presented);
    if (!presented) {
        arrivalHold.reset();   // the gate has closed for a new arrival: its hold, if any, is its own
        return;
    }
    // ONE LINE AN ARRIVAL: does the main view draw forward now? Only the forward task carries the drain job; while
    // the main view draws deferred nothing is built ahead. One read of the switch's branch, here, where the
    // render-method setting has been applied; nothing a frame.
    int branch = -1;
    if (const auto engine = qApp->getRenderEngine()) {
        if (QObject* const methodSwitch = engine->getConfiguration()->getConfig(QString::fromLatin1(SWITCH_JOB))) {
            branch = methodSwitch->property("branch").toInt();
        }
    }
    if (branch == FORWARD_BRANCH) {
        qInfo().noquote() << "Graphics backend: build-ahead: at this arrival the main view draws forward";
    } else {
        qWarning().noquote().nospace() << "Graphics backend: build-ahead: at this arrival the main view does not draw forward (branch "
                                       << branch << "): nothing is built ahead while it does not; pipelines are made at their first draw";
    }
#endif
}

#if DARKRIDE_VULKAN_BACKEND
namespace {
// Asks the hold and writes its ONE line when this call ended it. passedOver: the gate was passed without asking the
// hold (Show me now, the loading time limit, no loading screen); the line then says so.
bool askArrivalHold(const gpu::buildahead::List& list, bool ceilingPassed, bool passedOver) {
    const bool endedBefore = arrivalHold.ended();
    const int64_t nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const bool ready = arrivalHold.ready(list, ceilingPassed, nowNs);
    if (ready && !endedBefore && arrivalHold.ended()) {
        const gpu::buildahead::ArrivalHold::Summary& held = arrivalHold.summary();
        qInfo().noquote().nospace() << "Graphics backend: build-ahead held the arrival " << QString::number(held.ms, 'f', 1)
            << " ms, " << held.built << " built, " << held.left << " left at the ceiling, asked after the hold began "
            << held.askedAfter << (passedOver ? "; ended by the gate, which was passed without it" : "");
    }
    return ready;
}
}
#endif

bool graphics::buildAheadArrivalReady(bool gateCeilingPassed) {
#if !DARKRIDE_VULKAN_BACKEND
    (void)gateCeilingPassed;
    return true;
#else
    const gpu::buildahead::List* const list = gpu::buildahead::list();
    if (!list) {
        return true;   // OpenGL: nothing is built ahead
    }
    return askArrivalHold(*list, gateCeilingPassed, false);
#endif
}

void graphics::buildAheadArrivalPassedOver() {
#if DARKRIDE_VULKAN_BACKEND
    const gpu::buildahead::List* const list = gpu::buildahead::list();
    if (list && arrivalHold.began() && !arrivalHold.ended()) {
        askArrivalHold(*list, true, true);   // a passed ceiling ends a hold that has begun: its line is written now
    }
#endif
}

bool graphics::buildAheadHolding() {
#if DARKRIDE_VULKAN_BACKEND
    return gpu::buildahead::list() && arrivalHold.began() && !arrivalHold.ended();
#else
    return false;
#endif
}

void graphics::buildAheadNewWorld() {
#if DARKRIDE_VULKAN_BACKEND
    if (gpu::buildahead::List* const list = gpu::buildahead::list()) {
        list->newVisit();
        arrivalHold.reset();
    }
#endif
}

QString graphics::buildAheadTraceText() {
#if DARKRIDE_VULKAN_BACKEND
    if (const gpu::buildahead::List* const list = gpu::buildahead::list()) {
        const gpu::buildahead::Counts counts = list->counts();
        return QStringLiteral(" buildAhead=%1/%2/%3").arg(counts.waiting).arg(counts.handed).arg(counts.done);
    }
#endif
    return QString();
}

void graphics::endBuildAhead() {
#if DARKRIDE_VULKAN_BACKEND
    if (rideInViewTimer) {
        rideInViewTimer->stop();
        delete rideInViewTimer;
        rideInViewTimer = nullptr;
    }
#if DARKRIDE_VULKAN_SETTING
    if (shadersPlainTimer) {
        shadersPlainTimer->stop();
        delete shadersPlainTimer;
        shadersPlainTimer = nullptr;
    }
#endif
    gpu::buildahead::end();
#endif
}

void graphics::backendCouldNotStart() {
    graphics::endBuildAhead();   // the caller has just emptied the record: no list outlives it
    const QString why = startError().isEmpty() ? QString() : QStringLiteral(" (%1)").arg(startError());
    choiceLine() = graphics::lines::fellBack(chosenText(), QStringLiteral("it could not start for the view%1").arg(why));
    qWarning().noquote() << choiceLine();
}

void graphics::chooseBackend(const QString& asked) {
    // said at every start of a build that can run Vulkan, whatever is asked (the web helpers inherit the app's
    // environment either way); ApplicationStartup says them again once the log file exists
    for (const QString& note : graphics::startUpNotes()) {
        qInfo().noquote() << note;
    }
    if (asked.isEmpty()) {
        return;   // nothing asked: OpenGL, and nothing of Vulkan is touched
    }
    if (asked.compare(QLatin1String("opengl"), Qt::CaseInsensitive) == 0) {
        return;
    }
    if (asked.compare(QLatin1String("vulkan"), Qt::CaseInsensitive) != 0) {
        choiceLine() = QStringLiteral("Graphics backend: OpenGL (the backend asked for is not one this client knows: opengl or vulkan)");
        qInfo().noquote() << choiceLine();
        return;
    }

#if !DARKRIDE_VULKAN_BACKEND
    // Vulkan asked of a build that cannot run it: refused here, the one place the asking is read (the start option
    // and the DARKRIDE_GRAPHICS_BACKEND variable both arrive as "asked"). One fixed sentence, to the terminal and
    // the log, never a dialog; no Vulkan library is looked for.
    static const char* const REFUSAL = "Vulkan isn't part of this build, so Darkride is using its usual graphics (OpenGL).";
    fprintf(stderr, "%s\n", REFUSAL);
    choiceLine() = QStringLiteral("Graphics backend: OpenGL (Vulkan asked; not part of this build)");
    qInfo().noquote() << REFUSAL;
    qInfo().noquote() << choiceLine();
#else
    // Vulkan asked: is there a Vulkan library, and which GPU would it be. No device is created and no window is
    // touched here; the instance is destroyed again inside the probe. Found, the record is filled (the one place),
    // and the view's start (Application::initializeGL) tries Vulkan first; that start failing, or the backstop
    // above, puts the launch back on OpenGL.
    // A card asked for by name (--graphics-card, the command line only): handed to the Vulkan library before the
    // probe, so the probe and the view's device read the same text. A text that is not 1 to 64 plain characters is
    // not guessed at: no Vulkan in this run.
    const QString cardAsked = ClientOptions::get().graphicsCard;
    if (!cardAsked.isEmpty() && !vkutil::setAskedCard(cardAsked.toUtf8().toStdString())) {
        choiceLine() = graphics::lines::cardTextRefused();
        qInfo().noquote() << choiceLine();
        return;
    }
    QElapsedTimer timer;
    timer.start();
    const vkutil::ProbeResult found = vkutil::probeVulkan("Darkride");
    const QString took = QString::number(timer.nsecsElapsed() / 1.0e6, 'f', 1);

    QString line;
    if (!found.library) {
        line = QStringLiteral("Graphics backend: Vulkan asked, no Vulkan library, probe %1 ms; OpenGL").arg(took);
    } else {
        QStringList layers;
        for (const std::string& layer : found.layers) {
            layers << QString::fromStdString(layer);
        }
        const QString layerNames = layers.isEmpty() ? QStringLiteral("none") : layers.join(QLatin1Char(' '));
        if (!found.instance || found.gpuName.empty()) {
            line = QStringLiteral("Graphics backend: Vulkan asked, a Vulkan library and no usable GPU (%1), layers %2, probe %3 ms; OpenGL")
                .arg(QString::fromStdString(found.error), layerNames, took);
        } else {
            // naming the backend here is also what keeps it in the app where our libraries are static (VKCompiledIn.h)
            // NOT a "Graphics backend:" line (GraphicsBackendChoice.h): the choice, said once; the view's start writes
            // the "Graphics backend:" line (startVulkanView, backendCouldNotStart, the plug-in backstop)
            const QString gpuName = QString::fromStdString(found.gpuName);
            const QString driver = QString::fromStdString(found.driverVersion);
            const QString backendName = QLatin1String(gpu::vk::compiledInName());
            chosenText() = graphics::lines::chosen(gpuName, driver, layerNames, took, backendName);
            startedLine() = graphics::lines::started(gpuName, driver, layerNames, took, backendName);
            line = graphics::lines::choice(chosenText());
            if (!cardAsked.isEmpty()) {
                line += graphics::lines::cardAskedFor(cardAsked);   // the asked text is plain characters here
            }
            gpu::BackendChoice& choice = gpu::backendChoice();
            choice.startBackend = &startVulkanView;
            choice.makeDisplayPlugins = &makeVulkanDisplayPlugins;
            choice.presentProgress = &vkdisplay::presentProgress;
            choice.noteWorldPresented = &vkdisplay::noteWorldPresented;
            choice.viewLost = &viewLost;
            probedCard() = QString::fromStdString(found.gpuName);
            probedDriver() = QString::fromStdString(found.driverVersion);
            unattendedStart = !ClientOptions::get().testScript.isEmpty();
        }
    }
    choiceLine() = line;
    qInfo().noquote() << line;
#endif
}
