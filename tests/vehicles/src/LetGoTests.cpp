//
//  LetGoTests.cpp
//  tests/vehicles/src
//
//  The input a driver who has let go applies (VehicleInput::letGo).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LetGoTests.h"

#include <cmath>
#include <limits>

#include <VehicleInput.h>

#include <test-utils/QTestExtensions.h>

QTEST_MAIN(LetGoTests)

namespace {
    VehicleInput driving() {
        VehicleInput input;
        input.sequence = 41;
        input.throttle = 1.0f;
        input.steering = -0.7f;
        input.brake = 0.0f;
        input.handBrake = 0.0f;
        input.pitch = 0.3f;
        input.lift = -0.4f;
        input.trim = 1.0f;
        return input;
    }
}

void LetGoTests::aCarBrakes() {
    VehicleInput input = driving();
    input.letGo(false);
    QCOMPARE(input.throttle, 0.0f);
    QCOMPARE(input.steering, 0.0f);
    QCOMPARE(input.pitch, 0.0f);
    QCOMPARE(input.lift, 0.0f);
    QCOMPARE(input.trim, 0.0f);
    QCOMPARE(input.brake, VehicleInput::LET_GO_BRAKE);
    QVERIFY(VehicleInput::LET_GO_BRAKE >= 0.5f);   // what the authority holds for a driver who has gone quiet
}

void LetGoTests::aHarderBrakeIsKept() {
    VehicleInput input = driving();
    input.brake = 0.9f;
    input.letGo(false);
    QCOMPARE(input.brake, 0.9f);
    QCOMPARE(input.throttle, 0.0f);

    input = driving();
    input.brake = 0.2f;
    input.letGo(false);
    QCOMPARE(input.brake, VehicleInput::LET_GO_BRAKE);
}

void LetGoTests::anAirshipDrifts() {
    VehicleInput input = driving();
    input.letGo(true);
    QCOMPARE(input.throttle, 0.0f);
    QCOMPARE(input.steering, 0.0f);
    QCOMPARE(input.pitch, 0.0f);
    QCOMPARE(input.lift, 0.0f);
    QCOMPARE(input.trim, 0.0f);
    QCOMPARE(input.brake, 0.0f);   // an airship has no brake to hold
}

void LetGoTests::whatStays() {
    VehicleInput input = driving();
    input.handBrake = 1.0f;
    input.letGo(false);
    QCOMPARE(input.handBrake, 1.0f);
    QCOMPARE(input.sequence, (uint32_t)41);

    input = driving();
    input.letGo(false);
    QCOMPARE(input.handBrake, 0.0f);   // never set by letting go
}

void LetGoTests::notANumber() {
    VehicleInput input = driving();
    input.throttle = std::numeric_limits<float>::quiet_NaN();
    input.steering = std::numeric_limits<float>::infinity();
    input.brake = std::numeric_limits<float>::quiet_NaN();
    input.letGo(false);
    QCOMPARE(input.throttle, 0.0f);
    QCOMPARE(input.steering, 0.0f);
    QCOMPARE(input.brake, VehicleInput::LET_GO_BRAKE);
    QVERIFY(!input.isIdle());
}

void LetGoTests::twiceIsOnce() {
    VehicleInput once = driving();
    once.letGo(false);
    VehicleInput twice = once;
    twice.letGo(false);
    QVERIFY(once.sameControls(twice));
    QCOMPARE(once.sequence, twice.sequence);
}
