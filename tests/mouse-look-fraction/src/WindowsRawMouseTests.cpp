//
//  WindowsRawMouseTests.cpp
//  tests/mouse-look-fraction/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WindowsRawMouseTests.h"

#include <QtTest/QtTest>

QTEST_GUILESS_MAIN(WindowsRawMouseTests)

#if defined(Q_OS_WIN)

#include <memory>
#include <vector>

#include <Windows.h>

#include <input-plugins/WindowsRawMouse.h>

namespace {

const USHORT USAGE_PAGE_GENERIC = 0x01;
const USHORT USAGE_GENERIC_MOUSE = 0x02;

struct Registration {
    bool present { false };
    DWORD flags { 0 };
    HWND target { nullptr };
};

// this process's raw-mouse registration, read the same way the reader reads it
Registration mouseRegistration() {
    std::vector<RAWINPUTDEVICE> devices(8);
    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT count = (UINT)devices.size();
        const UINT read = GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE));
        if (read != (UINT)-1) {
            for (UINT i = 0; i < read && i < devices.size(); ++i) {
                if (devices[i].usUsagePage == USAGE_PAGE_GENERIC && devices[i].usUsage == USAGE_GENERIC_MOUSE) {
                    return { true, devices[i].dwFlags, devices[i].hwndTarget };
                }
            }
            return {};
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || count <= devices.size()) {
            break;
        }
        devices.resize(count);
    }
    qWarning() << "the registration list could not be read, error" << (unsigned long)GetLastError();
    return { true, 0xFFFFFFFF, nullptr };
}

bool registerMouse(DWORD flags, HWND target) {
    const RAWINPUTDEVICE device { USAGE_PAGE_GENERIC, USAGE_GENERIC_MOUSE, flags, target };
    return RegisterRawInputDevices(&device, 1, sizeof(device)) != FALSE;
}

void removeMouse() {
    registerMouse(RIDEV_REMOVE, nullptr);
}

// a message-only window to stand for someone else's registration target (never shown)
HWND _someoneElsesWindow = nullptr;

HWND someoneElsesWindow() {
    if (!_someoneElsesWindow) {
        _someoneElsesWindow = CreateWindowExW(0, L"Message", L"raw mouse test", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                              GetModuleHandleW(nullptr), nullptr);
    }
    return _someoneElsesWindow;
}

// someone else's registration: a flag and a target window, so it can't be taken for the reader's plain one
bool registerSomeoneElses() {
    return someoneElsesWindow() && registerMouse(RIDEV_INPUTSINK, someoneElsesWindow());
}

bool isSomeoneElses(const Registration& registration) {
    return registration.present && registration.flags == RIDEV_INPUTSINK && registration.target == someoneElsesWindow();
}

bool isPlain(const Registration& registration) {
    return registration.present && registration.flags == 0 && registration.target == nullptr;
}

}  // namespace

void WindowsRawMouseTests::init() {
    removeMouse();
    QVERIFY(!mouseRegistration().present);
}

void WindowsRawMouseTests::cleanup() {
    removeMouse();
}

void WindowsRawMouseTests::testAddsAndRemovesItsOwn() {
    WindowsRawMouse reader;
    reader.start();
    QVERIFY(reader.isRunning());
    QVERIFY(isPlain(mouseRegistration()));
    reader.stop();
    QVERIFY(!reader.isRunning());
    QVERIFY(!mouseRegistration().present);
}

void WindowsRawMouseTests::testLeavesSomeoneElses() {
    QVERIFY(registerSomeoneElses());
    QVERIFY(isSomeoneElses(mouseRegistration()));
    WindowsRawMouse reader;
    reader.start();
    QVERIFY(isSomeoneElses(mouseRegistration()));
    reader.stop();
    QVERIFY(isSomeoneElses(mouseRegistration()));
}

void WindowsRawMouseTests::testLeavesAPlainOneItDidNotAdd() {
    QVERIFY(registerMouse(0, nullptr));
    WindowsRawMouse reader;
    reader.start();
    QVERIFY(isPlain(mouseRegistration()));
    reader.stop();
    QVERIFY2(isPlain(mouseRegistration()), "a plain registration the reader didn't add must stay");
}

void WindowsRawMouseTests::testLeavesOneReplacedDuringTheHold() {
    WindowsRawMouse reader;
    reader.start();
    QVERIFY(isPlain(mouseRegistration()));
    QVERIFY(registerSomeoneElses());   // replaces the reader's
    reader.stop();
    QVERIFY(isSomeoneElses(mouseRegistration()));
}

void WindowsRawMouseTests::testStopTwiceAndDestroy() {
    {
        WindowsRawMouse reader;
        reader.start();
        reader.start();   // a second press without a release changes nothing
        QVERIFY(isPlain(mouseRegistration()));
        reader.stop();
        QVERIFY(!mouseRegistration().present);
        // someone registers after the hold; a second stop must not touch it
        QVERIFY(registerSomeoneElses());
        reader.stop();
        QVERIFY(isSomeoneElses(mouseRegistration()));
    }
    removeMouse();
    {
        auto reader = std::make_unique<WindowsRawMouse>();
        reader->start();
        QVERIFY(isPlain(mouseRegistration()));
        reader.reset();   // destroyed while running: its own registration goes with it
        QVERIFY(!mouseRegistration().present);
    }
}

#else

void WindowsRawMouseTests::init() {}
void WindowsRawMouseTests::cleanup() {}
void WindowsRawMouseTests::testAddsAndRemovesItsOwn() { QSKIP("Windows only"); }
void WindowsRawMouseTests::testLeavesSomeoneElses() { QSKIP("Windows only"); }
void WindowsRawMouseTests::testLeavesAPlainOneItDidNotAdd() { QSKIP("Windows only"); }
void WindowsRawMouseTests::testLeavesOneReplacedDuringTheHold() { QSKIP("Windows only"); }
void WindowsRawMouseTests::testStopTwiceAndDestroy() { QSKIP("Windows only"); }

#endif
