//
//  QuitCheck.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "QuitCheck.h"
#include "QuitCheckMenus.h"

#include <memory>

#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#if !defined(Q_OS_MACOS) && !defined(QT_NO_SESSIONMANAGER)
#include <QtGui/QSessionManager>
#endif

#include <DependencyManager.h>
#include <MainWindow.h>

#include "Application.h"
#include "ClientOptions.h"
#include "CodeEditor.h"
#include "InterfaceLogging.h"
#include "Popup.h"
#include "editor/Editor.h"
#include "graphics/GraphicsBackendChoice.h"
#include "updater/Updater.h"

namespace quitcheck {

namespace {

const int TERRAIN_WAIT_MS = 15000;      // the longest a quit waits for the terrain's upload
const int TERRAIN_NOTICE_AFTER_MS = 400;  // a quick save shows no notice
const int SESSION_END_MS = 30000;       // a session's end that didn't come (another app said no) is forgotten

bool goingAheadNow { false };   // this quit was answered yes: the windows Qt closes next don't ask
bool asking { false };          // a check is waiting for the terrain or for the person's answer
bool sessionEnding { false };   // Windows, Linux: the session is ending (commitDataRequest)

bool systemEnding() {
    if (sessionEnding) {
        return true;
    }
#if defined(Q_OS_MACOS)
    bool fromSystem = false;
    return mac::isQuitEvent(fromSystem) && fromSystem;
#else
    return false;
#endif
}

// The terrain sculpting still waiting to be saved goes up now, and the quit waits for it: "" when it's saved (or
// there was nothing to save), else why not.
QString saveTerrain() {
    if (!DependencyManager::isSet<Editor>()) {
        return QString();
    }
    EditorTerrain& terrain = DependencyManager::get<Editor>()->terrain();
    if (!terrain.hasPendingSaves()) {
        return QString();
    }
    const int failuresBefore = terrain.saveFailures();
    terrain.flushSaves();
    qCDebug(interfaceapp) << "QuitCheck: saving the terrain before quitting";

    QElapsedTimer waited;
    waited.start();
    std::unique_ptr<popup::Notice> notice;
    QEventLoop loop;
    QTimer tick;
    tick.setInterval(50);
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
        if (!terrain.hasPendingSaves()) {
            loop.quit();
            return;
        }
        if (!terrain.isUploading()) {
            if (terrain.saveFailures() > failuresBefore) {
                loop.quit();   // it went up and didn't take: asking beats trying again for ever
                return;
            }
            terrain.flushSaves();   // changed again while it went up: now, not after the usual pause
        }
        if (!notice && waited.elapsed() > TERRAIN_NOTICE_AFTER_MS) {
            notice.reset(new popup::Notice(popup::appIcon(), QString("Saving your terrain") + QChar(0x2026),
                                           "Darkride quits when it's saved.", qApp->getWindow()));
            notice->show();
        }
        if (waited.elapsed() > TERRAIN_WAIT_MS) {
            loop.quit();
        }
    });
    tick.start();
    // the person's clicks and keys wait: nothing changes while the last of it goes up
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    tick.stop();
    notice.reset();

    if (!terrain.hasPendingSaves()) {
        qCDebug(interfaceapp) << "QuitCheck: the terrain is saved (" << waited.elapsed() << "ms)";
        return QString();
    }
    QString reason = terrain.saveFailures() > failuresBefore ? terrain.lastSaveError() : QString();
    if (reason.isEmpty()) {
        reason = "My Files took too long to answer";   // the terrain's file goes to the person's My Files
    }
    while (reason.endsWith('.')) {
        reason.chop(1);
    }
    qCWarning(interfaceapp) << "QuitCheck: the terrain isn't saved:" << reason;
    return reason;
}

// mary's words (11-08 16:41): one file named, several counted, as macOS does
bool ask(const QStringList& scripts, const QString& terrainReason) {
    const int count = scripts.size();
    // one script as the Code panel words it: its name in quotes, as one plain short line (ui/ShownName.h)
    const QString name = count == 1 ? scripts.first() : QString();
    const QString scriptsText = !name.isEmpty() ? name : count == 1 ? QString("1 script")
                                                                    : QString::number(count) + " scripts";
    QString title;
    QString text;
    if (terrainReason.isEmpty()) {
        title = "Quit without saving " + scriptsText + "?";
        text = count == 1 ? "Your changes to it will be lost." : "Your changes to them will be lost.";
    } else if (count == 0) {
        title = "Quit without saving your terrain?";
        text = "It couldn't be saved: " + terrainReason + ".";
    } else {
        title = "Quit without saving your terrain and " + scriptsText + "?";
        text = "Your terrain couldn't be saved: " + terrainReason + ". All these changes will be lost.";
    }
#if defined(Q_OS_MACOS)
    // asked from the Dock while Darkride is behind other apps: to the front first, so the question is seen (a client a
    // test script drives stays behind: it never takes the keyboard from whoever is at the Mac)
    if (isOutsideRequest()) {
        if (ClientOptions::get().testScript.isEmpty()) {
            mac::bringToFront();
            qCDebug(interfaceapp) << "QuitCheck: brought to the front to ask";
        } else {
            qCDebug(interfaceapp) << "QuitCheck: a test client stays behind to ask";
        }
    }
#endif
    qCDebug(interfaceapp) << "QuitCheck: asking:" << title << "| scripts" << scripts << "| terrain"
                         << (terrainReason.isEmpty() ? QString("saved") : terrainReason);
    popup::Alert alert(popup::appIcon(), title, text, QString(),
                       { { "Cancel", popup::Role::Cancel }, { "Discard Changes", popup::Role::Destructive } },
                       qApp->getWindow());
    alert.exec();
    const bool discard = alert.answer() == 1;
    qCDebug(interfaceapp) << "QuitCheck: answered" << (discard ? "Discard Changes" : "Cancel");
    if (!discard) {
        // Darkride stays open: a Restart to Update under way is called off, the update stays ready (updater/Updater.h)
        if (auto updater = DependencyManager::get<Updater>()) {
            updater->quitWasCancelled();
        }
    }
    return discard;
}

}

