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

namespace {
// the live address (the world and the spot), never AddressManager's saved setting, which a world's script can write;
// no world joined (Explore with none): no marker, the next start goes as usual
void markComeBack() {
    auto addressManager = DependencyManager::get<AddressManager>();
    const bool inAWorld = addressManager && addressManager->isConnected();
    crashstart::markUpdateReturn(inAWorld ? addressManager->currentAddress().toString() : QString());
}
}

SoftwareUpdate::SoftwareUpdate(QObject* parent) : QObject(parent) {
    if (auto updater = DependencyManager::get<Updater>()) {
        // the restart was called off (Cancel at the unsaved-work question): the come-back marker goes, so a normal quit
        // later in these 10 minutes starts as Start in says, not back where Restart to Update was pressed (security)
        connect(updater.data(), &Updater::restartCancelled, this, [] {
            crashstart::markUpdateReturn(QString());
        });
        // Windows: the updater's check of the staged update passed (security's read 2, Q2): the marker is written and the
        // quit asked only now, as File > Quit asks it; Cancel keeps Darkride open and QuitCheck calls the restart off
        // (Updater::quitWasCancelled). The 1-3 s may have changed things: still Ready and not in a headset, or the
        // restart is called off the same way (editor-ui's read). A refused check leaves no marker to clear.
        // (a File > Quit during the check is already going and the update installs at it: the updater never sends
        // restartApproved() once the quit has begun, so no second quit is asked inside the shutdown; editor-ui's read)
        connect(updater.data(), &Updater::restartApproved, this, [] {
            auto updater = DependencyManager::get<Updater>();
            if (!updater || updater->quitsByItself()) {   // the Mac's Sparkle path never needs it (editor-ui's read)
                return;
            }
            if (updater->state() != Updater::State::Ready || qApp->isHMDMode()) {
                updater->quitWasCancelled();
                return;
            }
            markComeBack();
            quitcheck::askThenQuit();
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
    // the Mac: Sparkle ends the app itself, so the marker is written now. Windows: the updater checks the staged update
    // first and sends restartApproved() (above), which writes the marker and asks the quit
    if (updater->quitsByItself()) {
        markComeBack();
    }
    updater->restartToUpdate();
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
