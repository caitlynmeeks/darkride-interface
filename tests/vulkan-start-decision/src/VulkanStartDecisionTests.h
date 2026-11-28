//
//  VulkanStartDecisionTests.h
//  tests/vulkan-start-decision/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_VulkanStartDecisionTests_h
#define hifi_VulkanStartDecisionTests_h

#include <QtTest/QtTest>

class VulkanStartDecisionTests : public QObject {
    Q_OBJECT
private slots:
    void init();
    void testTheOptionsText();
    void testTheWholeTable();                              // D1, D10
    void testAnOptionStartReadsNoKey();                    // D4, D11
    void testALaunchWithoutAViewReadsNoKey();              // D15
    void testNoKeyIsReadWhereTheTickCouldNotStartVulkan(); // D12's other half: the constant false
    void testTheCheckboxOffReadsTwoKeysAndStoresNothing(); // D13
    void testAFoundMarkStopsTheTry();                      // D3, D7's decision, D8
    void testAFoundMarkWhoseWriterStillRuns();             // D16
    void testTheProbeFindsTheMarkWritten();                // D2
    void testAMarkThatCannotBeWritten();                   // D20
    void testTheProbesRefusals();                          // D6 (probe), D17 (probe)
    void testAViewThatCannotStart();                       // D6 (view), D7's first half, D17 (view)
    void testAPanelThatCannotStart();                      // D14, D17 (2D layer)
    void testTheWatchClearsAfterTwentyRisingTicks();       // D18
    void testAWholeSecondWithoutAFrameStartsTheCountAgain(); // D18
    void testTwoFramesASecondStillPass();                  // D18b
    void testNoRiseNeverClears();                          // D21, D22
    void testFramesThatStopLeaveTheMark();                 // D19
    void testThePanelStateMustBeKnownGood();
    void testAFailedPanelEndsTheWatch();
    void testTheLimit();                                   // D18 (end 5)
    void testTheGateAndItsSingleShot();                    // D18 (end 4), physics' (a)-(d)
    void testAnOptionStartGetsNoSingleShot();              // physics' (a)
    void testAnOptionStartNeverClearsAMark();              // security's MUST on draft 1
    void testEveryEndIsFinal();                            // D18 (T1: nothing answers after an end)
    void testACleanQuitWhileWatching();                    // D24, D19's two ends
    void testACleanQuitAfterTheLimit();                    // D23
    void testACleanQuitWithTheSingleShotPending();         // D24b
    void testACleanQuitAfterTheSingleShotLeftTheMark();    // D25
    void testACleanQuitWithAFailedPanelOrAnOptionStart();
    void testTheQuitActsOnItsOwnTicksAnswer();             // the quit's tick is the 20th rise: cleared ONCE
    void testTheQuitNeverClearsForAFailedPanelTheLimitOrAnOption();
    void testTheQuitAfterTheWatchEnded();                  // D23, D24b, D25 through quit()
    // the callers, read from the source (skipped when the source tree is not above the test's folder)
    void testTheCallersReadFinishedFramesOnly();           // qa: lastFinishedFrame(), never the round count
    void testTheSwitchIsSetOnlyAfterTheCardIsNamed();      // entry 63, N5c: physics' A28 (2), security's four points
    void testTheCallersClearTheMarkOnlyWhereTheRulesSay(); // security: an option start's five seconds leave a mark
    void testNoHandleOnTheTickOrTheMarkOutlivesItsCall();  // security: a kept handle stores its copy again
    void testNothingAfterTheGateWaitsUnticksOrCloses();    // performance T3, physics (c)
    void testEveryExitOfAStartHandsItsLineToTheLogFirst();
    void testTheQuitIsTheRulesQuit();
    void testTheLossExitCodeReachesTheWindowsEnd();         // rendering 11-28: a close after a loss exits 44 on Windows too
    // the report of a loss (graphics/VulkanLossReport.h)
    void testALossIsReportedOnce();
    void testTheNumberEndsWhatHasNotBegunToEnd();          // security's MUST on the app half's draft 2
    void testNoEndByTheNumberOnceTheQuitHasBegun();        // performance's MUST on the app half's draft 1
    void testTheLossReportsCallers();
    // the marker of a silent end (graphics/VulkanSilentEnd.h): security's M1-M7 on S10 part 1
    void testTheMarkersLine();                             // M1, M2: the exact line, each field's range
    void testWhatIsNotAMarkerIsRemovedAndNotCounted();     // M2: too big, other bytes, another version, a link
    void testASilentEndOnceThenAgain();                    // M7: once = said, Vulkan stays; twice = untick + again
    void testAnOrdinaryCloseBetweenStartsTheCountAgain();  // M5, M7
    void testBothMarksGiveTheStartsOwnDialogOnly();        // M5, M7
    void testASilentEndWithTheCheckboxOffAlready();
    void testNoMarkerIsTakenWhereNoKeyIsRead();
    void testTheEndLeavesTheMarkerAndTheNextStartTakesIt(); // M4, and the row that fails without the fix
    void testTheEndsCallers();                             // M4: the source's order
};

#endif // hifi_VulkanStartDecisionTests_h
