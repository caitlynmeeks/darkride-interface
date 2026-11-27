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
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include "QtCardVariable.h"
#endif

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
#include <system_error>
#include <thread>
#include <utility>

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QEvent>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtCore/QTimeZone>
#include <QtWidgets/QWidget>

#include <AudioClient.h>
#include <BuildInfo.h>
#include <DependencyManager.h>
#include <gl/GLWidget.h>
#include <SettingManager.h>
#include <VehicleSimulation.h>

#include "Application.h"
#include "ClientOptions.h"
#include "DeadlockWatchdog.h"
#include "LossInputCut.h"
#if DARKRIDE_VULKAN_SETTING
#include "Menu.h"                   // Menu::cutForLoss (editor-ui's): every menu item off but Quit, at the loss
#endif
#include "VulkanSetting.h"
#include "VulkanSilentEnd.h"
#include "VulkanStartDecision.h"
#include "VulkanStartMark.h"
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include "PanelsCardProbeWin.h"
#include "VulkanLossReport.h"
#endif
#if DARKRIDE_VULKAN_SETTING && defined(Q_OS_MACOS)
#include "ui/SystemAlertMac.h"
#include "ui/VulkanNoticeText.h"   // the closing words (editor-ui's): the alert shows them unchanged
#endif
#if DARKRIDE_VULKAN_SETTING && defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include "ui/SystemAlertWin.h"     // Windows' twin of the Mac's closing alert (entry 63, N5c)
#include "ui/VulkanNoticeText.h"   // the same closing words, unchanged
#endif

#include <gpu/BackendChoice.h>
#include <gpu/BuildAhead.h>
#include <render/Engine.h>
#include <plugins/Forward.h>
#include <display-plugins-vk/VulkanDisplayPlugin.h>
#include <vk/Environment.h>
#include <vk/CardChoice.h>
#include <vk/Loader.h>
#include <gpu/vk/VKCompiledIn.h>
#include <gpu/vk/VKLive.h>          // lastFinishedFrame: the start's watch reads it (one atomic load)
#include <qml/PanelPictures.h>
#include <qml/PanelsSharedWithView.h>   // one question for the Mac's and Windows' start rules (N5c)
#include <shared/FileLogger.h>
#if (defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <shared/SharedSurfaceSource.h>
#include <OffscreenUi.h>
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <qml/impl/D3D11Surfaces.h>   // the two setters only: where a panel's thread is told whom to report a loss to
#endif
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

// THE START'S DECISION AND ITS WATCH: the state (its code is further down, "THE START'S DECISION AND ITS WATCH").
namespace sd = graphics::startdecision;

// WHO asked for Vulkan in this launch (the Vulkan checkbox or the start option). Written in chooseBackend, before
// the Application exists; put back to Nobody wherever the launch gives Vulkan up and goes on with OpenGL.
sd::Who startWho = sd::Who::Nobody;

// The watch's memory (plain members, no constructor) and its two timers.
//  startWatchTimer: four ticks a second from the view's start until the FIRST of: the rule met, a failed panel of
//   the 2D layer, the 120 s limit, the arrival gate, a loss, the quit. A tick is loads only (startWatchTick).
//  startWatchShot: THE ONE MAIN-THREAD TIMER OF THIS WORK THAT CAN FIRE WHILE A WORLD IS PRESENTED: once in a run,
//   at most, within five seconds of the first arrival, and only for a start asked by the checkbox (an Option start
//   has no mark and gets none: no kit, ride or walled test client ever has one alive). Its firing is two loads and
//   at most the UNWAITED clear of the mark: no waited save, no untick, no dialog, no close.
sd::StartWatch startWatch;
QTimer* startWatchTimer = nullptr;
QTimer* startWatchShot = nullptr;

// The closing dialog of this run was really sent for a start asked by the checkbox: the mark is cleared when its
// button ends the app (exitAfterLoss), never before. Close-at-once paths leave the mark for the next start.
bool clearMarkWhenTheDialogCloses = false;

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

// THE CUT. From a loss on, the view shows a picture that no longer changes: nothing a person does may reach the
// world or the app. ONE event filter on the application object, installed by the loss's handler below AT the loss
// and never before, for the rest of the run; the closing dialog (graphics::lossDialogIs) is its one exception. The
// filter, its event list and the exception's rule are graphics/LossInputCut.h (plain Qt, its rows in
// tests/loss-input-cut). An address handed over by a second launch is no event: main.cpp asks
// graphics::inputCutAfterLoss() for it. The "Saving your terrain" notice needs no input. The menu bar is not
// reached by a filter where the system draws it (the Mac): Menu::cutForLoss beside the install disables every item
// but Quit.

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

void endStartWatchAtALoss();

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// ONE LOSS A PROCESS, whoever reports it, and a number for a main thread that never takes it (Windows with the Vulkan
// view, where a panel's thread can report a loss too: panelDeviceRemoved and panelStoppedAnswering below). The rules
// are graphics/VulkanLossReport.h's; this is their one object. No other system's build holds any of this: there the
// display path is the only reporter (one call a process) and the loss's code is what it was.
graphics::lossreport::Reports lossReports;

// THIS LOSS LEAVES THE VULKAN CHECKBOX AS IT IS. Main thread only: written once, by the one queued call of the one
// report that was taken (handLossOn below), right before viewLostOnMain; read there and in afterTheUntick. True only
// for panelStoppedAnswering: time-outs of one panel's GPU work say that this run cannot go on, not that the card
// cannot run Vulkan. The app still closes (a panel that shows an old picture and takes keys is not left up); the
// setting stays as the person left it, and only a lost view or a removed device switches it off.
bool thisLossKeepsTheTick = false;
#endif

