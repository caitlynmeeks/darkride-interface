//
//  TrackDirectionTests.h
//  tests/vehicles/src
//
//  The direction of a track (TrackCurve::poseAt's tangent) against the curve's derivative computed in double
//  precision: its precision on short segments far from the origin, its continuity across control points, and the
//  answers where the curve has no direction of its own.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_TrackDirectionTests_h
#define hifi_TrackDirectionTests_h

#include <QtTest/QtTest>

class TrackDirectionTests : public QObject {
    Q_OBJECT
private slots:
    void precisionOnTheLoop();
    void continuityAcrossPoints();
    void positionRecord();
    void hardCases();
    void poseCost();
};

#endif // hifi_TrackDirectionTests_h
