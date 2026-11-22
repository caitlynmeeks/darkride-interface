//
//  BuildAheadListTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The list of pipelines to build ahead and its budget (entry 57 commit 4; gpu/BuildAhead.h): plain values and gpu
//  objects only, no device, no backend, no clock of its own (every time is given by the test).
//
#ifndef hifi_BuildAheadListTests_h
#define hifi_BuildAheadListTests_h

#include <string>

#include <QtTest/QtTest>

class BuildAheadListTests : public QObject {
    Q_OBJECT
private slots:
    void testTheBucketGivesEightThenOneBackEveryTwoSecondsAndNeverMoreThanEight();
    void testAPresentedFrameBuildsAtMostOne();
    void testBehindTheLoadingScreenTheSpendIsLookedAtBeforeEachBuild();
    void testThreeHundredDistinctPairsAddTwoHundredFiftySixAndTheLockIsTakenThatOften();
    void testAnEqualPairIsNotAddedAndDoesNotCount();
    void testTakeHandsInOrderWithTicketsNeverZeroNeverTwice();
    void testBuiltFoundAndRefusedAreDoneAndHeldGoesBackToTheFront();
    void testAPairWithNoAnswerGoesBackOnceALaterDrainFrameRan();
    void testTheBackstopIsTwoSecondsLoadingAndPresented();
    void testAFrameSlowerThanAQuarterSecondIsNotHandedAgain();
    void testALateAnswerOfAnyResultChangesNothing();
    void testADonePairIsNeverMovedByAnyAnswer();
    void testAnUnknownTicketIsCountedAndChangesNothing();
    void testARefusedPairIsDoneStaysKnownAndIsNeverHandedAgainUntilANewVisit();
    void testRefuseObeysTheLateTicketRuleAndNeverMovesADonePair();
    void testRefuseSaysNothingAboutWhichDrainFrameRan();
    void testAnAnswerNeverGrowsATable();
    void testHeldWithNoFrameGoesBackToTheFrontWithItsOwnCount();
    void testTheDrainStepFollowsItsOrder();
    void testStopHandingEndsTheDrainAndTheAsksAndLetsGoOfNothing();
    void testTheCountsTextSaysEveryCount();
    void testTheDrainHasOneOwnerSetOnce();
    void testAQueuedPairHoldsItsPipelineAndProgram();
    void testNewVisitLetsGoOfEverythingAndLeavesTheRideFlag();
    void testCloseLetsGoOfEverythingAndRefusesEveryLaterAsk();
    void testAKindSeenStaysSeenOverANewVisitUntilTheEnd();
    void testAWorldChangeCarriesOnlyMarkedPairsThatAreNotDone();
    void testACarriedPairRidesOneWorldChangeUnlessAskedAgain();
    void testAWorldChangeWithNoDrainFrameSinceTheLastSpendsNoCarry();
    void testOneMoreMarkedPairThanTheCapKeepsTheCapInsideTheVisitsCount();
    void testAnEqualMarkedAskMarksThePairTheListHolds();
    void testTheHoldsTargetIncludesCarriedPairs();
    void testAStoppedOrClosedListCarriesNothing();
    void testTheHoldDoesNotBeginWithNothingOpenNoDrainAStopOrAPassedCeiling();
    void testTheHoldWaitsForThePairsAskedBeforeItBeganAndNoOthers();
    void testTheHoldEndsAtTheGatesCeilingItsOwnCeilingOrAStop();
    void testTheLockIsFreeBetweenATakeAndItsAnswer();
    void testTheFlagsStartOnTheSafeSide();
    void testTheProcessHasOneListAndEndClosesIt();
};

#endif // hifi_BuildAheadListTests_h
