//
//  SoftwareUpdate.h
//  interface/src/ui
//
//  Settings > General > Software Update's own helper (1.1.5.3; the section is qml/darkride/SoftwareUpdateSection.qml).
//  The Settings dock's context alone gets it, beside the Updater itself (updater/Updater.h, release's): never a shared
//  QML context, a script engine or a web channel, so no world's script can check for updates or restart the app.
//  Restart to Update goes through it, so the come-back marker is written first (ui/CrashStart.h markUpdateReturn): QML
//  can't write private/ and can't reach the Updater's restart.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SoftwareUpdate_h
#define hifi_SoftwareUpdate_h

#include <QtCore/QObject>

class QmlDock;

class SoftwareUpdate : public QObject {
    Q_OBJECT

public:
    explicit SoftwareUpdate(QObject* parent = nullptr);

    // Restart to Update, pressed in the section on the desktop: where the app is now goes in the come-back marker, then
    // the Updater quits through the normal quit and its installer opens the new version. Ready only. Not in a headset:
    // the button is hidden there, as a restart always comes back on the desktop (mary)
    Q_INVOKABLE void restartToUpdate();

    // once, at start-up before any QML is made (ApplicationUi.cpp): the Updater's state names for QML ("import
    // DarkrideUpdater 1.0": UpdaterState.Ready), the names only (no object can be made, nothing reaches the Updater).
    // At start-up, not with the dock: the tablet loads SettingsPanel.qml too, which imports it
    static void registerTypes();

    // the Settings dock (Panels.cpp), before its page is made: the Updater and this helper on its own context
    static void addTo(QmlDock* dock);
};

#endif // hifi_SoftwareUpdate_h
