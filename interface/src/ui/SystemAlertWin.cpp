//
//  SystemAlertWin.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SystemAlertWin.h"

#if defined(Q_OS_WIN)

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace systemalert {
namespace win {

namespace {

const int MAX_TITLE = 80;
const int MAX_BODY = 400;

bool printable(const QString& text) {
    for (const QChar c : text) {
        if (!c.isPrint()) {
            return false;
        }
    }
    return true;
}

// What the box's thread and the waiting thread share. Held by both through a shared pointer: the thread may
// outlive the wait (the wait ran out), and then it writes into this and nothing else.
struct Shared {
    std::mutex mutex;
    std::condition_variable changed;
    bool ended { false };      // MessageBoxW returned
    bool answered { false };   // ... with the button or the close box
    bool shown { true };       // false: MessageBoxW answered 0 (it could not be shown)
    std::wstring caption;
    std::wstring text;
};

}   // namespace

bool prepare(const QString& title, const QString& body, int timeoutSeconds, Text& text) {
    if (title.trimmed().isEmpty() || body.trimmed().isEmpty()) {
        return false;
    }
    if (title.size() > MAX_TITLE || body.size() > MAX_BODY) {
        return false;
    }
    if (!printable(title) || !printable(body)) {
        return false;
    }
    if (timeoutSeconds < MIN_TIMEOUT_SECONDS || timeoutSeconds > MAX_TIMEOUT_SECONDS) {
        return false;
    }
    text.caption = QStringLiteral("Darkride");
    // the only line breaks in the box are these two, ours
    text.text = title + QStringLiteral(".\n\n") + body;
    return true;
}

namespace {

// the system's message box; this file's alone (the header says why)
bool systemDisplay(const Text& text, int timeoutSeconds, bool& pressed) {
    pressed = false;
    auto shared = std::make_shared<Shared>();
    shared->caption = text.caption.toStdWString();
    shared->text = text.text.toStdWString();
    try {
        std::thread([shared] {
            // no owner window: none of ours is to be behind it or to get its messages. In front and on top; the
            // warning icon; the system's own OK.
            const int answer = MessageBoxW(nullptr, shared->text.c_str(), shared->caption.c_str(),
                                           MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
            {
                std::lock_guard<std::mutex> lock(shared->mutex);
                shared->ended = true;
                shared->shown = (answer != 0);
                shared->answered = (answer == IDOK);   // OK, Enter, Esc and the close box all answer IDOK here
            }
            shared->changed.notify_all();
        }).detach();
    } catch (const std::exception&) {
        return false;   // no thread could be made: nothing was shown
    }
    std::unique_lock<std::mutex> lock(shared->mutex);
    shared->changed.wait_for(lock, std::chrono::seconds(timeoutSeconds), [&] { return shared->ended; });
    if (!shared->ended) {
        return true;    // shown, the wait ran out; the box goes with the process
    }
    if (!shared->shown) {
        return false;
    }
    pressed = shared->answered;
    return true;
}

}   // namespace

bool showClosingBox(const QString& title, const QString& body, int timeoutSeconds) {
    return showClosingBoxThrough(title, body, timeoutSeconds, &systemDisplay);
}

bool showClosingBoxThrough(const QString& title, const QString& body, int timeoutSeconds, Display display) {
    Text text;
    if (!display || !prepare(title, body, timeoutSeconds, text)) {
        return false;
    }
    bool pressed = false;
    if (!display(text, timeoutSeconds, pressed)) {
        return false;
    }
    return pressed;
}

}   // namespace win
}   // namespace systemalert

#endif // Q_OS_WIN
