//
//  ViewResetBanner.cpp
//  interface/src/ui
//
//  The banner for a stored view setting the start couldn't use (see ViewResetBanner.h).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
#include "ViewResetBanner.h"

#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVariantMap>

#include <DependencyManager.h>
#include <MainWindow.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "scripting/RenderScriptingInterface.h"
#include "scripting/WindowScriptingInterface.h"
#include "ui/Popup.h"

namespace viewresetbanner {

namespace {

// mary 12-02: about ten seconds in the corner
const int SHOWN_MS = 10000;
// once the world is shown and no loading screen is up: a moment for the first frames before the banner comes
const int SETTLE_MS = 1000;
// the loading screen's "up" is the system script's call (Window.setLoadingScreen), which any script can make: from
// the moment the world is shown it holds the banner this long at most (after that moment the screen itself waits at
// most 10 s more for the avatar: worldLoading.js, AVATAR_GRACE)
const int LOADING_HOLD_MS = 30000;

QObject* watch = nullptr;     // the connections and the hold's timer, until the banner is shown; gone after it
QTimer* holdLimit = nullptr;
bool worldShown = false;
bool loadingScreenUp = false;
bool holdSpent = false;
bool settling = false;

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
        return;   // nothing said this run; the record isn't taken
    }
    if (qApp->isHMDMode()) {
        // a desktop banner the wearer wouldn't see: the reset stands, the log says it
        qCDebug(interfaceapp) << "view reset banner: not shown, in a headset";
        return;
    }
    // taken only now, as the take clears the record (RenderScriptingInterface.h)
    const QString text = RenderScriptingInterface::getInstance()->takeViewResetBannerText();
    if (text.isEmpty()) {
        return;
    }
    qCDebug(interfaceapp) << "view reset banner: shown";
    new popup::Banner(popup::appIcon(), QString(), text, window, SHOWN_MS);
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
        qCWarning(interfaceapp) << "view reset banner: no loading screen to wait for";
        return;
    }
    QObject::connect(window.data(), &WindowScriptingInterface::loadingScreenChanged, watch, [](const QVariantMap& state) {
        loadingScreenUp = state.value(QStringLiteral("up")).toBool();
        check();
    });
}

}  // namespace viewresetbanner
