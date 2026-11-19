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
// which pass as ever, and that every dropped one is counted in a line. And the rule for a sender who may only move
// it: a parked entity keeps its place when the place given is at or beyond the bounds (EntitySimulation::
// isParkedAtBounds, parkedMoveNotTaken).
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
    void aMoversPlaceAtTheBoundsIsNotTaken_data();
    void aMoversPlaceAtTheBoundsIsNotTaken();
    void aMoverPutsTheParkedEntityBackInside();
    void anEditorsMoveToTheBoundLandsAtTheBound();
    void anEditorsEditWithOtherPropertiesPasses();
    void aMoversUpdateNamingAParentPassesWhole();
    void aMoversSpeedWithoutAPlaceEndsParked();
    void aMoverIsAnsweredAtMostOnceASecond();
};
