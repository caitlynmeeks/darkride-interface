//
//  VisitorKeyCacheTests.h
//  tests/networking/src
//
//  The door's rules for what the metaverse answers about a visitor's key (VisitorKeyCache), on a made-up clock: no
//  network, no server.
//
//  Created by servers on 2026-11-12.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_VisitorKeyCacheTests_h
#define hifi_VisitorKeyCacheTests_h

#pragma once

#include <QtTest/QtTest>

class VisitorKeyCacheTests : public QObject {
    Q_OBJECT
private slots:
    void theTimesAreTheAgreedOnes();
    void aKeyCountsForItsLifetimeOnly();
    void aClockGoingBackNeverRunsAKeyOut();
    void aNoForgetsTheKeyAndRefusesAWhile();
    void aMadeUpNameHasNoKeyToForget();
    void aGoodAnswerEndsTheRefusal();
    void someoneInsideIsPutOutOnlyOnAConfirmedNo();
    void aGoodAnswerBetweenTheTwoClearsTheMark();
    void theRecheckTakesTurns();
    void aConfirmationGoesFirstAfterAMinute();
    void theRecheckAsksAtMostTwentyLongestWaitingFirst();
    void whatRunsOutIsForgotten();
    void theRefusalTableIsBounded();
};

#endif // hifi_VisitorKeyCacheTests_h
