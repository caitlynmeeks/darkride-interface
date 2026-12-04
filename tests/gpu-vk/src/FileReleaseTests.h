//
//  FileReleaseTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-12-04.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Letting the texture cache's open files go while Vulkan draws (libraries/gpu-vk VKFileRelease.h): when the
//  thread decides to (plain numbers, no clock), where the backend's source calls it, and three rows that run the
//  real thread against the gpu library's own release with no file open. No device is made.
//
#ifndef hifi_FileReleaseTests_h
#define hifi_FileReleaseTests_h

#include <QtTest/QtTest>

class FileReleaseTests : public QObject {
    Q_OBJECT
private slots:
    void testNothingIsDueBeforeTheFirstQuietHasPassed();
    void testWhenQuietTheFilesGoAtEveryLookAlsoWithNothingMade();
    void testOneMakeIsLetGoAfterTheQuietAndNotBefore();
    void testMakesThatKeepComingPutTheQuietOffButNotTheTimeCeiling();
    void testSparseMakesAreLetGoByTheTimeCeiling();
    void testAtTheCeilingTheFilesGoAtOnceAndOneUnderItTheyDoNot();
    void testADueLettingGoStaysDueUntilItIsDone();
    void testAClockThatReadsEarlierIsNoTimePassed();
    void testACountUnderTheLastLetGoReadsAsNothingMade();
    void testHeldBackItLooksAgainSoonForABoundedRun();
    void testAHoldBackEndsAfterItsBoundAndStartsAgainForTheNextOne();
    void testTheMakesReadSitsInsideItsScopeBySource();
    void testTheBackendArmsAtItsStartAndStopsFirstAtItsEndBySource();
    void testThePresentThreadsPartIsThreeStepsOnTwoCountsBySource();
    void testTheThreadWaitsForAMakeIsWaitedForAndHasTheOneCallBySource();
    void testTheRealThreadLetsGoHoldsBackForAMakeAndStops();
    void testAHeldBackLettingGoIsForcedAfterItsBound();
    void testTheThreadEndsWithTheLastArmedBackend();
};

#endif
