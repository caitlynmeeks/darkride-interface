//
//  ParkedAtBoundsTests.h
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <QtTest/QtTest>

// An entity parked at the world's bounds stays as it is when a simulator's update would only park it again where it
// stands (EntityTree::updateEntity's server branch, EntitySimulation::wouldOnlyParkAgain): which updates are dropped,
// which pass as ever, and that every dropped one is counted in a line.
class ParkedAtBoundsTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void aSimulatorsUpdateBeyondTheBoundsIsDropped();
    void twentyUpdatesAreTwentyDropped();
    void aPlaceThatIsNotANumberIsDropped();
    void aPlaceWithoutEndOnTheSameSideIsDropped();
    void exactlyAtTheBoundIsDroppedAndJustInsidePasses();
    void aPlaceThatParksElsewherePasses();
    void aMoveBackInsidePasses();
    void anOrdinaryEditPasses();
    void anEntityThatIsNotParkedPasses();
    void aSenderWithoutTheRightIsNotCounted();
    void everyDroppedUpdateIsInALine();
};
