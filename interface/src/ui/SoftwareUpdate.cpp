//
//  SoftwareUpdate.cpp
//  interface/src/ui
//
//  Settings > General > Software Update's own helper (SoftwareUpdate.h).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SoftwareUpdate.h"

#include <QtQml/QQmlEngine>

#include <AddressManager.h>
#include <DependencyManager.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "ui/CrashStart.h"
#include "ui/QmlDock.h"
#include "ui/QuitCheck.h"
#include "updater/Updater.h"

SoftwareUpdate::SoftwareUpdate(QObject* parent) : QObject(parent) {
    // the restart was called off (Cancel at the unsaved-work question): the come-back marker goes, so a normal quit
    // later in these 10 minutes starts as Start in says, not back where Restart to Update was pressed (security)
    if (auto updater = DependencyManager::get<Updater>()) {
        connect(updater.data(), &Updater::restartCancelled, this, [] {
            crashstart::markUpdateReturn(QString());
        });
    }
}

void SoftwareUpdate::restartToUpdate() {
    auto updater = DependencyManager::get<Updater>();
    if (!updater || updater->state() != Updater::State::Ready) {
        return;
    }
    if (qApp->isHMDMode()) {
        qCDebug(interfaceapp) << "software update: Restart to Update isn't offered in a headset; it installs at quit";
        return;
    }
    // the live address (the world and the spot), never AddressManager's saved setting, which a world's script can write;
    // no world joined (Explore with none): no marker, the next start goes as usual
    auto addressManager = DependencyManager::get<AddressManager>();
    const bool inAWorld = addressManager && addressManager->isConnected();
    crashstart::markUpdateReturn(inAWorld ? addressManager->currentAddress().toString() : QString());
    updater->restartToUpdate();
    // where the updater doesn't end the app itself (Windows: no Sparkle quit event), the quit is asked here, as File > Quit
    // asks it; Cancel keeps Darkride open and QuitCheck calls the restart off (Updater::quitWasCancelled)
    if (!updater->quitsByItself()) {
        quitcheck::askThenQuit();
    }
}

void SoftwareUpdate::registerTypes() {
    static bool registered = false;
    if (registered) {
        return;
    }
    registered = true;
    qmlRegisterUncreatableType<Updater>("DarkrideUpdater", 1, 0, "UpdaterState",
                                        QStringLiteral("the app's own Updater; its state names only"));
}

void SoftwareUpdate::addTo(QmlDock* dock) {
    if (!dock) {
        return;
    }
    dock->setContextObject(QStringLiteral("Updater"), DependencyManager::get<Updater>().data());
    dock->setContextObject(QStringLiteral("SoftwareUpdate"), new SoftwareUpdate(dock));
}