void viewLostOnMain(const gpu::ViewLoss& loss) {
    endStartWatchAtALoss();   // the watch's timers go and the mark is left; nothing else
#if DARKRIDE_VULKAN_SETTING
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (!thisLossKeepsTheTick) {
        graphics::untickVulkanSettingAndSave();
    }
#else
    graphics::untickVulkanSettingAndSave();
#endif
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
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // and for the same reason the number is answered HERE and no earlier: what follows on this thread, with nothing
    // waited for, is the exit asked or the view's input cut and the closing dialog sent
    lossReports.noteTheEndIsUnderWay();
#endif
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
    bool dialogHasReceiver = gpuKind ? notices->gpuLostHasReceiver() : notices->pictureLostHasReceiver();
    const char* whyNoDialog = "nothing is there to show the closing dialog";
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (thisLossKeepsTheTick) {
        // A CLOSING DIALOG OF ITS OWN. The two other closing dialogs say "The Vulkan setting is now off", which
        // would be untrue for this loss. Its notice is panelStoppedResponding ("A panel stopped responding ... The
        // Vulkan setting is still on": team/mary/brand/vulkan/VULKAN-WORDS.md). Only that
        // notice's receiver counts here: with none, this loss closes at once with its own fixed line.
        dialogHasReceiver = notices->panelStoppedRespondingHasReceiver();
        whyNoDialog = "a panel stopped answering; the Vulkan setting is left as it was";
        // AND THE START'S MARK GOES AT THIS LOSS'S END, on both of its ways out (the close at once below, the
        // dialog's button): a mark still on disk would be read by the next start as "Vulkan did not finish starting"
        // and untick the checkbox there, one start late. A mark can stand for a whole run (a start whose frames
        // were not finishing steadily: VulkanStartDecision.h, the watch), so "left as it was" needs it gone. Only a
        // start asked by the checkbox has a mark; a start asked by the option has none and clears none.
        clearMarkWhenTheDialogCloses = (startWho == sd::Who::Tick);
    }
#endif
    if (!dialogHasReceiver) {
        closeAtOnce(whyNoDialog);
        return;
    }
    // the cut, at the loss and before the dialog is sent: the app-wide filter, then the menus (all off but Quit)
    if (losscut::install(qApp)) {
        if (Menu* menu = Menu::getInstance()) {
            menu->cutForLoss();
        }
    }
    qApp->releaseHeldInput();
    // THE MICROPHONE, for the rest of the run: muted, the microphone closed and nothing of the person's sound sent
    // until the app closes, and the person's saved mute untouched (AudioClient::muteForThisRun). It sets its mark at
    // once on this thread and asks the rest on the audio thread, so this thread does not wait; it cannot fail to take
    // effect, so the fact is noted whenever the audio client is there.
    if (auto audioClient = DependencyManager::get<AudioClient>()) {
        audioClient->muteForThisRun();
        notices->noteMicrophoneMutedForThisRun();
    }
    const QStringList details = graphics::lossDetails(QString::fromLatin1(loss.place), loss.result, probedCard(), probedDriver());
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (thisLossKeepsTheTick) {
        // the same cut, the same let-go and the same microphone as the other closing dialogs (above), then this
        // loss's own notice and nothing after it: neither of the "now off" notices is sent. The start's mark is
        // cleared when this dialog's button ends the app (asked for above, with the receiver's choice)
        notices->notePanelStoppedResponding(details);
        return;
    }
#endif
    // the closing dialog is really sent from here on: a start asked by the checkbox has its mark cleared when the
    // dialog's button ends the app (the untick is on disk since viewLostOnMain, and the loss is said in this launch)
    clearMarkWhenTheDialogCloses = (startWho == sd::Who::Tick);
    if (gpuKind) {
        notices->noteGpuLost(details);
    } else {
        notices->notePictureLost(details);
    }
#endif
}

// The record's viewLost function: ANY THREAD, possibly under the display path's lock. It only hands the value to the
// main thread. The place is a fixed string of the display path's code, so the copy stays valid.
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// THE NUMBER (security, entry 63: "the end or the notice follows at once, bounded by a number"; 5000 ms ruled
// 11-25: about three times the longest main-thread freeze on record, and the longest a dead picture may stay). With
// a main thread that runs, the queued call of viewLost is taken at its next turn of the event loop, and the cut,
// the microphone and the dialog follow in that same call. A main thread STUCK inside a graphics call never takes it
// (VulkanSetting.h, "A limit to know"), one stuck in the untick's save never gets past it, and a start that never
// reaches its event loop asks afterTheUntick again for ever: in each, nobody is told and the app stays up with a
// dead picture that still takes input. So the first report also starts one small thread that sleeps
// LOSS_END_MUST_BE_UNDER_WAY_MS and then asks the rules. "Must end" = afterTheUntick has not passed its ask-again
// return and no quit has begun: one fixed line to the terminal, and the process ends with the loss's exit code,
// asking nothing of the main thread, Qt, the log's writer or the GPU.
//
// A healthy main thread has three waits before that point: its next event turn, the untick's save (waited for on
// the settings writer's thread, with no limit of its own) and, during a start, the event loop's first run. Any of
// them alone can reach the number, a slow disk included, and the app is then ended: meant so.
//
// DURING A START this is the intended rule, not a side effect: a loss in a start that cannot reach an event turn
// within the number ends with the loss's exit code, healthy or not. The start mark is still in place then (and the
// untick saved, if the queued call was taken), so the next start uses the usual graphics and says why.
//
// NEVER DURING A QUIT (performance's MUST on draft 1). The application object outlives the event loop, so a loss
// reported while the app is closing would queue a call nobody may take. So from the quit's first step
// (graphics::startWatchQuit, right after the shutdown's first line) a report is not taken at all: nothing queued, no
// thread; and a thread already asleep when the quit begins returns without a word. A healthy quit keeps its exit
// code and its last saves. A quit that itself hangs is the quit's own matter (its fail-safe exit), not this number's.
//
// That end saves no setting (the untick is the main thread's). WHAT IT LEAVES is the marker of a silent end
// (graphics/VulkanSilentEnd.h): one small file beside the settings file, by the system's open, write and close, for
// a start asked by the checkbox (made ready at the view's start; an option's start has none). The next start reads
// and removes it and says what happened; the run right after one that ends the same way switches Vulkan off
// (VulkanStartDecision.h, the table). The marker is left BEFORE the line and the exit, and a SECOND thread, made
// with the first, ends the process LOSS_MARKER_MAY_TAKE_MS later whatever the first is doing: a disk that does not
// answer (it may be what holds the main thread) costs the marker, never the end. So the end by the number comes
// between LOSS_END_MUST_BE_UNDER_WAY_MS and that much more after the loss: a kit that bounds it bounds the sum.
//
// AND THE QUESTION IS ASKED AGAIN AFTER THE MARKER (physics' MUST on the marker's draft 1): leaving it can take as
// long as the disk takes, and in that time the main thread may have come free and begun the end by itself (the
// let-go, the untick's save, the closing dialog, or a quit). An app whose end is under way is never ended by the
// number: the first thread then takes its own marker back (the end was not silent; the system's plain remove, the
// main thread is alive) and returns with no line and no exit.
//
// Its line is written with fprintf alone: the log
// handler's lock may be the very thing the main thread is stuck under, so neither qCritical nor the log's writer is
// asked. On Windows a windowed process has no stderr unless one was redirected (a kit's, a terminal's): the line is
// seen only there, and THE EXIT CODE is what a kit reads.
//
// WINDOWS + QT 6 ONLY in 1.1.5, the thread and the once-rule alike: viewLost is the Mac's path too, and the Mac's
// forced-loss legs were proven on the ending it has. Outside this guard viewLost is what it was.
const int LOSS_END_MUST_BE_UNDER_WAY_MS = 5000;
// How long leaving the marker may hold the end back: after it the second thread ends the process without one.
const int LOSS_MARKER_MAY_TAKE_MS = 250;

