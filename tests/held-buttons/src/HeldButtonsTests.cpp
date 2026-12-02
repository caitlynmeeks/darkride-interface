//
//  HeldButtonsTests.cpp
//  tests/held-buttons/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "HeldButtonsTests.h"

#include <QtTest/QtTest>

#include "ui/HeldButtons.h"

using heldbuttons::letGoOnFrontChange;

namespace {

// stands in for the camera's device (KeyboardMouseDevice): it holds what it was pressed with, and forgets as the
// device does (the buttons not in `down`, returned)
struct StandInDevice {
    Qt::MouseButtons held;
    int asked { 0 };
    void press(Qt::MouseButtons buttons) { held |= buttons; }
    Qt::MouseButtons forgetMouseButtonsNotIn(Qt::MouseButtons down) {
        ++asked;
        const Qt::MouseButtons forgotten = held & ~down;
        held &= down;
        return forgotten;
    }
};

const bool IN_FRONT = true;
const bool IN_THE_BACK = false;

}

void HeldButtonsTests::testLosingTheFront() {
    StandInDevice device;
    device.press(Qt::RightButton);
    QCOMPARE(letGoOnFrontChange(device, IN_FRONT, IN_THE_BACK), Qt::MouseButtons(Qt::RightButton));
    QCOMPARE(device.held, Qt::MouseButtons(Qt::NoButton));
}

void HeldButtonsTests::testComingBack() {
    // a press the device took while the app was in the back (a posted one)
    StandInDevice device;
    device.press(Qt::RightButton);
    QCOMPARE(letGoOnFrontChange(device, IN_THE_BACK, IN_FRONT), Qt::MouseButtons(Qt::RightButton));
    QCOMPARE(device.held, Qt::MouseButtons(Qt::NoButton));
}

void HeldButtonsTests::testEveryButton() {
    for (bool comingBack : { false, true }) {
        StandInDevice device;
        device.press(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
        QCOMPARE(letGoOnFrontChange(device, !comingBack, comingBack),
                 Qt::MouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton));
        QCOMPARE(device.held, Qt::MouseButtons(Qt::NoButton));
    }
}

void HeldButtonsTests::testAStaleReportedButtonDoesNotKeepIt() {
    // the riding test's order: a right press held, the app loses the front and comes back, and every move after still
    // reports the right button down. The move path forgets only buttons not reported down, so it alone keeps it held
    StandInDevice control;
    control.press(Qt::RightButton);
    QCOMPARE(control.forgetMouseButtonsNotIn(Qt::RightButton), Qt::MouseButtons(Qt::NoButton));
    QCOMPARE(control.held, Qt::MouseButtons(Qt::RightButton));
    // the change of front lets go of it whatever is reported, so the moves after find nothing held
    StandInDevice device;
    device.press(Qt::RightButton);
    letGoOnFrontChange(device, IN_FRONT, IN_THE_BACK);
    letGoOnFrontChange(device, IN_THE_BACK, IN_FRONT);
    QCOMPARE(device.forgetMouseButtonsNotIn(Qt::RightButton), Qt::MouseButtons(Qt::NoButton));
    QCOMPARE(device.held, Qt::MouseButtons(Qt::NoButton));
}

void HeldButtonsTests::testStayingKeepsADrag() {
    // a right-drag while the app stays in front, and a change from one state in the back to another (hidden,
    // suspended): nothing is let go, and the device isn't asked
    StandInDevice device;
    device.press(Qt::RightButton);
    QCOMPARE(letGoOnFrontChange(device, IN_FRONT, IN_FRONT), Qt::MouseButtons(Qt::NoButton));
    QCOMPARE(letGoOnFrontChange(device, IN_THE_BACK, IN_THE_BACK), Qt::MouseButtons(Qt::NoButton));
    QCOMPARE(device.held, Qt::MouseButtons(Qt::RightButton));
    QCOMPARE(device.asked, 0);
}

void HeldButtonsTests::testNothingHeld() {
    StandInDevice device;
    QCOMPARE(letGoOnFrontChange(device, IN_FRONT, IN_THE_BACK), Qt::MouseButtons(Qt::NoButton));
    QCOMPARE(letGoOnFrontChange(device, IN_THE_BACK, IN_FRONT), Qt::MouseButtons(Qt::NoButton));
    QCOMPARE(device.asked, 2);
}

QTEST_GUILESS_MAIN(HeldButtonsTests)
