//
//  SystemAlertWin.h
//  interface/src/ui
//
//  Windows: one message box drawn by the system, for the rare moment when Darkride has to close and none of its own
//  dialogs can be shown: the app is still being built, and a dialog of ours would run the app's event loop inside it
//  (timers, the network, a link handed over by a second launch). The Mac's twin is SystemAlertMac.h (master plan
//  entry 63, N5c: a Vulkan start whose view cannot start once the panels are Direct3D 11's).
//
//  The box is shown by a thread of its own, which runs the box's own message loop and nothing else; the calling
//  thread waits and delivers no event of the app meanwhile. The words are the caller's own fixed sentences. Nothing
//  here reads a setting, a file or the network.
//
//  Empty unless the build is for Windows.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SystemAlertWin_h
#define hifi_SystemAlertWin_h

#include <QtCore/QString>
#include <QtCore/QtGlobal>

#if defined(Q_OS_WIN)

namespace systemalert {
namespace win {

// The longest and shortest waits taken, in seconds (the Mac's). A box never waits for ever: a start with nobody at
// the computer must end by itself.
const int MIN_TIMEOUT_SECONDS = 5;
const int MAX_TIMEOUT_SECONDS = 600;

// What the box shows. The caption is always the app's name, "Darkride" (never "Error", never a file's name); the
// text is the title with a full stop, an empty line, then the body. Its one button is the system's own OK.
struct Text {
    QString caption;
    QString text;
};

// Checks what was asked for and fills `text`. False = nothing is shown: an empty title or body, a text longer than
// a box holds well (title 80, body 400 characters), a character that is not printable (a line break included), or
// a wait outside the two limits above. Nothing is cut or changed to fit (the Mac's rule).
bool prepare(const QString& title, const QString& body, int timeoutSeconds, Text& text);

// How the box is put on the screen: returns false when it could not be shown at all; otherwise sets `pressed` to
// whether the person pressed its button or closed it (false: the wait ran out). The app's own is the system's
// message box; a test passes a stand-in.
using Display = bool (*)(const Text& text, int timeoutSeconds, bool& pressed);

// Shows the box and waits until it is answered or `timeoutSeconds` have passed. True ONLY when the person answered
// it. False = they may not have seen it (the text was refused, the box could not be shown, the wait ran out): the
// caller then leaves whatever tells the next start to say it. Blocks the calling thread; call it only where the
// app cannot go on and is about to end, and never at a start with nobody at the computer.
// The app's call: the box is the system's message box, with the warning icon (never the red one), in front of other
// windows and on top, with no window of ours behind it; shown by a thread made for it, and when the wait runs out
// that thread is left to the process's end, which the caller is about to bring. The function that shows it is not
// declared here (security's SHOULD, 11-26): nothing outside SystemAlertWin.cpp can put a text on the screen that
// prepare() has not passed.
bool showClosingBox(const QString& title, const QString& body, int timeoutSeconds);

// The same, shown through `display`: for the unit rows, which pass a stand-in (a null one = false). The text a
// display is handed has always passed prepare().
bool showClosingBoxThrough(const QString& title, const QString& body, int timeoutSeconds, Display display);

}   // namespace win
}   // namespace systemalert

#endif // Q_OS_WIN

#endif // hifi_SystemAlertWin_h