// ANY THREAD, possibly under the display path's lock: makes one thread, or nothing.
void startTheWaitForTheEnd() {
    if (!lossReports.waitMayBegin()) {
        return;   // the app is closing already
    }
    try {
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(LOSS_END_MUST_BE_UNDER_WAY_MS));
            if (!lossReports.mustEndAfterTheWait()) {
                return;
            }
            const bool markerLeft = graphics::silentend::leave();   // for the next start; false: none was made
            if (!lossReports.mustEndAfterTheWait()) {
                // the end began by itself while the marker was being left: not a silent end, and not ours to force
                if (markerLeft) {
                    graphics::silentend::takeBack();
                }
                return;
            }
            fprintf(stderr, "%s (the closing had not begun %d ms after the loss; exit code %d)\n",
                    CLOSE_AT_ONCE_LINE_PREFIX, LOSS_END_MUST_BE_UNDER_WAY_MS, graphics::EXIT_CODE_AFTER_LOSS);
            fflush(stderr);
            std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);
        }).detach();
        // THE SECOND THREAD: the same question a little later, and the end with no file call before it. It is
        // reached only when the first thread did not come back from leaving the marker or from its line.
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(LOSS_END_MUST_BE_UNDER_WAY_MS + LOSS_MARKER_MAY_TAKE_MS));
            if (!lossReports.mustEndAfterTheWait()) {
                return;
            }
            std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);
        }).detach();
    } catch (const std::system_error&) {
        // no thread to be had: the loss goes on to the main thread without the number
    }
}
#endif

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// ANY THREAD, possibly under the display path's lock: the one report that is taken queues the one call and starts
// the one wait. keepsTheTick travels inside the queued call and is written on the main thread only, so a report that
// is not taken leaves no trace: the FIRST report's kind is the loss's kind.
void handLossOn(QCoreApplication* app, const gpu::ViewLoss& loss, bool keepsTheTick) {
    if (!lossReports.takeReport()) {
        return;   // the app is closing already, or this is a second report of the same end: the first one is at work
    }
    const gpu::ViewLoss copy = loss;
    QMetaObject::invokeMethod(app, [copy, keepsTheTick] {
        thisLossKeepsTheTick = keepsTheTick;
        viewLostOnMain(copy);
    }, Qt::QueuedConnection);
    startTheWaitForTheEnd();
}
#endif

void viewLost(const gpu::ViewLoss& loss) {
    QCoreApplication* app = QCoreApplication::instance();
    if (!app) {
        return;   // the process is ending: nobody is left to tell
    }
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    handLossOn(app, loss, false);
#else
    const gpu::ViewLoss copy = loss;
    QMetaObject::invokeMethod(app, [copy] { viewLostOnMain(copy); }, Qt::QueuedConnection);
#endif
}

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// A PANEL'S HALF OF A LOSS (Windows, Vulkan view, panels drawn with Direct3D 11; entry 63). The panels' code calls
// these from ANY panel's thread, once a process each at most (its own told-once flag), through the two plain
// function pointers it is handed at start (chooseBackend below, at the Vulkan view's choice, on the main thread and
// before any panel exists: the one place that names them). Each makes a loss of the kind "the graphics device was lost or
// stopped answering" (gpu::ViewLoss::Kind::GpuLost) with a FIXED place string of this file and hands it on: one report ends
// the run for every panel and for the view, and a second one, from here or from the display path, does nothing.
//
// A REMOVED DEVICE is reported by the card's driver itself: it goes the display path's way (viewLost: the untick,
// the existing closing dialog, no new words).
//
// reason: the Direct3D device's removed reason (an HRESULT). It is a number the driver chose; it goes into the
// loss's details as a number only, as the display path's result does.
void panelDeviceRemoved(long reason) {
    gpu::ViewLoss loss;
    loss.kind = gpu::ViewLoss::Kind::GpuLost;
    loss.place = "a panel's Direct3D 11 device was removed";
    loss.result = (int)reason;
    viewLost(loss);
}

// No removed device, but a panel's GPU work has timed out again and again (the panels' code decides how often: its
// hold after time-outs entered a second time with no picture published between). The card no longer answers that
// panel, and a panel that looks alive but shows an old picture still takes keys: the app closes all the same. BUT
// THE VULKAN CHECKBOX IS LEFT AS IT IS (thisLossKeepsTheTick above): the setting is the person's, and time-outs
// alone do not show that the card cannot run Vulkan.
void panelStoppedAnswering() {
    QCoreApplication* app = QCoreApplication::instance();
    if (!app) {
        return;   // the process is ending: nobody is left to tell
    }
    gpu::ViewLoss loss;
    loss.kind = gpu::ViewLoss::Kind::GpuLost;
    loss.place = "a panel's GPU work timed out again and again";
    loss.result = 0;
    handLossOn(app, loss, true);
}
#endif

// ---- THE START'S DECISION AND ITS WATCH --------------------------------------------------------------------------
// The rules are graphics/VulkanStartDecision.h's (plain functions, unit-tested alone); the record is
// graphics/VulkanStartMark.h's. Here are their callers and the outside steps they are handed: the settings, the
// probe, one main-thread timer, the Mac's system alert, the exits. Everything below is the main thread's alone.
// (the decision's and the watch's state is declared near the top of this namespace: the loss's code reads it)

#if (defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// (Windows with Qt 6 too from N5c: there the producer is the 2D layer's Direct3D 11 pool, the same interface.)
// The 2D layer's producer of shared pictures, taken ONCE (as soon as the 2D layer's surface has one) and held for
// the watch's own use; dropped when the watch's last timer goes. Made at the first call, never at launch. The drop
// is a count's drop only, on the main thread: the 2D layer's surface holds its own pointer until the shutdown, so
// the producer is never let go here.
std::shared_ptr<SharedSurfaceSource>& startWatchSource() {
    static std::shared_ptr<SharedSurfaceSource> source;
    return source;
}
#endif

// THE 2D LAYER'S PANEL STATE, for the watch. Where this run's panels are not drawn in the view's own way (every
// run but the Mac's with Vulkan chosen) there is no such state to ask: Good. Otherwise: the producer's own answer,
// MetalSurfacePool::startState: one acquire load of an atomic (a second, relaxed, only when it has failed); no
// lock. mayLookUp: until the producer's pointer is held, a TIMER tick may ask the 2D layer's surface for it (a
// DependencyManager look-up and one call, main thread; a few ticks during start-up, before the desktop exists);
// the single shot and the quit never look up: with no pointer held they read NotKnown.
sd::PanelState panelStateNow(bool mayLookUp) {
    if (!hifi::qml::panelsSharedWithView()) {
        return sd::PanelState::Good;
    }
#if (defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    std::shared_ptr<SharedSurfaceSource>& source = startWatchSource();
    if (!source && mayLookUp) {
        if (auto offscreenUi = DependencyManager::get<OffscreenUi>()) {
            source = offscreenUi->sharedSurfaceSource();
        }
    }
    if (source) {
        int failedWidth = 0;
        int failedHeight = 0;
        switch (source->startState(failedWidth, failedHeight)) {
            case SharedSurfaceSource::Start::Starting:
                return sd::PanelState::NotKnown;
            case SharedSurfaceSource::Start::Failed:
                return sd::PanelState::Failed;
            case SharedSurfaceSource::Start::Started:
                return sd::PanelState::Good;
        }
    }
#else
    Q_UNUSED(mayLookUp);
#endif
    return sd::PanelState::NotKnown;
}