void install() {
    if (auto window = qApp->getWindow()) {
        window->setCloseCheck([] { return mayQuit(); });
    }
#if defined(Q_OS_MACOS)
    // A quit while a menu is still open or tracking (a script's quit, an outside quit, the app's own close after a lost
    // picture, a menu opened by an accessibility tool): Qt 6's exit() runs aboutToQuit, then tells its event loops to
    // end, but the main thread is inside AppKit's menu loop and exec() can't return under it, so the quit never
    // finished (placed by a sample, 11-26). The menus' tracking ends first, here, before the loops are told.
    // This slot is connected after the app's own (ApplicationStartup.cpp), so it runs after cleanupBeforeQuit. Ending
    // the tracking triggers no menu item, so no menu action runs after the cleanup; the menus close once this returns,
    // and their close reaches the app only as aboutToHide, whose slots only set a flag (libraries/ui Menu.cpp, the
    // Terrain and Vehicle editors' add menus, Make's More menu); none listens to a menu's hovering.
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] {
        // once: Qt 6's exit() sends aboutToQuit again when it is called inside a shutdown (seen 11-22)
        static bool walked = false;
        if (walked) {
            return;
        }
        walked = true;
        QElapsedTimer walk;
        walk.start();
        const int told = mac::endMenuTracking();
        // the walk's own time, so a slow quit is never put down to it by guess (performance, 11-26)
        qCDebug(interfaceapp).nospace() << "Quit: menus told to end their tracking: " << told << " in "
                                        << walk.nsecsElapsed() / 1.0e6 << " ms";
    });
#endif
#if !defined(Q_OS_MACOS) && !defined(QT_NO_SESSIONMANAGER)
    // the session ends (Windows, Linux): the quit that follows doesn't ask; if it doesn't come, it's forgotten. Not on
    // macOS, where Qt asks for it at every quit from outside the app, the Dock's too (the kit's 17:10 run): there the
    // quit Apple event's own reason says whether the system is ending the session
    QObject::connect(qApp, &QGuiApplication::commitDataRequest, qApp, [](QSessionManager&) {
        qCDebug(interfaceapp) << "QuitCheck: the session is ending";
        sessionEnding = true;
        QTimer::singleShot(SESSION_END_MS, qApp, [] { sessionEnding = false; });
    });
#endif
}

bool mayQuit() {
    if (goingAheadNow || qApp->isAboutToQuit()) {
        return true;
    }
    if (systemEnding()) {
        qCDebug(interfaceapp) << "QuitCheck: the system is ending the session: no question";
        goingAheadNow = true;
        return true;
    }
    if (asking) {
        return false;   // a second quit while the first one asks: the first one's answer stands
    }
    if (graphics::inputCutAfterLoss()) {
        // AFTER A LOST PICTURE NOTHING IS ASKED: from the input cut on, only the closing dialog takes clicks and
        // keys, so a "Quit without saving?" question could never be answered and the app would never close. The
        // closing dialog has already named the unsaved scripts; the terrain is saved as at any quit (once, 15 s at
        // most; saved or not, the log says which), and the quit goes ahead.
        asking = true;
        saveTerrain();
        asking = false;
        goingAheadNow = true;
        qCDebug(interfaceapp) << "QuitCheck: after a lost picture: no question";
        return true;
    }
    asking = true;
    const QString terrainReason = saveTerrain();
    const QStringList scripts = unsavedScriptNames();
    const bool nothing = scripts.isEmpty() && terrainReason.isEmpty();
    if (nothing) {
        qCDebug(interfaceapp) << "QuitCheck: nothing unsaved";
    }
    const bool yes = nothing || ask(scripts, terrainReason);
    asking = false;
    if (yes) {
        goingAheadNow = true;
    }
    return yes;
}

QStringList unsavedScriptNames() {
    return DependencyManager::isSet<CodeEditor>() ? DependencyManager::get<CodeEditor>()->unsavedNames() : QStringList();
}

void closeAfterSaving(std::function<void()> exit) {
    if (!goingAheadNow && !qApp->isAboutToQuit() && !asking) {
        asking = true;   // a quit asked for meanwhile waits for this one
        saveTerrain();   // once, 15 s at most; saved or not (the log says which), the app closes
        asking = false;
        goingAheadNow = true;
    }
    if (exit) {
        exit();
    } else {
        QCoreApplication::exit(0);   // what quit() is; no window is asked first
    }
}

void askThenQuit() {
    if (mayQuit()) {
        qApp->quit();
    }
}

bool isOutsideRequest() {
#if defined(Q_OS_MACOS)
    bool fromSystem = false;
    if (!mac::isQuitEvent(fromSystem)) {
        return false;
    }
    qCDebug(interfaceapp) << "QuitCheck: a quit from outside the app," << (fromSystem ? "the system's" : "a person's");
    return !fromSystem;
#else
    return false;
#endif
}

void goingAhead() {
    goingAheadNow = true;
}

}
