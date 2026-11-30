//
//  WindowsRawMouse.h
//  input-plugins/src/input-plugins
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WindowsRawMouse_h
#define hifi_WindowsRawMouse_h

#include <QtCore/QtGlobal>

#if defined(Q_OS_WIN)

#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QLoggingCategory>

// the raw mouse's lines, one set per hold of the right button; off unless turned on with
// QT_LOGGING_RULES="darkride.input.rawmouse.debug=true"
Q_DECLARE_LOGGING_CATEGORY(rawmouse)

// The mouse's raw counts on Windows (raw input: WM_INPUT), read only while the right button is held, for the look's
// MouseTravelSpreader. The counts come at the mouse's report rate; the cursor moves in whole pixels.
//
// Windows keeps one raw-mouse registration per process. start() adds one only if the process has none, and stop()
// removes it only if it is still the one start() added: a registration made by another part of the app (or a library
// in it) is never replaced or removed. Then the counts are read only if that registration's WM_INPUT reaches the app's
// windows; if none comes, the look takes the cursor's pixels, as it always has.
// Added with no flags: the ordinary mouse messages (and so Qt's cursor) carry on, and no counts come while another app
// is in front.
//
// Main thread only: start, stop, takeFrame and the filter all run there (no lock between the filter and takeFrame).
class WindowsRawMouse : public QAbstractNativeEventFilter {
public:
    struct Frame {
        long x { 0 };       // relative counts since the last frame (right and down are positive, as the cursor's)
        long y { 0 };
    };

    ~WindowsRawMouse() override;

    void start();
    void stop();
    bool isRunning() const { return _running; }

    Frame takeFrame();

    // the right button is down (Windows' button swap followed)
    static bool rightButtonDown();
    // a window of this process is in front
    static bool appInFront();

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;
#else
    bool nativeEventFilter(const QByteArray& eventType, void* message, long* result) override;
#endif

private:
    bool _running { false };
    bool _addedByUs { false };
    Frame _frame;

    // the hold's numbers for the log (counted only when its lines are on)
    bool _timed { false };
    long long _startNanoseconds { 0 };
    long long _frameNanoseconds { 0 };
    long long _holdNanoseconds { 0 };
    long long _largestFrameNanoseconds { 0 };
    long long _holdMessages { 0 };
    long long _holdFrames { 0 };
    long long _holdX { 0 };
    long long _holdY { 0 };
};

#endif // Q_OS_WIN

#endif // hifi_WindowsRawMouse_h