// Both timers stopped and gone, both pointers null, the producer's pointer dropped. Safe from inside a timer's own
// slot (deleteLater) and with nothing started.
void endStartWatchTimers() {
    if (startWatchTimer) {
        startWatchTimer->stop();
        startWatchTimer->deleteLater();
        startWatchTimer = nullptr;
    }
    if (startWatchShot) {
        startWatchShot->stop();
        startWatchShot->deleteLater();
        startWatchShot = nullptr;
    }
#if (defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    startWatchSource().reset();
#endif
}

// The untick and the mark's clear in ONE saved write: the mark is stored empty (not saved), then the untick stores
// the tick empty and has the settings written now, and waits.
void untickAndClearMarkSaved() {
    graphics::clearStartMark(false);
    graphics::untickVulkanSettingAndSave();
}

// The outside steps of sd::decideStart and sd::runEarlySteps.
bool tickedForThisVersion() {
    return graphics::vulkanSettingTicked();
}

bool writeMarkStep(graphics::StartStage stage) {
    return graphics::writeStartMark(stage);
}

// THE MARKER OF A SILENT END (graphics/VulkanSilentEnd.h). Windows with Qt 6 only, as the end that leaves it: on
// every other system no file is looked for, read or removed, and nothing is made ready.
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// What a silent end of THIS run would write: 1, or 2 in the run right after one (the decision's answer). Main thread.
int silentEndCountForThisRun = 1;

// Beside the settings file, whichever folder this launch keeps its settings in (a walled test client: its own).
QString silentEndPath() {
    auto manager = DependencyManager::get<Setting::Manager>();
    return manager ? graphics::silentend::pathBeside(manager->fileName()) : QString();
}
#endif

// The decision's fourth reader: read AND removed in the one call.
graphics::silentend::Found takeSilentEndStep() {
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    bool notAMarker = false;
    const graphics::silentend::Found found = graphics::silentend::take(silentEndPath(), BuildInfo::VERSION.toLatin1(),
                                                                       QDateTime::currentSecsSinceEpoch(), &notAMarker);
    if (notAMarker) {
        qWarning().noquote() << "Graphics choice: a file in the place of the silent-end marker was not one this version "
                                "counts; it is removed where it can be and nothing follows from it";
    }
    return found;
#else
    return graphics::silentend::Found();
#endif
}

