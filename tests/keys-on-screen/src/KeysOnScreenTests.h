//
//  KeysOnScreenTests.h
//  tests/keys-on-screen/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_KeysOnScreenTests_h
#define hifi_KeysOnScreenTests_h

#include <QtCore/QObject>

class KeysOnScreenTests : public QObject {
    Q_OBJECT
private slots:
    // typed text is never drawn (security's rows)
    void testFastWordDrawsNoLetter();
    void testRolloverWordDrawsNoLetter();
    void testWordAt600msDrawsAtMostTheFirst();
    void testWordAt1500msDrawsAtMostTheFirst();
    void testLatchHoldsHeldKeysToo();
    void testShiftAndOptionTypeToo();
    // the controls still drawn
    void testTapDrawnAt300ms();
    void testHeldKeysDrawnLit();
    void testShortcutDrawnAtOnce();
    void testRepeatCounted();
    void testModifierJoinsKey();
    void testWaitedKeyKeepsItsPlace();
    void testAutoRepeatDropped();
    void testWindowsWords();
    void testClicksAndWheel();
    // the row's life
    void testFadeAndGone();
    void testFadesTogether();
    void testSixAtMost();
    void testNothingDueWhenEmpty();
    void testClearDropsAHeldBackKey();
};

#endif // hifi_KeysOnScreenTests_h
