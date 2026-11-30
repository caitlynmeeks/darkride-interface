//
//  WindowsRawMouse.cpp
//  input-plugins/src/input-plugins
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WindowsRawMouse.h"

#if defined(Q_OS_WIN)

#include <chrono>
#include <vector>

#include <QtCore/QCoreApplication>
#include <QtCore/QThread>

#include <Windows.h>

Q_LOGGING_CATEGORY(rawmouse, "darkride.input.rawmouse", QtWarningMsg)

namespace {

const USHORT USAGE_PAGE_GENERIC = 0x01;
const USHORT USAGE_GENERIC_MOUSE = 0x02;

enum class MouseRegistration {
    None,       // the process has no raw-mouse registration
    Plain,      // one with no flags and no target window: what start() adds
    Other,      // one with flags or a target window: someone else's
    Unknown,    // the list couldn't be read
};

const char* describe(MouseRegistration registration) {
    switch (registration) {
        case MouseRegistration::None: return "none";
        case MouseRegistration::Plain: return "plain";
        case MouseRegistration::Other: return "someone else's";
        default: return "unknown";
    }
}

MouseRegistration currentMouseRegistration() {
    std::vector<RAWINPUTDEVICE> devices(8);
    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT count = (UINT)devices.size();
        const UINT read = GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE));
        if (read != (UINT)-1) {
            for (UINT i = 0; i < read && i < devices.size(); ++i) {
                const RAWINPUTDEVICE& device = devices[i];
                if (device.usUsagePage == USAGE_PAGE_GENERIC && device.usUsage == USAGE_GENERIC_MOUSE) {
                    return (device.dwFlags == 0 && device.hwndTarget == nullptr) ? MouseRegistration::Plain
                                                                                  : MouseRegistration::Other;
                }
            }
            return MouseRegistration::None;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || count <= devices.size()) {
            return MouseRegistration::Unknown;
        }
        devices.resize(count);
    }
    return MouseRegistration::Unknown;
}

long long elapsedNanoseconds(std::chrono::steady_clock::time_point began) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - began).count();
}

}  // namespace

WindowsRawMouse::~WindowsRawMouse() {
    stop();
}

void WindowsRawMouse::start() {
    Q_ASSERT(QThread::currentThread() == QCoreApplication::instance()->thread());
    if (_running) {
        return;
    }
    _timed = rawmouse().isDebugEnabled();
    const auto began = _timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
    _running = true;
    _frame = Frame();
    _frameNanoseconds = _holdNanoseconds = _largestFrameNanoseconds = 0;
    _holdMessages = _holdFrames = _holdX = _holdY = 0;

    if (auto app = QCoreApplication::instance()) {
        app->installNativeEventFilter(this);
    }

    // add a registration only if the process has none: never replace another's
    const MouseRegistration found = currentMouseRegistration();
    DWORD error = 0;
    if (found == MouseRegistration::None) {
        const RAWINPUTDEVICE device { USAGE_PAGE_GENERIC, USAGE_GENERIC_MOUSE, 0, nullptr };
        _addedByUs = RegisterRawInputDevices(&device, 1, sizeof(device)) != FALSE;
        error = _addedByUs ? 0 : GetLastError();
    } else {
        _addedByUs = false;
    }
    _startNanoseconds = _timed ? elapsedNanoseconds(began) : 0;

    if (found == MouseRegistration::None) {
        qCDebug(rawmouse) << "raw mouse: right button down; the process had no raw-mouse registration;"
                          << (_addedByUs ? "added one" : "adding one failed, error") << (unsigned long)error;
    } else {
        qCDebug(rawmouse) << "raw mouse: right button down; the process's raw-mouse registration is" << describe(found)
                          << "(not ours): left in place; counts only if its messages reach the app's windows";
    }
}

