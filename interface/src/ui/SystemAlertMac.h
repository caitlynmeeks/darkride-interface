//
//  SystemAlertMac.h
//  interface/src/ui
//
//  macOS: one alert drawn by the system's own alert service, for the rare moment when Darkride has to close and
//  none of its own dialogs can be shown: the app is still being built, and a dialog of ours would run the app's
//  event loop inside it (timers, the network, a link handed over by a second launch). The system's alert is shown
//  by another process while this thread waits; no event of the app is delivered meanwhile.
//
//  The words are the caller's own fixed sentences. Nothing here reads a setting, a file or the network.
//
//  Empty unless the build is for macOS.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SystemAlertMac_h
#define hifi_SystemAlertMac_h

#include <QtCore/QString>
#include <QtCore/QtGlobal>

#if defined(Q_OS_MACOS)

namespace systemalert {
namespace mac {

// The longest and shortest waits taken, in seconds. An alert never waits for ever: a start with nobody at the
// computer must end by itself.
const int MIN_TIMEOUT_SECONDS = 5;
const int MAX_TIMEOUT_SECONDS = 600;

// What the alert shows: a title, one or two sentences under it, and its one button.
struct Text {
    QString title;
    QString body;
    QString button;
};

// Checks what was asked for and fills `text`. False = nothing is shown: an empty title, body or button, a text
// longer than an alert holds well (title 80, body 400, button 30 characters), a character that is not printable
// (a line break included), or a wait outside the two limits above. Nothing is cut or changed to fit: the words are
// the app's own, and a wrong one should be found by a test, not shown shortened to a person.
bool prepare(const QString& title, const QString& body, const QString& button, int timeoutSeconds, Text& text);

// How the alert is put on the screen: returns false when it could not be shown at all; otherwise sets `pressed` to
// whether the person pressed the button (false: the wait ran out, or the alert went away some other way). The
// app's own is the system's alert service; a test passes a stand-in.
using Display = bool (*)(const Text& text, int timeoutSeconds, bool& pressed);

// The system's alert service (CoreFoundation's user notification): the caution level, the app's own icon when the
// app's bundle names one, in front of other windows.
bool systemDisplay(const Text& text, int timeoutSeconds, bool& pressed);

// Shows the alert and waits until its button is pressed or `timeoutSeconds` have passed. True ONLY when the person
// pressed the button. False = they may not have seen it (the text was refused, the alert could not be shown, the
// wait ran out): the caller then leaves whatever tells the next start to say it. Blocks the calling thread; call it
// only where the app cannot go on and is about to end, and never at a start with nobody at the computer.
bool showClosingAlert(const QString& title, const QString& body, const QString& button, int timeoutSeconds,
                      Display display = &systemDisplay);

}   // namespace mac
}   // namespace systemalert

#endif // Q_OS_MACOS

#endif // hifi_SystemAlertMac_h
