//
//  MouseLookFractionTests.cpp
//  tests/mouse-look-fraction/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MouseLookFractionTests.h"

#include <QtGui/QMouseEvent>
#include <QtTest/QtTest>

#include <DependencyManager.h>
#include <controllers/UserInputMapper.h>
#include <input-plugins/KeyboardMouseDevice.h>

QTEST_MAIN(MouseLookFractionTests)

namespace {

// a click at the starting point first, so the device's click state is set before any move, then one update to
// settle the starting point
void startAt(KeyboardMouseDevice& device, const QPointF& position) {
    QMouseEvent press(QEvent::MouseButtonPress, position, position, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    device.mousePressEvent(&press);
    QMouseEvent release(QEvent::MouseButtonRelease, position, position, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    device.mouseReleaseEvent(&release);
    device.pluginUpdate(1.0f / 60.0f, controller::InputCalibrationData {});
}

void moveTo(KeyboardMouseDevice& device, const QPointF& position) {
    QMouseEvent move(QEvent::MouseMove, position, position, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    device.mouseMoveEvent(&move);
}

void update(KeyboardMouseDevice& device) {
    device.pluginUpdate(1.0f / 60.0f, controller::InputCalibrationData {});
}

float axis(const KeyboardMouseDevice& device, int channel) {
    return device.getInputDevice()->getAxis(channel).value;
}

}  // namespace

void MouseLookFractionTests::initTestCase() {
    DependencyManager::set<controller::UserInputMapper>();
}

void MouseLookFractionTests::testPartPointMoves() {
    KeyboardMouseDevice device;
    startAt(device, QPointF(100.25, 50.5));

    // right by 0.5 and up by 0.25 (y grows down the screen; up is the positive Y axis)
    moveTo(device, QPointF(100.75, 50.25));
    update(device);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_POS), 0.5f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_NEG), 0.0f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_Y_POS), 0.25f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_Y_NEG), 0.0f);

    // left by 0.375 and down by 0.125
    moveTo(device, QPointF(100.375, 50.375));
    update(device);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_POS), 0.0f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_NEG), 0.375f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_Y_POS), 0.0f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_Y_NEG), 0.125f);

    // no move: nothing
    update(device);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_POS), 0.0f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_NEG), 0.0f);
}

void MouseLookFractionTests::testSmallMovesAddUp() {
    KeyboardMouseDevice device;
    startAt(device, QPointF(200.0, 80.0));

    // twelve moves of a quarter point, one per update: three points in all
    float travel = 0.0f;
    for (int step = 1; step <= 12; ++step) {
        moveTo(device, QPointF(200.0 + 0.25 * step, 80.0));
        update(device);
        const float moved = axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_POS);
        QCOMPARE(moved, 0.25f);
        travel += moved;
    }
    QCOMPARE(travel, 3.0f);

    // two events between updates: their sum
    moveTo(device, QPointF(203.5, 80.0));
    moveTo(device, QPointF(204.125, 80.0));
    update(device);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X_POS), 1.125f);
}

void MouseLookFractionTests::testCursorPosition() {
    KeyboardMouseDevice device;
    startAt(device, QPointF(10.0, 10.0));
    moveTo(device, QPointF(321.75, 123.5));
    update(device);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_X), 321.75f);
    QCOMPARE(axis(device, KeyboardMouseDevice::MOUSE_AXIS_Y), 123.5f);
}