void WindowsRawMouse::stop() {
    if (!_running) {
        return;
    }
    const auto began = _timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
    _running = false;

    if (auto app = QCoreApplication::instance()) {
        app->removeNativeEventFilter(this);
    }

    // remove the registration only if start() added it and it is still the one it added
    const bool hadOurs = _addedByUs;
    _addedByUs = false;
    MouseRegistration found = MouseRegistration::Unknown;
    bool removed = false;
    DWORD error = 0;
    if (hadOurs) {
        found = currentMouseRegistration();
        if (found == MouseRegistration::Plain) {
            const RAWINPUTDEVICE device { USAGE_PAGE_GENERIC, USAGE_GENERIC_MOUSE, RIDEV_REMOVE, nullptr };
            removed = RegisterRawInputDevices(&device, 1, sizeof(device)) != FALSE;
            error = removed ? 0 : GetLastError();
        }
    }
    const long long stopNanoseconds = _timed ? elapsedNanoseconds(began) : 0;

    if (!hadOurs) {
        qCDebug(rawmouse) << "raw mouse: right button up; no registration of ours to remove";
    } else if (found == MouseRegistration::Plain) {
        qCDebug(rawmouse) << "raw mouse: right button up; our registration" << (removed ? "removed" : "not removed, error")
                          << (unsigned long)error;
    } else {
        qCDebug(rawmouse) << "raw mouse: right button up; the registration is now" << describe(found)
                          << "(changed since ours was added): left in place";
    }

    if (_timed) {
        // the filter's figures include its own two clock reads per message (these lines are on only for measuring)
        const double frames = _holdFrames > 0 ? (double)_holdFrames : 1.0;
        qCDebug(rawmouse) << "raw mouse: hold:" << _holdFrames << "frames," << _holdMessages << "messages, counts"
                          << _holdX << _holdY << "; time in the filter: largest frame"
                          << (double)_largestFrameNanoseconds / 1000.0 << "us, mean frame"
                          << (double)_holdNanoseconds / 1000.0 / frames << "us; start" << (double)_startNanoseconds / 1000.0
                          << "us, stop" << (double)stopNanoseconds / 1000.0 << "us";
    }
}

WindowsRawMouse::Frame WindowsRawMouse::takeFrame() {
    // _frame is written by the filter and read here with no lock: right only because both run on the main thread
    // (the filter on the GUI thread's event loop; takeFrame from KeyboardMouseDevice::pluginUpdate, Application's frame)
    Q_ASSERT(QThread::currentThread() == QCoreApplication::instance()->thread());
    const Frame frame = _frame;
    _frame = Frame();
    if (_timed) {
        _holdFrames++;
        _holdX += frame.x;
        _holdY += frame.y;
        _holdNanoseconds += _frameNanoseconds;
        if (_frameNanoseconds > _largestFrameNanoseconds) {
            _largestFrameNanoseconds = _frameNanoseconds;
        }
        _frameNanoseconds = 0;
    }
    return frame;
}

bool WindowsRawMouse::rightButtonDown() {
    // GetAsyncKeyState reads the physical buttons: with the buttons swapped, the right button is the physical left
    const int key = GetSystemMetrics(SM_SWAPBUTTON) ? VK_LBUTTON : VK_RBUTTON;
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

bool WindowsRawMouse::appInFront() {
    DWORD frontProcess = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &frontProcess);
    return frontProcess == GetCurrentProcessId();
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
bool WindowsRawMouse::nativeEventFilter(const QByteArray& eventType, void* message, qintptr*) {
#else
bool WindowsRawMouse::nativeEventFilter(const QByteArray& eventType, void* message, long*) {
#endif
    // Installed only while the right button is held, but then every Windows message of the app passes here, so this
    // first test must stay this cheap. (Every native event on Windows carries a MSG.)
    const MSG* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_INPUT) {
        return false;
    }
    // each WM_INPUT passes twice, as windows_dispatcher_MSG from the event loop and as windows_generic_MSG from the
    // window procedure: counted once. RIM_INPUTSINK = sent while another app is in front: not counted.
    if (eventType != "windows_generic_MSG" || GET_RAWINPUT_CODE_WPARAM(msg->wParam) != RIM_INPUT) {
        return false;
    }

    const auto began = _timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
    RAWINPUT input;
    UINT size = sizeof(input);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(msg->lParam), RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
        input.header.dwType == RIM_TYPEMOUSE && (input.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
        // relative counts only: absolute positions (pens, remote desktop, virtual machines) leave the look to the
        // cursor's pixels, as before
        _frame.x += input.data.mouse.lLastX;
        _frame.y += input.data.mouse.lLastY;
    }
    if (_timed) {
        _holdMessages++;
        _frameNanoseconds +=
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - began).count();
    }
    return false;  // Windows' own handling of the message still runs
}

#endif  // Q_OS_WIN
