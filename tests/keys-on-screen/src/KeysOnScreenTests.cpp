//
//  KeysOnScreenTests.cpp
//  tests/keys-on-screen/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "KeysOnScreenTests.h"

#include <QtTest/QtTest>

#include "ui/KeysOnScreenRow.h"

QTEST_GUILESS_MAIN(KeysOnScreenTests)

namespace {
    using System = KeysOnScreenRow::System;

    // A run of the row on a made-up clock: every step advances it to the step's time first, as the app's timer would
    // (at each deadline on the way, so nothing due is skipped), then feeds the event.
    class Run {
    public:
        explicit Run(System system = System::Mac) : row(system) {}

        void to(qint64 when) {
            while (true) {
                const qint64 due = row.nextDeadline();
                if (due < 0 || due > when) {
                    break;
                }
                row.advance(std::max(due, now));
                now = std::max(due, now);
            }
            now = std::max(now, when);
            row.advance(now);
            sawLetter = sawLetter || anyLetter();
        }
        void press(qint64 at, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier, bool repeat = false) {
            to(at);
            const QString text = (key > Qt::Key_Space && key < Qt::Key_Escape) ? QString(QChar(key)).toLower() : QString();
            row.keyPress(key, text, modifiers, repeat, now);
            sawLetter = sawLetter || anyLetter();
        }
        void release(qint64 at, int key, bool repeat = false) {
            to(at);
            row.keyRelease(key, repeat, now);
            sawLetter = sawLetter || anyLetter();
        }
        // a key tapped: down at `at`, up `holdFor` later
        void tap(qint64 at, int key, qint64 holdFor = 70) {
            press(at, key);
            release(at + holdFor, key);
        }
        // a single letter (A-Z) on any label, alone or in a combination
        bool anyLetter() const {
            for (const QString& shown : row.shownForTest()) {
                for (const QString& part : shown.split(' ')) {
                    if (part.size() == 1 && part.at(0) >= 'A' && part.at(0) <= 'Z') {
                        return true;
                    }
                }
            }
            return false;
        }
        QStringList shown() const { return row.shownForTest(); }

        KeysOnScreenRow row;
        qint64 now { 0 };
        bool sawLetter { false };   // at any step of the run
    };

    const int WORD[] = { Qt::Key_P, Qt::Key_A, Qt::Key_S, Qt::Key_W, Qt::Key_O,
                         Qt::Key_R, Qt::Key_D, Qt::Key_X, Qt::Key_Y, Qt::Key_Z };
}

// --- typed text is never drawn ---------------------------------------------------------------------------------------

// security's row: 10 letters typed fast in the 3D view = "Typing", no letters
void KeysOnScreenTests::testFastWordDrawsNoLetter() {
    Run run;
    for (int i = 0; i < 10; ++i) {
        run.tap(1000 + i * 120, WORD[i]);
    }
    run.to(1000 + 10 * 120 + 50);
    QCOMPARE(run.shown(), QStringList({ "Typing" }));
    QVERIFY(!run.sawLetter);
    // and it goes: 2 s after the last key, faded out over 0.25 s
    run.to(1000 + 9 * 120 + 2000 + 300);
    QCOMPARE(run.shown(), QStringList());

    // positive control: the same feed with the letters 3 s apart draws each one
    Run slow;
    for (int i = 0; i < 3; ++i) {
        slow.tap(1000 + i * 3000, WORD[i]);
    }
    slow.to(1000 + 2 * 3000 + 400);
    QVERIFY(slow.sawLetter);
}

// rollover: the next key goes down before the last comes up
void KeysOnScreenTests::testRolloverWordDrawsNoLetter() {
    Run run;
    qint64 t = 500;
    for (int i = 0; i < 10; ++i) {
        run.press(t, WORD[i]);
        if (i > 0) {
            run.release(t + 30, WORD[i - 1]);
        }
        t += 110;
    }
    run.release(t, WORD[9]);
    run.to(t + 400);
    QCOMPARE(run.shown(), QStringList({ "Typing" }));
    QVERIFY(!run.sawLetter);
}

