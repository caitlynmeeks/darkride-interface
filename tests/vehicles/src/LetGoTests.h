//
//  LetGoTests.h
//  tests/vehicles/src
//
//  The input a driver who has let go applies (VehicleInput::letGo): no throttle, the controls centred, the brake
//  held at least half on (not for an airship), the hand brake and the sequence untouched.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LetGoTests_h
#define hifi_LetGoTests_h

#include <QtTest/QtTest>

class LetGoTests : public QObject {
    Q_OBJECT
private slots:
    void aCarBrakes();
    void aHarderBrakeIsKept();
    void anAirshipDrifts();
    void whatStays();
    void notANumber();
    void twiceIsOnce();
};

#endif // hifi_LetGoTests_h