// The found marker as the notice's details: this build's version (the marker counts only when it is the same) and
// the checked time. Two lines of our own words and numbers.
QStringList silentEndDetails(const graphics::silentend::Found& silentEnd) {
    QStringList details;
    details << QStringLiteral("Version: ") + BuildInfo::VERSION;
    details << QStringLiteral("Time: ")
        + QDateTime::fromSecsSinceEpoch(silentEnd.time, QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm"))
        + QStringLiteral(" UTC");
    return details;
}

// What the probe found, kept for chooseBackend's lines; and whether it ran at all.
vkutil::ProbeResult& probeFound() {
    static vkutil::ProbeResult found;
    return found;
}
bool probeRan = false;
QString& probeTook() {
    static QString took;
    return took;
}
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Windows (entry 63, the two-card laptop): the picked card's place in Windows' list of cards (PanelsCardProbeWin.h:
// EnumAdapters1 counted from 0); -1 until the probe has found the panels drawable on that card. Main thread only:
// written by probeStep, read once by main through graphics::panelsCard().
int& panelsCardPlaceFound() {
    static int place = -1;
    return place;
}
#endif
// Windows, a start asked by the checkbox: the TLS warm-up is joined before the probe (main.cpp hands the function in)
void (*beforeProbeStep)() = nullptr;

// THE PROBE: the first call into a Vulkan library of the process. For a start asked by the checkbox the mark is on
// disk by now (sd::runEarlySteps calls the mark's writer first and never comes here when it failed).
sd::ProbeAnswer probeStep() {
    if (startWho == sd::Who::Tick && beforeProbeStep) {
        beforeProbeStep();
    }
    QElapsedTimer timer;
    timer.start();
    probeFound() = vkutil::probeVulkan("Darkride");
    probeTook() = QString::number(timer.nsecsElapsed() / 1.0e6, 'f', 1);
    probeRan = true;
    const vkutil::ProbeResult& found = probeFound();
    sd::ProbeAnswer answer;
    answer.usable = found.library && found.instance && !found.gpuName.empty();
    answer.panelsCanBeDrawn = found.panelsExtension;
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The panels' Direct3D 11 device must be makeable on the picked card (entry 63): tried and let go here, before
    // Qt Quick is told its graphics API; its time is inside the probe's printed time. A card that is usable but has
    // no place in Windows' list is "the panels cannot be drawn" HERE, while the launch can still go on with today's
    // graphics: Qt is never handed a place under 0 (unset = the first card listed, the two-card fault).
    panelsCardPlaceFound() = -1;
    if (answer.usable && answer.panelsCanBeDrawn) {
        const char* why = "";
        int place = -1;
        bool drawable = graphics::panelsCardUsable(found.luidLow, found.luidHigh, why, place);
        if (drawable && place < 0) {
            drawable = false;
            why = "the 3D view's graphics card has no place in the list of graphics cards";
        }
        if (!drawable) {
            answer.panelsCanBeDrawn = false;
            qWarning().noquote() << "Graphics choice: Vulkan's panels and menus cannot be drawn on this graphics card:" << why;
        } else {
            panelsCardPlaceFound() = place;
        }
    }
#endif
    return answer;
}

// The found mark's fields as the notice's details: each was checked at the read (VulkanStartMark.h), so these are
// plain words and numbers of our own, three lines.
QStringList markDetails(const graphics::StartMark& mark) {
    QStringList details;
    details << QStringLiteral("Step: ") + mark.stage;
    details << QStringLiteral("Version: ") + mark.version;
    details << QStringLiteral("Time: ") + (mark.time > 0
        ? QDateTime::fromSecsSinceEpoch(mark.time, QTimeZone::UTC).toString(QStringLiteral("yyyy-MM-dd HH:mm")) + QStringLiteral(" UTC")
        : QStringLiteral("unknown"));
    return details;
}

// Before every std::_Exit of a start: _Exit runs nothing, and the log file's writer only queues a line to its own
// thread (FileLogger::addMessage), so the line just written is handed to the file here. Nothing where the
// application object or its logger does not exist yet.
void syncLogBeforeExit() {
    if (QCoreApplication::instance() && qApp->getLogger()) {
        qApp->getLogger()->sync();
    }
    fflush(stdout);
    fflush(stderr);
}

// A START WHOSE DEVICE STOPPED ANSWERING (vkdisplay::startDeviceStoppedAnswering): the start has taken nothing down,
// so the launch cannot go on to OpenGL on the same window. THIS LAUNCH ENDS HERE, as a start that met a lost device
// always did. A start asked by the checkbox is unticked and saved first, so the next launch uses its usual
// graphics; THE MARK IS LEFT, so that launch says what happened. A start asked by the option stores nothing. One
// fixed line, to the log and, flushed, to the terminal.
[[noreturn]] void endLaunchAfterFailedStart() {
    const sd::ViewFailurePlan plan = sd::planAfterViewFailure(startWho, sd::ViewFailure::DeviceStoppedAnswering,
                                                              hifi::qml::panelsSharedWithView(), !unattendedStart);
    if (plan.untickAndSave) {
        graphics::untickVulkanSettingAndSave();
    }
    static const char* const LINE = "Graphics backend: Vulkan could not start and its graphics device stopped answering; "
                                    "this launch ends here, and the next one uses the usual graphics (OpenGL)";
    qCritical().noquote().nospace() << LINE << " (exit code " << graphics::EXIT_CODE_AFTER_LOSS << ")";
    fprintf(stderr, "%s (exit code %d)\n", LINE, graphics::EXIT_CODE_AFTER_LOSS);
    syncLogBeforeExit();
    std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);
}

// THE VIEW COULD NOT START, CLEANLY (nothing left behind), or its display plug-ins were asked for too soon (the
// backstop below). By sd::planAfterViewFailure:
//  - this launch's panels still on OpenGL: the launch goes on with OpenGL. A start asked by the checkbox is
//    unticked and its mark cleared in one saved write, and the notice is CouldNotStart. Returns. From N5c only ONE
//    caller meets this on Windows: graphics::vulkanGivenUpBeforeTheView, from main, before the panels are switched.
//  - the panels are switched already (hifi::qml::panelsSharedWithView(): Metal's on the Mac; Direct3D 11's on
//    Windows from N5c, set by main before the application object): there is no OpenGL to go back to, so THE LAUNCH
//    ENDS HERE, for the option too (never an OpenGL view over such panels). Asked by the checkbox: untick + save;
//    with a person there the system's own alert (the Mac: ui/SystemAlertMac.h; Windows: ui/SystemAlertWin.h, the
//    same words; the watchdog paused around it; nothing of ours runs while it waits); only if its button was
//    pressed is the mark cleared (saved). Otherwise the mark is left and the next start says it. Does not return.
// markNotSaved: the failure is that the mark for the view's stage could not be put on disk (the view was not
// tried). Nothing of Vulkan's failed: no untick where the launch goes on (the notice is SettingsNotSaved, and the
// earlier stage's mark is stored empty, unwaited, so the next start does not read it as a start that failed); where
// it must end, no alert (its words say the setting is off) and the older mark, if the disk kept it, is left.
void afterViewCouldNotStart(bool markNotSaved) {
    const sd::ViewFailurePlan plan = sd::planAfterViewFailure(startWho, sd::ViewFailure::Clean,
                                                              hifi::qml::panelsSharedWithView(), !unattendedStart);
    if (!plan.endLaunch) {
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        // This launch goes on with OpenGL: it is no longer a Vulkan one, so the card main's start block wrote for
        // Qt (QtCardVariable.h) is taken back and the variable is what the launch had. Nothing when no pin stands.
        // What it reaches: every child process started from here on. A Qt device or web helper that already read
        // the variable keeps the card it took.
        if (graphics::qtcard::pinned()) {
            graphics::qtcard::putBack();
            qInfo() << "Graphics choice: the graphics card given to Qt for a Vulkan start is taken back; this launch goes on with OpenGL";
        }
#endif
        if (markNotSaved) {
            // The view was not tried and the launch goes on with OpenGL: the earlier stage's mark, which the failed
            // write put back, guards nothing now. Stored empty, unwaited: once the settings can be written again
            // the file loses it, so the next start is silent and the tick stays as the notice says it was left.
            graphics::clearStartMark(false);
            graphics::setBackendStartNotice(graphics::BackendStartNotice::Kind::SettingsNotSaved, QStringList());
        } else {
            if (plan.untickAndSave) {
                if (plan.clearMarkInThatSave) {
                    graphics::clearStartMark(false);
                }
                graphics::untickVulkanSettingAndSave();
            }
            if (plan.notice != graphics::BackendStartNotice::Kind::None) {
                QStringList details = graphics::lossDetails(QStringLiteral("the view's start"), 0, probedCard(), probedDriver());
                details.removeAt(1);   // no result number belongs to a start that failed cleanly
                graphics::setBackendStartNotice(plan.notice, details);
            }
        }
        startWho = sd::Who::Nobody;
        return;
    }
    if (plan.untickAndSave) {
        graphics::untickVulkanSettingAndSave();
    }
    bool shown = false;
#if DARKRIDE_VULKAN_SETTING && defined(Q_OS_MACOS)
    if (plan.showSystemAlert && !markNotSaved) {
        const vulkannotice::Dialog words = vulkannotice::startCannotGoOnDialog();
        static const int ALERT_SECONDS = 120;
        DeadlockWatchdogThread::withPause([&] {
            shown = systemalert::mac::showClosingAlert(words.title, words.body, words.button, ALERT_SECONDS);
        });
    }
#endif
#if DARKRIDE_VULKAN_SETTING && defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // WINDOWS' TWIN of the block above (entry 63, N5c): the same words, unchanged (editor-ui's and mary's), in the
    // system's own message box, in front; the same 120 seconds; the watchdog paused around it. Before any world was
    // asked for: nothing of a world, a card or a driver is in the box.
    if (plan.showSystemAlert && !markNotSaved) {
        const vulkannotice::Dialog words = vulkannotice::startCannotGoOnDialog();
        static const int ALERT_SECONDS = 120;
        DeadlockWatchdogThread::withPause([&] {
            shown = systemalert::win::showClosingBox(words.title, words.body, ALERT_SECONDS);
        });
    }
#endif
    if (shown) {
        graphics::clearStartMark(true);   // said to a person in this launch, the untick on disk: the next start is silent
    }
    static const char* const LINE = "Graphics backend: Vulkan could not start for the view and this launch's panels and "
                                    "menus cannot be drawn without it; this launch ends here";
    const QString why = startError().isEmpty() ? QString() : QStringLiteral(" (%1)").arg(startError());
    qCritical().noquote().nospace() << LINE << why << " (exit code " << graphics::EXIT_CODE_AFTER_LOSS << ")";
    fprintf(stderr, "%s (exit code %d)\n", LINE, graphics::EXIT_CODE_AFTER_LOSS);
    syncLogBeforeExit();
    std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);
}

