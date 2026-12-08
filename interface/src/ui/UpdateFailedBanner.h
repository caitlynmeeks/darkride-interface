//
//  UpdateFailedBanner.h
//  interface/src/ui
//
//  When an update didn't install, the person is told once, in a corner banner, in the words Settings > General >
//  Software Update shows: "Couldn't install Darkride 1.1.5.4, so nothing changed. Darkride will try again by itself."
//  (mary's SOFTWARE-UPDATE-WORDS.md draft 8). The Updater decides it at the start (updater/Updater.h: the last run quit
//  with an update ready and this run is still the older version: Failed, InstallFailed), after Restart to Update and
//  after an ordinary quit alike, since the ready line promised "It installs when you restart or quit". On Windows a
//  quit can also find the staged update expired or changed (Failed, Expired or Refused, set at the start): the banner
//  then says that kind's Settings line (mary's draft 9).
//
//  The banner comes after the world is first shown, never over the loading screen: the same wait as the view reset
//  banner (ui/ViewResetBanner.cpp). Not in a headset, and not kept for a later start: by then Darkride may have tried
//  again, and the Settings line carries it. No dot and no button: Check for Updates in the section is the one retry.
//  A start with nothing to say makes no connection at all; otherwise two signal connections until the banner's
//  moment, then none. Nothing per frame.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_UpdateFailedBanner_h
#define hifi_UpdateFailedBanner_h

#include <QtCore/QString>

namespace updatefailedbanner {

// At the start, on the main thread, once the Updater and the Window scripting interface exist (Application's
// initializeUi, beside the Software Update section's type registration).
void install();

// The failures the banner speaks for (the Updater's FailureKind of the same names; this header stays free of it)
enum class Kind { InstallFailed, Expired, Refused };

// The banner's words: Settings' line for that kind word for word (SoftwareUpdateSection.qml; tests/update-failed-banner
// keeps the two the same). version = the Updater's updateVersion, "" when the feed gave none. Plain text.
inline QString words(Kind kind, const QString& version) {
    const QString what = version.isEmpty() ? QStringLiteral("the update")
                                           : QString(QStringLiteral("Darkride ") + version);
    switch (kind) {
        case Kind::Expired:
            return QStringLiteral("Couldn't install ") + what
                + QStringLiteral(": the download expired, so nothing changed. Darkride will try again by itself.");
        case Kind::Refused:
            return QStringLiteral("Couldn't install ") + what
                + QStringLiteral(": it didn't pass its safety check, so nothing changed.");
        case Kind::InstallFailed:
            break;
    }
    return QStringLiteral("Couldn't install ") + what
        + QStringLiteral(", so nothing changed. Darkride will try again by itself.");
}

}  // namespace updatefailedbanner

#endif  // hifi_UpdateFailedBanner_h
