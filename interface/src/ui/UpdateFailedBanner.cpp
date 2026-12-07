//
//  UpdateFailedBanner.cpp
//  interface/src/ui
//
//  The banner for an update that didn't install (see UpdateFailedBanner.h). The wait for the first arrival is the view
//  reset banner's (ui/ViewResetBanner.cpp), line for line.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
#include "UpdateFailedBanner.h"

#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVariantMap>

#include <DependencyManager.h>
#include <MainWindow.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "scripting/WindowScriptingInterface.h"
#include "ui/Popup.h"
#include "updater/Updater.h"

namespace updatefailedbanner {

namespace {

// mary: the unprompted kind, about ten seconds in the corner (COMPONENTS.md; 1.1.5 has the 10 s only)
const int SHOWN_MS = 10000;
// once the world is shown and no loading screen is up: a moment for the first frames before the banner comes
const int SETTLE_MS = 1000;
// the loading screen's "up" is the system script's call (Window.setLoadingScreen), which any script can make: from
// the moment the world is shown it holds the banner this long at most (as the view reset banner)
const int LOADING_HOLD_MS = 30000;

QObject* watch = nullptr;     // the connections and the hold's timer, until the banner's moment; gone after it
Kind startKind = Kind::InstallFailed;   // what the Updater said at the start; the banner says only that
QTimer* holdLimit = nullptr;
bool worldShown = false;
bool loadingScreenUp = false;
bool holdSpent = false;
bool settling = false;

// the failure the Updater reports now, when it is one the banner speaks for: an install that didn't happen
// (InstallFailed), or on Windows an update a quit found expired or changed (Expired, Refused; set at the start)
bool failedNow(Kind* kind) {
    auto updater = DependencyManager::get<Updater>();
    if (!updater || updater->state() != Updater::State::Failed) {
        return false;
    }
    switch (updater->failureKind()) {
        case Updater::FailureKind::InstallFailed:
            *kind = Kind::InstallFailed;
            return true;
        case Updater::FailureKind::Expired:
            *kind = Kind::Expired;
            return true;
        case Updater::FailureKind::Refused:
            *kind = Kind::Refused;
            return true;
        default:
            return false;
    }
}

// the Updater says now what it said at the start. A Check for Updates pressed before the banner's moment moves it on,
// and the banner would then be out of date
bool stillFailed() {
    Kind now = Kind::InstallFailed;
    return failedNow(&now) && now == startKind;
}

void check();

void show() {
    settling = false;
    if (!watch) {
        return;
    }
    // a hop started during the settle: its loading screen (or its arrival) is waited for as the first one was
    if (!worldShown || (loadingScreenUp && !holdSpent)) {
        check();
        return;
    }
    // nothing more to wait for: the connections and the timer go, whatever the banner then does
    watch->deleteLater();
    watch = nullptr;
    holdLimit = nullptr;
    auto window = qApp->getWindow();
    if (qApp->isAboutToQuit() || !window || !window->isVisible()) {
        return;
    }
    if (qApp->isHMDMode()) {
        // a desktop banner the wearer wouldn't see, and not kept for a later start (mary): the Settings line says it
        qCDebug(interfaceapp) << "update failed banner: not shown, in a headset";
        return;
    }
    if (!stillFailed()) {
        qCDebug(interfaceapp) << "update failed banner: not shown, the Updater has moved on";
        return;
    }
    auto updater = DependencyManager::get<Updater>();
    qCDebug(interfaceapp) << "update failed banner: shown";
    new popup::Banner(popup::appIcon(), QString(), words(startKind, updater->updateVersion()), window, SHOWN_MS);
}

void check() {
    if (!watch || !worldShown || settling) {
        return;
    }
    if (loadingScreenUp && !holdSpent) {
        if (!holdLimit->isActive()) {
            holdLimit->start();
        }
        return;
    }
    settling = true;
    QTimer::singleShot(SETTLE_MS, watch, show);
}

}  // namespace

void install() {
    if (watch) {
        return;
    }
    // nothing to say this start (the usual case): no connection is made
    if (!failedNow(&startKind)) {
        return;
    }
    qCDebug(interfaceapp) << "update failed banner: waiting for the first arrival";
    watch = new QObject(qApp);
    holdLimit = new QTimer(watch);
    holdLimit->setSingleShot(true);
    holdLimit->setInterval(LOADING_HOLD_MS);
    QObject::connect(holdLimit, &QTimer::timeout, watch, [] {
        holdSpent = true;
        check();
    });
    // the world is shown: the arrival gate itself (physics on)
    // (a hop before the banner's moment: its arrival is waited for, and the hold counts again from it)
    QObject::connect(&qApp->getDomainSession(), &DomainSession::physicsEnabledChanged, watch, [](bool enabled) {
        if (!watch) {
            return;   // the banner's moment has passed; the connection goes with the watch
        }
        worldShown = enabled;
        if (enabled) {
            holdSpent = false;
            holdLimit->stop();
            check();
        }
    });
    // only the screen's one true-or-false is read, never the world's name, author or picture
    auto window = DependencyManager::get<WindowScriptingInterface>();
    if (!window) {
        qCWarning(interfaceapp) << "update failed banner: no loading screen to wait for";
        return;
    }
    QObject::connect(window.data(), &WindowScriptingInterface::loadingScreenChanged, watch, [](const QVariantMap& state) {
        loadingScreenUp = state.value(QStringLiteral("up")).toBool();
        check();
    });
}

}  // namespace updatefailedbanner