// THE 2D LAYER'S OWN PANEL COULD NOT START (a tick of the watch read it; the timer is gone by now and no world is
// presented yet). By sd::planAfterPanelFailure. A start asked by the checkbox is unticked and saved. The closing
// dialog is asked only with a person there, before any world was asked for and before the microphone started, and
// with something connected to show it; these are read here, from the app's own state, never from anything a
// script or a world can set:
//  - a world asked for: DomainSession::startingLocationChosen() (set before the start's first address is asked);
//  - the microphone started: the audio client exists. Its thread is started before the view (ApplicationStartup.cpp,
//    audioIO->startThread()) and nothing on this thread can say when its input opened, so an audio client that
//    exists COUNTS AS STARTED: in the app as it is, this path therefore always closes at once.
//    (So the first fact cannot decide anything today. If the second one is ever relaxed, the first is NOT enough
//    as it stands: a link handed over by a second launch, DomainSession::goToHandedOffUrl, or a dropped Snap,
//    Application::acceptSnapshot, can ask for a world before a starting location is chosen.)
// Everything else, and every start asked by the option: one line, the app closes with EXIT_CODE_AFTER_LOSS, the
// mark is left and the next start says it. No vehicle is told anything: no world has been presented to drive in.
void afterPanelCouldNotStart() {
    graphics::VulkanNotices* const notices = graphics::vulkanNotices();
    const bool worldAskedFor = qApp->getDomainSession().startingLocationChosen();
    const bool microphoneStarted = DependencyManager::isSet<AudioClient>();
    const sd::PanelFailurePlan plan = sd::planAfterPanelFailure(startWho, !unattendedStart, worldAskedFor, microphoneStarted,
                                                                notices->startCannotGoOnHasReceiver());
    if (plan.untickAndSave) {
        graphics::untickVulkanSettingAndSave();
    }
    if (plan.askClosingDialog) {
        clearMarkWhenTheDialogCloses = true;
        notices->noteStartCannotGoOn(graphics::lossDetails(QStringLiteral("the panels' and menus' start"), 0, probedCard(), probedDriver()));
        return;
    }
    static const char* const LINE = "Graphics backend: Vulkan's panels and menus could not start; Darkride closes now";
    qCritical().noquote().nospace() << LINE << " (exit code " << graphics::EXIT_CODE_AFTER_LOSS << ")";
    fprintf(stderr, "%s (exit code %d)\n", LINE, graphics::EXIT_CODE_AFTER_LOSS);
    fflush(stderr);
    graphics::exitAfterLoss();
}

// ONE TICK OF THE WATCH (four a second, the main thread): one acquire load of the last finished frame (the
// number of the newest frame drawn, handed over AND finished on the GPU; never the present loop's round count),
// the panel state's load, and the rules' compares. Nothing else unless the answer ends the timer.
void startWatchTick() {
    const sd::StartWatch::TickAnswer answer = startWatch.tick(gpu::vk::lastFinishedFrame(), panelStateNow(true));
    switch (answer) {
        case sd::StartWatch::TickAnswer::GoOn:
            return;
        case sd::StartWatch::TickAnswer::ClearMark:
            endStartWatchTimers();
            graphics::clearStartMark(false);   // unwaited: the settings' usual writer has it within seconds
            qInfo().noquote() << "Graphics backend: Vulkan start: frames are being shown; the start mark is cleared";
            return;
        case sd::StartWatch::TickAnswer::EndTimer:
            endStartWatchTimers();
            return;
        case sd::StartWatch::TickAnswer::GaveUp:
            endStartWatchTimers();
            qWarning().noquote() << "Graphics backend: Vulkan start: the limit passed without steady frames and started panels; the start's watch ends";
            return;
        case sd::StartWatch::TickAnswer::PanelFailed:
            endStartWatchTimers();
            afterPanelCouldNotStart();
            return;
    }
}

// The view has started: the watch begins, for the checkbox and for the option (an option start has no mark; its
// watch runs for the 2D layer's answer alone and never touches a mark).
void beginStartWatch() {
    startWatch.begin(startWho, gpu::vk::lastFinishedFrame());
    startWatchTimer = new QTimer();
    startWatchTimer->setInterval(1000 / sd::StartWatch::TICKS_A_SECOND);
    QObject::connect(startWatchTimer, &QTimer::timeout, startWatchTimer, [] { startWatchTick(); });
    startWatchTimer->start();
}

// startBackend: the Vulkan view's start and nothing else (VulkanDisplayPlugin.h, "THE START"). On success, and only
// then, the record's answers that differ from OpenGL's are set: once, before the graphics engine starts.
bool startVulkanView(QWindow* viewWindow, gpu::ViewWindowHooks& hooks) {
    const bool ticked = (startWho == sd::Who::Tick);
    // the mark says "view" on disk before the view's start is tried; not on disk = the view is not tried
    if (ticked && !graphics::writeStartMark(graphics::StartStage::View)) {
        startError() = QStringLiteral("the start mark could not be saved before the view's start");
        afterViewCouldNotStart(true);   // returns only where the launch can go on with OpenGL
        return false;
    }
    std::string error;
    if (!vkdisplay::startView(viewWindow, hooks, error)) {
        if (vkdisplay::startDeviceStoppedAnswering()) {
            endLaunchAfterFailedStart();
        }
        startError() = QString::fromStdString(error);
        afterViewCouldNotStart(false);   // returns only where the launch can go on with OpenGL
        return false;   // nothing left behind; the caller empties the record and calls backendCouldNotStart
    }
    viewStarted = true;
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // the marker of a silent end is MADE READY here, once, for a start asked by the checkbox: its path and its
    // line's fixed part, kept unchanged from now on. No file is touched. Not ready = such an end leaves no word.
    if (ticked && !graphics::silentend::makeReady(silentEndPath(), BuildInfo::VERSION.toLatin1(), silentEndCountForThisRun)) {
        qWarning().noquote() << "Graphics backend: Vulkan start: the silent-end marker could not be made ready";
    }
#endif
    // the mark says "frame" from here until the watch clears it. A write that fails here is said and the start
    // goes on: the view is up, and the mark of the stage before is what the disk still holds.
    if (ticked && !graphics::writeStartMark(graphics::StartStage::Frame)) {
        qWarning().noquote() << "Graphics backend: Vulkan start: the start mark could not be saved after the view's start";
    }
    beginStartWatch();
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
        startError() = QStringLiteral("its display plug-ins were asked for before the view's start");
        afterViewCouldNotStart(false);   // returns only where the launch can go on with OpenGL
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

// A loss, on the main thread: the watch is over, its timers go, and the mark is left as it is.
void endStartWatchAtALoss() {
    startWatch.end();
    endStartWatchTimers();
}

#endif

}   // namespace

void graphics::lossDialogIs(QDialog* dialog) {
#if DARKRIDE_VULKAN_BACKEND && DARKRIDE_VULKAN_SETTING
    losscut::dialogIs(dialog);
#else
    Q_UNUSED(dialog);
#endif
}

bool graphics::inputCutAfterLoss() {
#if DARKRIDE_VULKAN_BACKEND && DARKRIDE_VULKAN_SETTING
    return losscut::isOn();
#else
    return false;
#endif
}

