//
//  main.cpp
//  interface/src
//
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include <atomic>
#include <cstring>
#include <memory>
#include <thread>

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QSemaphore>
#include <QThreadPool>
#include <QTranslator>
#include <QtNetwork/QSslConfiguration>

#include <BuildInfo.h>
#include <SharedUtil.h>
#include <StartupProfiler.h>
#include <NetworkAccessManager.h>
#include <PathUtils.h>
#include <gl/GLHelpers.h>

#include "AddressManager.h"
#include "Application.h"
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtWebEngineQuick/QtWebEngineQuick>
#endif
#include "ClientOptions.h"
#include "graphics/GraphicsBackendChoice.h"
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Windows' panels and web pages on the 3D view's card when Vulkan was chosen (entry 63; the lines after the Mac's
// block below)
#include <gpu/BackendChoice.h>
#include "graphics/QtCardVariable.h"
// and the panels themselves on Direct3D 11 (N5c, the switch): the same block
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>
#include <qml/PanelPictures.h>
#include <qml/impl/D3D11Surfaces.h>   // setPanelsAdapter only
#endif
#include "InterfaceLogging.h"
#include "MacWebEngineFolder.h"
#include "MainWindow.h"
#include "SingleInstance.h"

#include "Profile.h"

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// the Mac's panels when Vulkan was chosen for the view (entry 61; the lines after graphics::chooseBackend below)
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>
#include <gpu/BackendChoice.h>
#include <qml/PanelPictures.h>
#endif

#ifdef Q_OS_WIN
#include <Windows.h>
#endif

#ifdef Q_OS_MACOS
#include "MacAutoFill.h"
#endif

extern const char EXIT_CODE_PROPERTY[];   // ApplicationShutdown.cpp's; set on the app after the event loop ends

namespace {
// Qt's TLS set-up, warmed on a pool thread from the top of main(); on Windows joined before the Application is built
struct TlsWarmup {
    QSemaphore done;                   // released when the set-up is over
    std::atomic<bool> started { false };  // the pool has begun it (for the log line, if the join times out)
};
// The join is Windows' alone: Qt 6.11's Schannel backend deadlocked when two threads made its first set-up at once
// (11-10), and there the set-up takes under a millisecond, so the join costs nothing. On the Mac the set-up takes about
// 130 ms: a join would hold the main thread for most of it (0.14 s on every start, performance 11-11), and its backend
// has never shown the deadlock, so the warm-up runs on beside the Application's construction there.
#if defined(Q_OS_WIN)
constexpr bool TLS_WARMUP_JOINED = true;
#else
constexpr bool TLS_WARMUP_JOINED = false;
#endif
// Generous: the slow case is a cold Windows start, the system's root certificates read for the first time after a boot
const int TLS_WARMUP_JOIN_TIMEOUT_MS = 15000;

// THE JOIN, in one place, because it can be asked twice in a start: before the Vulkan probe of a start asked by the
// Vulkan checkbox (graphics::chooseBackend's beforeProbe), and where it always was, before the Application is
// built. The semaphore is released once, so only the FIRST call waits; a second call answers at once from what the
// first one found (a second real wait would sit out its whole timeout and say "NOT FINISHED" falsely). Windows
// only (TLS_WARMUP_JOINED); elsewhere nothing calls it. The main thread's alone.
struct TlsJoin {
    std::shared_ptr<TlsWarmup> warmup;   // set by main() when the warm-up is started
    bool asked { false };
    bool finished { false };             // the warm-up was over when the wait returned
    qint64 waitMs { 0 };
};
TlsJoin& tlsJoin() {
    static TlsJoin join;
    return join;
}
void joinTlsWarmup() {
    TlsJoin& join = tlsJoin();
    if (join.asked || !join.warmup) {
        return;
    }
    join.asked = true;
    QElapsedTimer timer;
    timer.start();
    const int step = StartupProfiler::begin("main: join the TLS warm-up (a wait only while it still runs)");
    join.finished = join.warmup->done.tryAcquire(1, TLS_WARMUP_JOIN_TIMEOUT_MS);
    StartupProfiler::end(step);
    join.waitMs = timer.elapsed();
}

#ifdef Q_OS_WIN
// Velopack's installer (the Windows install and its updates) runs the app's program with one hook word and a version
// while it installs, updates (the old program before the swap, the new one after) and uninstalls, waits up to 15 s for
// it to end, then kills it. Darkride has nothing to do at any of them, so such a run ends at once: no window, no
// settings, no log, no running marker (a killed run would read as a crash at the next start).
bool isVelopackHook(int argc, const char* argv[]) {
    if (argc < 2 || !argv[1]) {
        return false;
    }
    static const char* const HOOKS[] = { "--veloapp-install", "--veloapp-updated", "--veloapp-obsolete",
                                         "--veloapp-uninstall" };
    for (const char* hook : HOOKS) {
        if (std::strcmp(argv[1], hook) == 0) {
            return true;
        }
    }
    return false;
}
#endif
}

int main(int argc, const char* argv[]) {
#ifdef Q_OS_WIN
    if (isVelopackHook(argc, argv)) {   // before anything at all: it only reads the command line
        return 0;
    }
#endif
    // FIRST, before any thread, child process or Qt object: a build that can run Vulkan removes the VK_ and MVK_
    // environment variables (graphics/GraphicsBackendChoice.h); nothing in a build that cannot
    graphics::clearVulkanEnvironment();
    StartupProfiler::start();
    // Windows and Linux: the interface follows the display's scale (at 150 % on a 4K screen everything was a third of
    // its size), at the exact factor rather than rounded to a whole one; before the QApplication. macOS scales on its
    // own and is unchanged
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Qt 6: the panels' QML is drawn for Qt 5's default Controls style, which Qt 6 calls "Basic"; left alone, Qt 6 picks
    // the platform's native style (macOS), which ignores our custom backgrounds, ticks and slider handles. A style the
    // user's environment already names is kept. Before the QML engine starts
    if (!qEnvironmentVariableIsSet("QT_QUICK_CONTROLS_STYLE")) {
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    }
    // The docked panels' windows (ui/QmlDock.h) draw on the main thread, as a QQuickWidget does: Qt's threaded loop would
    // make their GL contexts current on a render thread, where macOS traps the context's update on a resize
    // (team/rendering/QT6-R1-ENTRY.md). Here, not at the first dock: setenv racing another thread's getenv isn't safe
    if (!qEnvironmentVariableIsSet("QSG_RENDER_LOOP")) {
        qputenv("QSG_RENDER_LOOP", "basic");
    }
#endif
    StartupProfiler::phase("main: surface format, application name, command line");
#ifdef Q_OS_MACOS
    // before anything of AppKit's runs: AutoFill is set up when the app first becomes active
    disableMacAutoFill();
    // the panels stay ordinary widgets beside the native 3D view: by default Qt makes a native widget's neighbours
    // native too, and Qt won't drag a docked panel that has a native window of its own on macOS (it pops it out where
    // it was docked and ends the drag with a made-up mouse release: the drag Caity lost, 10-27); before any widget
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);

    auto format = getDefaultOpenGLSurfaceFormat();
    // Deal with some weirdness in the chromium context sharing on Mac.
    // The primary share context needs to be 3.2, so that the Chromium will
    // succeed in it's creation of it's command stub contexts.  
    format.setVersion(3, 2);
    // This appears to resolve the issues with corrupted fonts on OSX.  No
    // idea why.
    qputenv("QT_ENABLE_GLYPH_CACHE_WORKAROUND", "true");
    // QML's XMLHttpRequest may read and write local files in this Qt (it only warns that a future Qt will refuse):
    // the app's own QML never needs that, and no QML from anywhere else should have it
    qputenv("QML_XHR_ALLOW_FILE_READ", "0");
    qputenv("QML_XHR_ALLOW_FILE_WRITE", "0");
	// https://i.kym-cdn.com/entries/icons/original/000/008/342/ihave.jpg
    QSurfaceFormat::setDefaultFormat(format);
#endif

#if defined(Q_OS_WIN) 
    // Check the minimum version of 
    if (gl::getAvailableVersion() < gl::getRequiredVersion()) {
        MessageBoxA(nullptr, "Darkride requires OpenGL 4.1 or higher", "Unsupported", MB_OK);
        return -1;
    }
#endif

    setupHifiApplication(BuildInfo::INTERFACE_NAME);

    ClientOptions::parse(argc, argv);
    const ClientOptions& options = ClientOptions::get();

    StartupProfiler::phase("main: tracer");
    auto tracer = DependencyManager::set<tracing::Tracer>();
    if (!options.traceFile.isEmpty()) {
        tracer->startTracing();
    }
   
    PROFILE_SYNC_BEGIN(startup, "main startup", "");

    QElapsedTimer startupTime;
    startupTime.start();

    StartupProfiler::phase("main: settings (Setting::init)");
    Setting::init();

    // The TLS backend's first use loads it and the system's root certificates, about 130 ms on this Mac, and it used to
    // fall on the main thread at start-up: inside the keypair request in a fresh home, inside the profile request in a
    // signed-in one. Warmed on a pool thread here, beside the steps below. On Windows it is joined before the
    // Application is built (below, TLS_WARMUP_JOINED), so no other thread uses TLS while it runs: two threads in that
    // first set-up at once deadlocked a Windows start in Qt 6.11's Schannel backend (11-10, the keypair check and this
    // warm-up each waiting on a lock inside the backend, until the deadlock watchdog ended the process). Nothing
    // between here and the join uses TLS. Elsewhere a first use that comes sooner waits on the backend's own lock.
    auto tlsWarmup = std::make_shared<TlsWarmup>();
    tlsJoin().warmup = tlsWarmup;
    QThreadPool::globalInstance()->start([tlsWarmup] {
        tlsWarmup->started = true;
        QSslConfiguration::defaultConfiguration();
        tlsWarmup->done.release();
    });



    StartupProfiler::phase("main: single-instance check, scripts path");
    SingleInstance singleInstance(options.allowMultipleInstances, options.hasUrl, options.url);
    if (singleInstance.anotherIsRunning()) {
        return EXIT_SUCCESS;
    }
    // The graphics backend of this launch (graphics/GraphicsBackendChoice.h; the rules are VulkanStartDecision.h's).
    // With nothing asked by the start option and nothing ticked: OpenGL, and nothing of Vulkan is touched. Here, so
    // that a launch handed to a running client never probes. On Windows a start asked by the Vulkan checkbox joins
    // the TLS warm-up before the Vulkan library is first opened (no other thread is inside Qt's TLS set-up while
    // driver and overlay libraries load); every other start joins where it always did, below.
    StartupProfiler::phase("main: graphics decision");
    graphics::chooseBackend(options.graphicsBackend, TLS_WARMUP_JOINED ? &joinTlsWarmup : nullptr);
    // (its own phase, so "main: graphics decision" times chooseBackend alone)
    StartupProfiler::phase("main: graphics API, scripts path");
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The Mac's panels when Vulkan was chosen for the view (master plan entry 61): Qt Quick draws them with Metal into
    // shared surfaces, since the view has no OpenGL to sample a panel's texture with. The run's ONE value for that
    // (qml/PanelPictures.h) and Qt Quick's graphics API are named together, here, once: before the application
    // object below, so before any QQuickWindow, any panel surface and any thread that reads the value. With OpenGL
    // chosen (the record's start function empty) neither is touched and the first panel surface names OpenGL as
    // always (SharedObject.cpp). From here this run's panels cannot go back to OpenGL.
    if (gpu::backendChoice().startBackend) {
        hifi::qml::setPanelsOnMetal();
        if (hifi::qml::panelsOnMetal()) {
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Metal);
        }
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Windows when Vulkan was chosen for the view (master plan entry 63, the two-card laptop): Qt's Direct3D 11
    // start, and Qt's web engine after it, take their graphics card from QT_D3D_ADAPTER_INDEX, and with nothing
    // there they take the first card Windows lists, which on a two-card laptop is not the view's. So the view's
    // card is named for Qt here, once: before the application object below, so before any QQuickWindow, any panel,
    // any web page and any child process. With OpenGL chosen nothing here runs and the variable is the launch's.
    //  - The TLS warm-up is joined first on EVERY Vulkan-chosen start (a start asked by the checkbox joined it
    //    before its probe, and this answers at once; a start asked by the option joins here instead of below), so
    //    no other thread of ours runs while the environment is written, when the join found the warm-up finished.
    //    A join that gave up after its 15 s leaves that one thread alive at the write (a named limit:
    //    graphics/QtCardVariable.h).
    //  - What the launch had for the variable is saved, and put back if the view cannot start and this launch goes
    //    on with OpenGL (graphics/QtCardVariable.h; GraphicsBackendChoice.cpp, afterViewCouldNotStart).
    //  - Qt is never handed "no place": by the probe a launch that chose Vulkan has one (it refuses Vulkan
    //    otherwise), and if that ever stopped holding the variable is left as the launch had it and one line says so.
    // THE SWITCH (N5c): the panels themselves. In this order, each step only after the one before it held:
    //   1. the view's card is read from the probe's own answer (graphics::panelsCard: its place and its id; no
    //      setting, no environment, nothing a script or a world can write);
    //   2. the place is given to Qt (graphics::qtcard::pin);
    //   3. the card's id is given to the panels (hifi::qml::impl::setPanelsAdapter): every panel's Direct3D 11
    //      device must be on it (D3D11RenderHandler::prepareWindow reads it);
    //   4. ONLY THEN the run's one value is set (hifi::qml::setPanelsOnDirect3D), and Qt Quick is told Direct3D 11
    //      only if the value reads true.
    // So no run has the value true without a card named for its panels. From step 4 this run's panels cannot go
    // back to OpenGL, as on the Mac: a view that cannot start afterwards ends the launch (GraphicsBackendChoice.cpp,
    // afterViewCouldNotStart).
    // IF STEP 1 OR 2 FAILS, or the value does not read true after step 4 (none can happen: the probe refuses Vulkan
    // without a place, and no application object exists yet): VULKAN IS GIVEN UP HERE, before any Qt object, panel
    // or view exists (graphics::vulkanGivenUpBeforeTheView): the pin is put back, a start asked by the checkbox is
    // unticked and its mark cleared in one save, the usual "could not start" notice is kept for the app, and this
    // launch opens with OpenGL. What a person sees: Darkride with its usual graphics and that notice.
    if (gpu::backendChoice().startBackend) {
        joinTlsWarmup();
        int place = -1;
        uint32_t luidLow = 0;
        int32_t luidHigh = 0;
        if (graphics::panelsCard(place, luidLow, luidHigh) && graphics::qtcard::pin(place)) {
            qInfo() << "Graphics choice: Qt's panels and web pages are given the 3D view's graphics card, place" << place
                    << "in the list of cards";
            hifi::qml::impl::setPanelsAdapter(luidLow, luidHigh);
            hifi::qml::setPanelsOnDirect3D();
            if (hifi::qml::panelsOnDirect3D()) {
                QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
                qInfo() << "Graphics choice: the panels and menus are drawn with Direct3D 11 on that card and shared with the 3D view";
            } else {
                // the card's id stays set: read by nothing in this run (its two readers are the Direct3D handler's)
                graphics::vulkanGivenUpBeforeTheView("the panels and menus could not be set to Direct3D 11");
            }
        } else {
            graphics::vulkanGivenUpBeforeTheView("its graphics card has no place in the list of cards for the panels and menus");
        }
    }
#endif
    // this needs to be done here in main, as the mechanism for setting the
    // scripts directory appears not to work.  See the bug report
    // https://highfidelity.fogbugz.com/f/cases/5759/Issues-changing-scripts-directory-in-ScriptsEngine
    if (!options.scriptsPath.isEmpty()) {
        QDir scriptsPath(options.scriptsPath);
        if (scriptsPath.exists()) {
            PathUtils::defaultScriptsLocation(scriptsPath.path());
        }
    }


    StartupProfiler::phase("main: Application::initPlugins");
    // the preferred and disabled plug-ins, before the Application constructor creates the GL context and activates them
    Application::initPlugins(options);

    int exitCode;
    {
        StartupProfiler::phase("main: running marker, arguments");
        // --cache <dir> before the first local data file: the marker is written here and removed at shutdown, and
        // both must name the same folder
        PathUtils::setAppLocalDataPathOverride(options.cacheDirectory);
        RunningMarker runningMarker(RUNNING_MARKER_FILENAME);
        bool runningMarkerExisted = runningMarker.fileExists();
        runningMarker.writeRunningMarkerFile();

        // Extend argv to enable WebGL rendering
        // (only the words that may hold options: none after a "--", where the link of a link start stands;
        // ClientOptions has read that already)
        std::vector<const char*> argvExtended(&argv[0], &argv[ClientOptions::optionWordCount(argc, argv)]);
        argvExtended.push_back("--ignore-gpu-blacklist");
        int argcExtended = (int)argvExtended.size();

        PROFILE_SYNC_END(startup, "main startup", "");
        PROFILE_SYNC_BEGIN(startup, "app full ctor", "");
        StartupProfiler::phase("Application: QApplication, main window, file logger");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        // Qt 6 wants the web engine initialized before the application object (it sets AA_ShareOpenGLContexts and
        // Chromium's early state; our Qt 5 code skipped it and set Chromium's share context by hand after the GL
        // view existed, ApplicationStartup.cpp:1746). Without it, on macOS 26 every web helper failed its Mach port
        // rendezvous with the browser process ("Permission denied", the helper taking launchd for its parent), while a
        // 20-line QtWebEngineQuick app with this call worked (11-05 runs 15-23). The share context Qt makes at start
        // is the 3.2 core one main sets as the default format, and initializeGL takes an existing global share
        // context as it did when QtWebEngineWidgets made one.
#ifndef Q_OS_MACOS
        // Qt's share context takes the default format of this moment. macOS set it above; elsewhere it was only set in
        // openWindow(), after the application object, which would leave Qt's context on Qt's own default, not core
        QSurfaceFormat::setDefaultFormat(getDefaultOpenGLSurfaceFormat());
#endif
        // the empty folder the web helpers of an earlier run left inside the app (it breaks the app's code signature),
        // removed before any helper of this run starts; its log line waits for the log file, which comes with the
        // Application. On the Mac only: elsewhere this does nothing.
        const QString webEngineFolderNote = removeWebEngineStrayFolder();
        QtWebEngineQuick::initialize();
#endif
        // The TLS warm-up's join on Windows (its start is above): from here on any thread may use TLS. It is normally
        // over by now, and the wait is 0.
        qint64 tlsJoinWaitMs = 0;
        QString tlsJoinTimedOut;  // empty when the join found the warm-up finished, or there was no join
        if (TLS_WARMUP_JOINED) {
            joinTlsWarmup();   // answers at once when a start asked by the Vulkan checkbox joined before its probe
            const bool tlsWarmedUp = tlsJoin().finished;
            tlsJoinWaitMs = tlsJoin().waitMs;
            // Nothing but the warm-up has used TLS yet, so a warm-up still running is slow or stuck on its own, not
            // deadlocked with this thread. The main thread goes on; its first TLS use waits on the backend's lock.
            if (!tlsWarmedUp) {
                tlsJoinTimedOut = QString("TLS warm-up NOT FINISHED after %1 ms (%2): going on without it; the first "
                                          "TLS use on any thread waits for it")
                    .arg(tlsJoinWaitMs)
                    .arg(tlsWarmup->started ? QString("running, slow or stuck in Qt's TLS set-up on its own")
                                            : QString("never started: the thread pool had not run it"));
                // the console: the log file comes with the Application
                qCWarning(interfaceapp).noquote() << tlsJoinTimedOut;
            }
        }
        Application app(argcExtended, const_cast<char**>(argvExtended.data()), startupTime, runningMarkerExisted);
        PROFILE_SYNC_END(startup, "app full ctor", "");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (!webEngineFolderNote.isEmpty()) {
            qCDebug(interfaceapp).noquote() << "Start:" << webEngineFolderNote;
        }
#endif
        if (!TLS_WARMUP_JOINED) {
            // the Mac and Linux: the warm-up runs on beside the Application's construction, with no join and no line
        } else if (tlsJoinTimedOut.isEmpty()) {
            // debug, as the start-up table is: the Application has set its log rules by now, and they hide hifi.*.info
            // unless Developer > Verbose Logging is on
            qCDebug(interfaceapp) << "TLS warm-up joined before the Application was built; the main thread waited"
                                  << tlsJoinWaitMs << "ms";
        } else {
            qCWarning(interfaceapp).noquote() << tlsJoinTimedOut;
        }

        StartupProfiler::phase("main: local server, system information, translator");

        QTimer exitTimer;
        if (options.traceDuration > 0.0f) {
            exitTimer.setSingleShot(true);
            QObject::connect(&exitTimer, &QTimer::timeout, &app, &Application::quit);
            exitTimer.start(int(1000 * options.traceDuration));
        }


        // later launches hand their address to this client (SingleInstance)
        QObject::connect(&singleInstance, &SingleInstance::connected, &app.getDisplay(), &Display::raiseWindow);
        // (not after a lost picture: from the input cut on, an address from outside goes nowhere; the launch that
        // handed it over has ended already, and this app is about to close. The first one dropped writes ONE fixed
        // line, without the address; later ones write nothing. SingleInstance and DomainSession both live on the
        // main thread and the context object is the DomainSession, so this runs on the main thread, as the slot
        // it replaces did, and never after the DomainSession has gone.)
        QObject::connect(&singleInstance, &SingleInstance::urlHandedOff, &app.getDomainSession(), [&app](const QString& url) {
            if (graphics::inputCutAfterLoss()) {
                static bool said = false;
                if (!said) {
                    said = true;
                    qCWarning(interfaceapp, "An address handed over by another launch was not followed: the picture is lost and the app is closing");
                }
                return;
            }
            app.getDomainSession().goToHandedOffUrl(url);
        });
        singleInstance.listen();

        printSystemInformation();

        if (options.ignoredStartWords > 0) {
            // the count only: a start word can hold anything (a path, a token), so its text never reaches the log
            qCInfo(interfaceapp, "A start word that is not a link was ignored (%d words)", options.ignoredStartWords);
        }
        if (options.hasUrl) {
            app.overrideEntry();
        }
        if (!options.displayName.isEmpty()) {
            app.forceDisplayName(options.displayName);
        }
        if (options.hasTokens) {
            app.forceLoginWithTokens(options.tokens);
        }

        QTranslator translator;
        translator.load("i18n/interface_en");
        app.installTranslator(&translator);
        qCDebug(interfaceapp, "Created QT Application.");
        StartupProfiler::logReport();
        exitCode = app.exec();
        // the code the loop was asked to end with (44 after a lost picture: graphics::exitAfterLoss) goes with the app
        // into ~Application, which ends the process itself on Windows (ApplicationShutdown.cpp)
        app.setProperty(EXIT_CODE_PROPERTY, exitCode);
        // a quit's checkpoint (with ~Application's): a quit that hangs is placed by the last of these lines in the log
        qCDebug(interfaceapp, "Quit: the event loop has ended (its last deferred deletes delivered); the app is taken down next");
        singleInstance.close();

        if (!options.traceFile.isEmpty()) {
            tracer->stopTracing();
            // a relative name lands in Documents (FileUtils::computeDocumentPath), an absolute path where it says
            tracer->serialize(options.traceFile);
        }
    }

    qCDebug(interfaceapp, "Normal exit.");
#if !defined(DEBUG) && !defined(Q_OS_LINUX)
    // HACK: exit immediately (don't handle shutdown callbacks) for Release build
    _exit(exitCode);
#endif
    return exitCode;
}