// security's row: ~600 ms apart = at most the first
void KeysOnScreenTests::testWordAt600msDrawsAtMostTheFirst() {
    Run run;
    int lettersSeen = 0;
    for (int i = 0; i < 10; ++i) {
        run.tap(1000 + i * 600, WORD[i]);
        run.to(1000 + i * 600 + 350);
        if (run.anyLetter()) {
            ++lettersSeen;
            QVERIFY2(i == 0, qPrintable(QString("letter %1 drawn").arg(i)));
        }
    }
    QVERIFY(lettersSeen <= 1);
    QCOMPARE(run.shown(), QStringList({ "Typing" }));
}

// security's row: ~1.5 s apart = at most the first (the latch)
void KeysOnScreenTests::testWordAt1500msDrawsAtMostTheFirst() {
    Run run;
    for (int i = 0; i < 10; ++i) {
        run.tap(1000 + i * 1500, WORD[i]);
        run.to(1000 + i * 1500 + 350);
        if (i > 0) {
            QVERIFY2(!run.anyLetter(), qPrintable(QString("letter %1 drawn").arg(i)));
        }
    }
    // the first was drawn, from 300 ms until the second tap
    Run first;
    first.tap(1000, WORD[0]);
    first.to(1300);
    QCOMPARE(first.shown(), QStringList({ "P" }));
}

// once "Typing" shows, a held letter isn't drawn either, until 2 s after the last
void KeysOnScreenTests::testLatchHoldsHeldKeysToo() {
    Run run;
    run.tap(1000, Qt::Key_A);
    run.tap(1100, Qt::Key_B);
    run.press(1500, Qt::Key_W);   // held: would be a control
    run.to(2500);
    QCOMPARE(run.shown(), QStringList({ "Typing" }));
    run.release(2600, Qt::Key_W);
    // 2 s after the last plain key (1500), a held W is drawn again
    run.press(3600, Qt::Key_W);
    run.to(4000);
    QVERIFY(run.shown().contains("W (held)"));
}

// capitals and Option's symbols type too: Shift + letter and Opt + 2 taps are typing, not shortcuts
void KeysOnScreenTests::testShiftAndOptionTypeToo() {
    Run run;
    run.press(1000, Qt::Key_Shift, Qt::ShiftModifier);
    run.press(1010, Qt::Key_H, Qt::ShiftModifier);
    run.release(1070, Qt::Key_H);
    run.release(1080, Qt::Key_Shift);
    run.press(1150, Qt::Key_2, Qt::AltModifier);
    run.release(1210, Qt::Key_2);
    run.to(1600);
    QVERIFY(!run.sawLetter);
    for (const QString& shown : run.shown()) {
        QVERIFY2(!shown.contains("2"), qPrintable(shown));
    }
    QVERIFY(run.shown().contains("Typing"));

    // Windows: AltGr (Ctrl and Alt) types "@" on a Spanish keyboard: typing too
    Run windows(System::Windows);
    windows.press(1000, Qt::Key_2, Qt::ControlModifier | Qt::AltModifier);
    windows.release(1060, Qt::Key_2);
    windows.tap(1150, Qt::Key_X);
    windows.to(1600);
    QCOMPARE(windows.shown(), QStringList({ "Typing" }));

    // Windows: an Alt code (Alt held, keypad 1 6 4 = ñ) types too: no digit drawn
    Run altCode(System::Windows);
    altCode.press(1000, Qt::Key_Alt, Qt::AltModifier);
    const int digits[] = { Qt::Key_1, Qt::Key_6, Qt::Key_4 };
    for (int i = 0; i < 3; ++i) {
        altCode.press(1100 + i * 150, digits[i], Qt::AltModifier | Qt::KeypadModifier);
        altCode.release(1160 + i * 150, digits[i]);
    }
    altCode.release(1600, Qt::Key_Alt);
    altCode.to(2000);
    for (const QString& shown : altCode.shown()) {
        QVERIFY2(!shown.contains("1") && !shown.contains("6") && !shown.contains("4"), qPrintable(shown));
    }
    QVERIFY(altCode.shown().contains("Typing"));
    // and Alt with a top-row digit stays a shortcut, drawn at once
    Run altShortcut(System::Windows);
    altShortcut.press(1000, Qt::Key_1, Qt::AltModifier);
    QCOMPARE(altShortcut.shown(), QStringList({ "Alt + 1 (held)" }));
}

