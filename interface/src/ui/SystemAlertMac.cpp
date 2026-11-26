//
//  SystemAlertMac.cpp
//  interface/src/ui
//
//  macOS: one alert drawn by the system's own alert service (SystemAlertMac.h). Plain C++ on CoreFoundation's C
//  interface: no Objective-C, and no object with a constructor at file scope.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SystemAlertMac.h"

#if defined(Q_OS_MACOS)

#include <CoreFoundation/CoreFoundation.h>

#include <QtCore/QDebug>

namespace {

const int MAX_TITLE = 80;
const int MAX_BODY = 400;
const int MAX_BUTTON = 30;

bool plainLine(const QString& text, int longest) {
    if (text.trimmed().isEmpty() || text.size() > longest) {
        return false;
    }
    for (const QChar c : text) {
        if (!c.isPrint()) {
            return false;
        }
    }
    return true;
}

// The app's own icon file, when the app runs from a bundle that names one; null otherwise (the system's icon for
// the level is shown then). The caller releases it.
CFURLRef copyAppIconUrl() {
    CFBundleRef bundle = CFBundleGetMainBundle();
    if (!bundle) {
        return nullptr;
    }
    CFTypeRef name = CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("CFBundleIconFile"));
    if (!name || CFGetTypeID(name) != CFStringGetTypeID()) {
        return nullptr;
    }
    CFURLRef url = CFBundleCopyResourceURL(bundle, static_cast<CFStringRef>(name), nullptr, nullptr);
    if (!url) {
        url = CFBundleCopyResourceURL(bundle, static_cast<CFStringRef>(name), CFSTR("icns"), nullptr);
    }
    return url;
}

}   // namespace

bool systemalert::mac::prepare(const QString& title, const QString& body, const QString& button, int timeoutSeconds,
                               Text& text) {
    if (timeoutSeconds < MIN_TIMEOUT_SECONDS || timeoutSeconds > MAX_TIMEOUT_SECONDS) {
        return false;
    }
    if (!plainLine(title, MAX_TITLE) || !plainLine(body, MAX_BODY) || !plainLine(button, MAX_BUTTON)) {
        return false;
    }
    text = { title, body, button };
    return true;
}

bool systemalert::mac::systemDisplay(const Text& text, int timeoutSeconds, bool& pressed) {
    pressed = false;
    CFStringRef title = text.title.toCFString();
    CFStringRef body = text.body.toCFString();
    CFStringRef button = text.button.toCFString();
    CFURLRef icon = copyAppIconUrl();
    // Starts as "not the button": only a value the system wrote can mean a press (0 is the default button's own
    // value, so a call that returned without writing it would read as a press).
    CFOptionFlags response = kCFUserNotificationCancelResponse;
    // Blocks this thread until the button is pressed or the wait runs out. The alert is drawn by the system's own
    // process; the one button is the default button, so Return presses it.
    const SInt32 result = CFUserNotificationDisplayAlert(static_cast<CFTimeInterval>(timeoutSeconds),
                                                         kCFUserNotificationCautionAlertLevel, icon, nullptr, nullptr,
                                                         title, body, button, nullptr, nullptr, &response);
    if (icon) {
        CFRelease(icon);
    }
    CFRelease(button);
    CFRelease(body);
    CFRelease(title);
    if (result != 0) {
        return false;
    }
    // the low two bits say which button; anything but the default one (a wait that ran out included) is no press
    pressed = ((response & 0x3) == kCFUserNotificationDefaultResponse);
    return true;
}

bool systemalert::mac::showClosingAlert(const QString& title, const QString& body, const QString& button,
                                        int timeoutSeconds, Display display) {
    // Four fixed lines, one of them at each call; none of the alert's words goes into the log.
    Text text;
    if (!display || !prepare(title, body, button, timeoutSeconds, text)) {
        qWarning() << "System alert: not shown: the text or the wait asked for was refused";
        return false;
    }
    bool pressed = false;
    if (!display(text, timeoutSeconds, pressed)) {
        qWarning() << "System alert: not shown: the system could not show it";
        return false;
    }
    if (!pressed) {
        qWarning() << "System alert: shown, and not answered before the wait ran out";
        return false;
    }
    qWarning() << "System alert: shown, and its button was pressed";
    return true;
}

#endif // Q_OS_MACOS