// THE ONE WAY THE APP IS ASKED TO END AFTER A LOSS (close-at-once above, and the closing dialog's button after its
// save: the dialog's own code hands this function to its save-then-close step). Main thread only.
void graphics::exitAfterLoss() {
#if !DARKRIDE_VULKAN_BACKEND
    // a build with no Vulkan never loses a picture: the plain request is all it holds. 44 = graphics::EXIT_CODE_AFTER_LOSS
    // (VulkanSetting.h is not read in this shape: this file's unit test builds it without the setting's switch)
    QCoreApplication::exit(44);
#else
    if (clearMarkWhenTheDialogCloses) {
        // the closing dialog was sent and its button ends the app now: the start mark goes with the quit's own
        // save (unwaited here). A close at once sets this for one loss only: the one that leaves the Vulkan
        // setting as it was (afterTheUntick).
        clearMarkWhenTheDialogCloses = false;
        graphics::clearStartMark(false);
    }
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

void graphics::chooseBackend(const QString& asked, void (*beforeProbe)()) {
    // said at every start of a build that can run Vulkan, whatever is asked (the web helpers inherit the app's
    // environment either way); ApplicationStartup says them again once the log file exists
    for (const QString& note : graphics::startUpNotes()) {
        qInfo().noquote() << note;
    }
#if !DARKRIDE_VULKAN_BACKEND
    (void)beforeProbe;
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
    // Vulkan asked of a build that cannot run it: refused here, the one place the asking is read (the start option
    // and the DARKRIDE_GRAPHICS_BACKEND variable both arrive as "asked"). One fixed sentence, to the terminal and
    // the log, never a dialog; no Vulkan library is looked for.
    static const char* const REFUSAL = "Vulkan isn't part of this build, so Darkride is using its usual graphics (OpenGL).";
    fprintf(stderr, "%s\n", REFUSAL);
    choiceLine() = QStringLiteral("Graphics backend: OpenGL (Vulkan asked; not part of this build)");
    qInfo().noquote() << REFUSAL;
    qInfo().noquote() << choiceLine();
#else
    // THE DECISION (graphics/VulkanStartDecision.h, decideStart: the whole table is there). What is handed in:
    //  - asked: the start option's text. Its only two sources are the command line and the
    //    DARKRIDE_GRAPHICS_BACKEND variable (ClientOptions.cpp, options.graphicsBackend): no link, no message from a
    //    second launch and no file association carries it.
    //  - a launch that ends before a view (--protocolVersion <file>) reads and stores nothing, whatever is ticked.
    //  - the Vulkan checkbox and the start mark are read ONLY with nothing asked, in a build with the setting, on a
    //    platform whose panels and menus are drawn in Vulkan (VulkanSetting.h, PANELS_DRAWN_IN_VULKAN).
    sd::Inputs inputs;
    inputs.asked = sd::readAsked(asked);
    inputs.launchMakesAView = ClientOptions::get().protocolVersionFile.isEmpty();
    inputs.buildCanRunVulkan = true;
    inputs.panelsDrawnInVulkan = DARKRIDE_VULKAN_SETTING && graphics::PANELS_DRAWN_IN_VULKAN;
    inputs.tickedForThisVersion = &tickedForThisVersion;
    inputs.readMark = &graphics::readStartMark;
    inputs.markWriterStillRuns = &graphics::markWriterStillRuns;
    inputs.takeSilentEnd = &takeSilentEndStep;
    const sd::Decision decision = sd::decideStart(inputs);
    if (decision.optionNotKnown) {
        choiceLine() = QStringLiteral("Graphics backend: OpenGL (the backend asked for is not one this client knows: opengl or vulkan)");
        qInfo().noquote() << choiceLine();
        return;
    }
    if (decision.store == sd::Store::UntickAndClearMark
        && decision.notice == graphics::BackendStartNotice::Kind::SilentEndAgain) {
        // two runs in a row were ended with no dialog because graphics stopped responding: the same one saved
        // write (there is no mark: clearing it changes nothing), then the notice; this launch and the next draw
        // with OpenGL.
        untickAndClearMarkSaved();
        graphics::setBackendStartNotice(decision.notice, silentEndDetails(decision.silentEnd));
        qWarning().noquote() << "Graphics choice: the last two runs with Vulkan were ended after graphics stopped "
                                "responding; the Vulkan setting is now off and this start uses OpenGL";
        return;
    }
    if (decision.store == sd::Store::UntickAndClearMark) {
        // the last start with Vulkan left its mark: it never got as far as steady frames. One saved write, then
        // the notice; this launch and the next draw with OpenGL.
        untickAndClearMarkSaved();
        graphics::setBackendStartNotice(decision.notice, markDetails(decision.mark));
        qWarning().noquote().nospace() << "Graphics choice: the last start with Vulkan did not finish (step " << decision.mark.stage
                                       << "); the Vulkan setting is now off and this start uses OpenGL";
        return;
    }
    if (decision.silentEnd.found) {
        // the last run with Vulkan was ended with no dialog: said once, here. Nothing is stored. (A start that
        // then fails on its own account replaces this notice with its own: the newer thing is what is said.)
        const bool stillOn = decision.notice == graphics::BackendStartNotice::Kind::SilentEndLastTime;
        graphics::setBackendStartNotice(decision.notice, silentEndDetails(decision.silentEnd));
        qWarning().noquote() << (stillOn
            ? "Graphics choice: the last run with Vulkan was ended after graphics stopped responding; the Vulkan "
              "setting is still on, and one more such end in this run turns it off"
            : "Graphics choice: the last run with Vulkan was ended after graphics stopped responding; the Vulkan "
              "setting is off already and this start uses OpenGL");
    }
    if (decision.path != sd::Path::TryVulkan) {
        return;   // OpenGL, and nothing of Vulkan is touched
    }
    startWho = decision.who;
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    silentEndCountForThisRun = decision.silentEndCountForThisRun;
#endif

    // Is there a Vulkan library, and which GPU would it be. No device is created and no window is touched here;
    // the instance is destroyed again inside the probe. Found, the record is filled (the one place), and the
    // view's start (Application::initializeGL) tries Vulkan first.
    // A card asked for by name (--graphics-card, the command line only): handed to the Vulkan library's side
    // before the probe (a stored text; no library is opened by it), so the probe and the view's device read the
    // same text. A text that is not 1 to 64 plain characters is not guessed at: no Vulkan in this run, and nothing
    // is stored or said for the checkbox (no mark was written).
    const QString cardAsked = ClientOptions::get().graphicsCard;
    if (!cardAsked.isEmpty() && !vkutil::setAskedCard(cardAsked.toUtf8().toStdString())) {
        choiceLine() = graphics::lines::cardTextRefused();
        qInfo().noquote() << choiceLine();
        startWho = sd::Who::Nobody;
        return;
    }
    // THE ORDERED STEPS BEFORE THE VIEW (sd::runEarlySteps): for the checkbox the mark is written to disk FIRST
    // and the probe is never called without it; then the probe, the first call into a Vulkan library.
    beforeProbeStep = beforeProbe;
    sd::EarlySteps steps;
    steps.writeMark = &writeMarkStep;
    steps.probe = &probeStep;
    steps.untickAndClearMarkSaved = &untickAndClearMarkSaved;
    const sd::EarlyResult early = sd::runEarlySteps(startWho, steps);
    if (early.notice != graphics::BackendStartNotice::Kind::None) {
        graphics::setBackendStartNotice(early.notice, QStringList());
    }
    if (!probeRan) {
        // the mark could not be put on disk: Vulkan was not touched, the checkbox is as the person left it
        choiceLine() = QStringLiteral("Graphics backend: Vulkan asked, the settings could not be saved before it was tried; OpenGL");
        qWarning().noquote() << choiceLine();
        startWho = sd::Who::Nobody;
        return;
    }
    const vkutil::ProbeResult& found = probeFound();
    const QString took = probeTook();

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
        } else if (!early.vulkanChosen) {
            // the Mac: the picked GPU does not offer what the panels and menus need; said before Qt Quick's
            // graphics are named (main.cpp), so this launch carries on whole, on OpenGL
            line = QStringLiteral("Graphics backend: Vulkan asked, %1 does not offer what the panels and menus need (VK_EXT_metal_objects), layers %2, probe %3 ms; OpenGL")
                .arg(QString::fromStdString(found.gpuName), layerNames, took);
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
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            // THE PANELS' HALF OF A LOSS IS HANDED OVER HERE, ONCE: the main thread, at the start, before any panel
            // (the panels' code reads the two pointers only from a panel's own thread, and no panel exists yet).
            // Only a launch that chose the Vulkan view comes here: with OpenGL the two stay unset.
            hifi::qml::impl::setPanelDeviceRemovedHandler(&panelDeviceRemoved);
            hifi::qml::impl::setPanelStoppedAnsweringHandler(&panelStoppedAnswering);
#endif
            probedCard() = QString::fromStdString(found.gpuName);
            probedDriver() = QString::fromStdString(found.driverVersion);
            unattendedStart = !ClientOptions::get().testScript.isEmpty();
        }
    }
    if (!early.vulkanChosen) {
        startWho = sd::Who::Nobody;   // this launch draws with OpenGL: nothing later acts for the checkbox or the option
    }
    choiceLine() = line;
    qInfo().noquote() << line;
