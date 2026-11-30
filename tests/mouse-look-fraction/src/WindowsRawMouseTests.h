//
//  WindowsRawMouseTests.h
//  tests/mouse-look-fraction/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WindowsRawMouseTests_h
#define hifi_WindowsRawMouseTests_h

#include <QtCore/QObject>

// The raw mouse reader's registration rule (libraries/input-plugins WindowsRawMouse): it adds a raw-mouse registration
// only if the process has none, and removes only the one it added. Windows only (skipped elsewhere); no window is
// shown and the mouse is not moved: only this test process's own registrations are read and changed.
class WindowsRawMouseTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    // none before: added at start, removed at stop
    void testAddsAndRemovesItsOwn();
    // someone else's (with a flag and a window) stays through start and stop
    void testLeavesSomeoneElses();
    // a plain one it didn't add stays through start and stop
    void testLeavesAPlainOneItDidNotAdd();
    // replaced by someone else during the hold: the new one stays at stop
    void testLeavesOneReplacedDuringTheHold();
    // stopping twice, or destroying a running reader, removes its own once and nothing else
    void testStopTwiceAndDestroy();
};

#endif // hifi_WindowsRawMouseTests_h
