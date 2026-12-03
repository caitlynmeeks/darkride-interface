//
//  WornItemsPassTests.h
//  tests/worn-items-pass/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WornItemsPassTests_h
#define hifi_WornItemsPassTests_h

#include <QtTest/QtTest>

// other avatars' worn items, built a few each frame (OtherAvatarWornItems): what each pass takes, and what it costs
class WornItemsPassTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void onlyTheBuildStepFindsAHashForWriting();
    void anEmptyLineAsksNothing();
    void intakeOfEightWearersOfAFullOutfit();
    void aPassWithAHundredWearersInLine();
    void aFlatArrivalAloneAndBesideAMovingParent();
    void aHundredItemsNotBuiltWhileABuiltOneMoves();
    void aFullOutfitTakenOffAtOnce();
    void aBroomOfSixteenThenItsTopChanged();
    void anItemBackToItsBuiltVersionIsBuiltAtItsNextChange();
    void aFailedItemIsReadAgainOnlyAtItsNextVersion();
    void aVersionHoldingANumberNotFiniteIsNotBuilt();
    void theCheckOverWhatTheReaderKeeps();
    void stockItemsOfEveryTypePassTheCheck();
    void theListCoversEveryNumberAReaderCarries();
    void aBuildsTimeBesideSixteenSixtyFourAndAFullOutfit();
    void onlyTypesOnTheListAreBuilt();
    void aBuiltItemWhoseTypeChangesIsRemoved();
    void aVehicleAFrameOrATrackCarIsNotBuilt();
    void aWornItemSitsOnlyOnItsWearerOrItsOwnItems();
    void aMaterialSitsOnItsWearerOrAWornItemThatIsntAMaterial();
    void theStandInsTimeATurn();
    void aWornItemOnTheViewerOnAnotherWearersItemOrUnderARefusedOneIsNotBuilt();
    void anotherAvatarsWornItemsNeverCollide();
};

#endif // hifi_WornItemsPassTests_h