#endif
}

// THE ARRIVAL GATE (a world is presented), the first one of a run: the watch's timer is stopped and deleted here,
// whatever its count. For a start asked by the checkbox whose five seconds are not over, ONE single shot takes its
// place (the header; startWatchShot above) and the delay asked is said once, so a ride's read can name the one
// frame it lands in. With OpenGL, at every later arrival, and with false: one pointer test.
void graphics::startWatchWorldPresented(bool presented) {
#if !DARKRIDE_VULKAN_BACKEND
    (void)presented;
#else
    if (!presented || !startWatchTimer) {
        return;
    }
    const int shotMs = startWatch.gate();
    if (startWatchTimer) {
        startWatchTimer->stop();
        delete startWatchTimer;
        startWatchTimer = nullptr;
    }
    if (shotMs < 0) {
        endStartWatchTimers();   // nothing is left alive: the producer's pointer goes too
        return;
    }
    qInfo().noquote().nospace() << "Graphics backend: Vulkan start: the watch ends at the arrival; one check of the start mark in "
                                << shotMs << " ms";
    startWatchShot = new QTimer();
    startWatchShot->setSingleShot(true);
    QObject::connect(startWatchShot, &QTimer::timeout, startWatchShot, [] {
        // two loads, the rules' compares, and at most the unwaited clear; then this timer is gone for good
        const bool clear = startWatch.shotFired(gpu::vk::lastFinishedFrame(), panelStateNow(false));
        endStartWatchTimers();
        if (clear) {
            graphics::clearStartMark(false);
        }
    });
    startWatchShot->start(shotMs);
#endif
}

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// VULKAN GIVEN UP BEFORE THE VIEW (the header; N5c). main's start block only. The two tests first: an application
// object, or panels already switched, means this is not the moment it was made for, and then NOTHING is changed
// (after the switch the go-on path below would leave an OpenGL view over Direct3D 11 panels).
// afterViewCouldNotStart(false) is the "view could not start cleanly" path itself: with the panels not switched its
// plan is "go on", so it returns here (put-back, untick + mark cleared in ITS one save, the notice, startWho back
// to nobody). Then the record is emptied, as Application::initializeViewWithoutOpenGL does after a failed start,
// and the fall-back line is written: Application::initializeGL later finds an empty record and starts OpenGL.
void graphics::vulkanGivenUpBeforeTheView(const char* why) {
#if DARKRIDE_VULKAN_BACKEND
    if (!gpu::backendChoice().startBackend) {
        return;
    }
    if (QCoreApplication::instance() || hifi::qml::panelsOnDirect3D()) {
        qCritical() << "Graphics choice: giving Vulkan up before the view was asked too late; nothing is changed";
        return;
    }
    startError() = QString::fromLatin1(why);
    afterViewCouldNotStart(false);
    gpu::backendChoice() = gpu::BackendChoice();
    graphics::backendCouldNotStart();   // ends the build-ahead list (none was started) and writes the one line
#else
    Q_UNUSED(why);
#endif
}

// The probe's own three values, nothing worked out again. Main thread, from main's one start block.
bool graphics::panelsCard(int& listPlace, uint32_t& luidLow, int32_t& luidHigh) {
#if DARKRIDE_VULKAN_BACKEND
    if (!probeRan || !gpu::backendChoice().startBackend || !probeFound().luidValid || panelsCardPlaceFound() < 0) {
        return false;
    }
    listPlace = panelsCardPlaceFound();
    luidLow = probeFound().luidLow;
    luidHigh = probeFound().luidHigh;
    return true;
#else
    Q_UNUSED(listPlace);
    Q_UNUSED(luidLow);
    Q_UNUSED(luidHigh);
    return false;
#endif
}
#endif

// A CLEAN QUIT (Application::onAboutToQuit, right after the shutdown's first line). The rules' quit() runs the one
// tick a still-watching quit owes, acts on that tick's answer and applies rule (b): the mark is cleared only when
// frames were finishing recently, 20 or more in the run, and the panel state has not failed; never for a start
// asked by the option; never with the single shot pending. The clear is unwaited: the quit's own save of the
// settings writes it (Setting::cleanupSettingsSaveThread's saveAll). One load, no dialog, no close, no wait.
void graphics::startWatchQuit() {
#if DARKRIDE_VULKAN_BACKEND
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    lossReports.noteQuitBegun();   // before anything else: from here no loss ends the process by the number
#endif
    if (startWatch.state() == sd::StartWatch::State::NotBegun) {
        return;   // OpenGL, or a view that never started
    }
    const sd::StartWatch::QuitAnswer answer = startWatch.quit(gpu::vk::lastFinishedFrame(), panelStateNow(false));
    endStartWatchTimers();
    if (answer == sd::StartWatch::QuitAnswer::Clear) {
        graphics::clearStartMark(false);
    }
#endif
}