// --- the controls still drawn ----------------------------------------------------------------------------------------

// security's row: a G tap is drawn at 300 ms (not before)
void KeysOnScreenTests::testTapDrawnAt300ms() {
    Run run;
    run.tap(1000, Qt::Key_G);
    run.to(1299);
    QCOMPARE(run.shown(), QStringList());
    run.to(1300);
    QCOMPARE(run.shown(), QStringList({ "G" }));
}

// security's row: W and A held (walking diagonally) are both drawn, lit
void KeysOnScreenTests::testHeldKeysDrawnLit() {
    Run run;
    run.press(1000, Qt::Key_W);
    run.press(1100, Qt::Key_A);
    run.to(1450);
    QCOMPARE(run.shown(), QStringList({ "W (held)", "A (held)" }));
    run.release(2000, Qt::Key_W);
    QCOMPARE(run.shown(), QStringList({ "W", "A (held)" }));
}

// security's row: Cmd + S at once
void KeysOnScreenTests::testShortcutDrawnAtOnce() {
    Run run;
    run.press(1000, Qt::Key_S, Qt::ControlModifier);
    QCOMPARE(run.shown(), QStringList({ "Cmd + S (held)" }));
    run.release(1080, Qt::Key_S);
    // named keys too
    run.press(1200, Qt::Key_Escape);
    run.press(1300, Qt::Key_Left);
    QCOMPARE(run.shown(), QStringList({ "Cmd + S", "Esc (held)", "← (held)" }));
}

void KeysOnScreenTests::testRepeatCounted() {
    Run run;
    run.tap(1000, Qt::Key_G);
    run.tap(1200, Qt::Key_G);
    run.tap(1400, Qt::Key_G);
    run.to(1800);
    QCOMPARE(run.shown(), QStringList({ "G ×3" }));
    // a shortcut repeated
    run.press(2000, Qt::Key_Z, Qt::ControlModifier);
    run.release(2050, Qt::Key_Z);
    run.press(2300, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(run.shown(), QStringList({ "G ×3", "Cmd + Z ×2 (held)" }));
    // too late to count: a new label
    run.release(2350, Qt::Key_Z);
    run.press(3400, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(run.shown().last(), QString("Cmd + Z (held)"));
}

void KeysOnScreenTests::testModifierJoinsKey() {
    Run run;
    run.press(1000, Qt::Key_Control, Qt::ControlModifier);
    QCOMPARE(run.shown(), QStringList({ "Cmd (held)" }));
    run.press(1100, Qt::Key_Shift, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(run.shown(), QStringList({ "Shift + Cmd (held)" }));
    run.press(1200, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(run.shown(), QStringList({ "Shift + Cmd + Z (held)" }));
    // a modifier alone shows alone
    Run alone;
    alone.press(1000, Qt::Key_Shift, Qt::ShiftModifier);
    alone.release(1200, Qt::Key_Shift);
    QCOMPARE(alone.shown(), QStringList({ "Shift" }));
}

// a letter waits 300 ms; a click or a key pressed after it, drawn at once, still comes after it in the row (the order
// they were pressed), and a letter repeated while it waited still counts on its own label
void KeysOnScreenTests::testWaitedKeyKeepsItsPlace() {
    Run run;
    run.tap(1000, Qt::Key_G);
    run.to(1100);
    run.row.buttonPress(Qt::LeftButton, Qt::NoModifier, run.now);
    run.row.buttonRelease(Qt::LeftButton, run.now + 40);
    run.tap(1200, Qt::Key_G);
    run.to(1600);
    QCOMPARE(run.shown(), QStringList({ "G", "Click", "G" }));
    run.press(1700, Qt::Key_W);
    run.press(1750, Qt::Key_Escape);
    run.to(2100);
    QCOMPARE(run.shown(), QStringList({ "G", "Click", "G", "W (held)", "Esc (held)" }));
    // G three times, a click after the last: G ×3 first, though the last G was drawn after the click
    Run counted;
    counted.tap(1000, Qt::Key_G);
    counted.tap(1250, Qt::Key_G);
    counted.tap(1500, Qt::Key_G);
    counted.to(1600);
    counted.row.buttonPress(Qt::RightButton, Qt::NoModifier, counted.now);
    counted.to(1900);
    QCOMPARE(counted.shown(), QStringList({ "G ×3", "Right Click (held)" }));
}

// performance's item 1: a key held sends repeats (Windows: a release and a press each time); none changes the row
void KeysOnScreenTests::testAutoRepeatDropped() {
    Run run;
    run.press(1000, Qt::Key_Up);
    int changes = 0;
    QObject::connect(&run.row, &QAbstractItemModel::dataChanged, [&changes] { ++changes; });
    QObject::connect(&run.row, &QAbstractItemModel::rowsInserted, [&changes] { ++changes; });
    for (int i = 1; i <= 30; ++i) {
        run.release(1000 + i * 33, Qt::Key_Up, true);
        run.press(1000 + i * 33 + 1, Qt::Key_Up, Qt::NoModifier, true);
    }
    QCOMPARE(changes, 0);
    QCOMPARE(run.shown(), QStringList({ "↑ (held)" }));
}

void KeysOnScreenTests::testWindowsWords() {
    Run run(System::Windows);
    run.press(1000, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    run.release(1050, Qt::Key_Z);
    run.press(1100, Qt::Key_Return);
    run.release(1150, Qt::Key_Return);
    run.press(1200, Qt::Key_Backspace);
    QCOMPARE(run.shown(), QStringList({ "Ctrl + Shift + Z", "Enter", "Backspace (held)" }));
    Run mac;
    mac.press(1000, Qt::Key_Z, Qt::MetaModifier | Qt::AltModifier);
    mac.release(1050, Qt::Key_Z);
    mac.press(1100, Qt::Key_Return);
    mac.release(1150, Qt::Key_Return);
    mac.press(1200, Qt::Key_Backspace);
    QCOMPARE(mac.shown(), QStringList({ "Ctrl + Opt + Z", "Return", "Delete (held)" }));
}

void KeysOnScreenTests::testClicksAndWheel() {
    Run run;
    run.to(1000);
    run.row.buttonPress(Qt::RightButton, Qt::NoModifier, run.now);
    QCOMPARE(run.shown(), QStringList({ "Right Click (held)" }));
    run.to(1500);
    run.row.buttonRelease(Qt::RightButton, run.now);
    run.row.buttonPress(Qt::LeftButton, Qt::ShiftModifier, run.now);
    run.row.buttonRelease(Qt::LeftButton, run.now + 50);
    QCOMPARE(run.shown(), QStringList({ "Right Click", "Shift + Click" }));
    // a double click counts
    run.to(1700);
    run.row.buttonPress(Qt::LeftButton, Qt::ShiftModifier, run.now);
    QCOMPARE(run.shown().last(), QString("Shift + Click ×2 (held)"));
    run.row.buttonRelease(Qt::LeftButton, run.now + 30);

    // the wheel: one label a scroll, its count changed at most every 100 ms (a trackpad's small steps add up)
    Run wheel;
    int changes = 0;
    QObject::connect(&wheel.row, &QAbstractItemModel::dataChanged, [&changes] { ++changes; });
    for (int i = 0; i < 40; ++i) {
        wheel.to(1000 + i * 10);
        wheel.row.wheel(-30, Qt::NoModifier, wheel.now);   // a quarter notch every 10 ms: 10 notches in 0.4 s
    }
    wheel.to(1600);
    QCOMPARE(wheel.shown(), QStringList({ "Scroll Down ×10" }));
    QVERIFY2(changes <= 6, qPrintable(QString("%1 changes in 0.6 s").arg(changes)));
}

// --- the row's life --------------------------------------------------------------------------------------------------

void KeysOnScreenTests::testFadeAndGone() {
    Run run;
    run.press(1000, Qt::Key_Escape);
    run.release(1100, Qt::Key_Escape);
    run.to(3099);
    QCOMPARE(run.shown(), QStringList({ "Esc" }));
    QCOMPARE(run.row.data(run.row.index(0), KeysOnScreenRow::FadingRole).toBool(), false);
    run.to(3100);   // 2 s after it was let go: fading
    QCOMPARE(run.row.data(run.row.index(0), KeysOnScreenRow::FadingRole).toBool(), true);
    run.to(3349);
    QCOMPARE(run.shown().size(), 1);
    run.to(3350);   // faded out over 0.25 s
    QCOMPARE(run.shown(), QStringList());
    // a held key never fades
    run.press(4000, Qt::Key_Up);
    run.to(9000);
    QCOMPARE(run.shown(), QStringList({ "↑ (held)" }));
}

// performance's item 2: fades due within 0.3 s of each other start together
void KeysOnScreenTests::testFadesTogether() {
    Run run;
    run.press(1000, Qt::Key_Escape);
    run.release(1050, Qt::Key_Escape);
    run.press(1200, Qt::Key_Tab);
    run.release(1250, Qt::Key_Tab);
    run.to(3050);
    QCOMPARE(run.row.data(run.row.index(0), KeysOnScreenRow::FadingRole).toBool(), true);
    QCOMPARE(run.row.data(run.row.index(1), KeysOnScreenRow::FadingRole).toBool(), true);
    run.to(3300);
    QCOMPARE(run.shown(), QStringList());
}

void KeysOnScreenTests::testSixAtMost() {
    Run run;
    const int keys[] = { Qt::Key_F1, Qt::Key_F2, Qt::Key_F3, Qt::Key_F4, Qt::Key_F5, Qt::Key_F6, Qt::Key_F7 };
    for (int i = 0; i < 7; ++i) {
        run.press(1000 + i * 50, keys[i]);
        run.release(1020 + i * 50, keys[i]);
    }
    QCOMPARE(run.shown(), QStringList({ "F2", "F3", "F4", "F5", "F6", "F7" }));
    run.row.dropOldest();
    QCOMPARE(run.shown().first(), QString("F3"));
}

// performance's item 3: idle with nothing shown, nothing is due (the app's timer stops)
void KeysOnScreenTests::testNothingDueWhenEmpty() {
    Run run;
    QCOMPARE(run.row.nextDeadline(), qint64(-1));
    run.press(1000, Qt::Key_Escape);
    run.release(1050, Qt::Key_Escape);
    QVERIFY(run.row.nextDeadline() > 0);
    run.to(5000);
    QCOMPARE(run.shown(), QStringList());
    QCOMPARE(run.row.nextDeadline(), qint64(-1));
    // and clearing an empty row changes nothing
    int resets = 0;
    QObject::connect(&run.row, &QAbstractItemModel::modelReset, [&resets] { ++resets; });
    run.row.clear();
    QCOMPARE(resets, 0);
}

// the sign-in page opening or a field taking the focus clears the row (KeysOnScreen.cpp, at an event and at the
// deadline alike): a key held back just before is never drawn after, and nothing stays due
void KeysOnScreenTests::testClearDropsAHeldBackKey() {
    Run run;
    run.press(1000, Qt::Key_W);   // a key that types: held back for 300 ms
    run.to(1100);
    QCOMPARE(run.shown(), QStringList());
    QVERIFY(run.row.nextDeadline() > 0);   // the control: it is due
    run.row.clear();
    QCOMPARE(run.row.nextDeadline(), qint64(-1));
    run.to(2000);   // still held: without the clear it would be drawn lit as a control
    QCOMPARE(run.shown(), QStringList());
}
