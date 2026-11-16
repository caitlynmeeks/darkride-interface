//
//  AudioJitterBufferTests.h
//
//  Created by audio on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_AudioJitterBufferTests_h
#define hifi_AudioJitterBufferTests_h

#include <QtTest/QtTest>

class AudioJitterBufferTests : public QObject {
    Q_OBJECT
private slots:
    void lostPacketConcealedOnce_data();
    void lostPacketConcealedOnce();
    void lostPacketIsNotJitter();
    void stallStillGrowsTheBuffer();
    void longerStallsRaiseTheTarget();
    void longStall_data();
    void longStall();
    void underrunConcealsAndKeepsPlaying();
    void latePacketsPlayed();
    void concealmentRunsCounted();
    void standingDelayDropped_data();
    void standingDelayDropped();
    void delayStep_data();
    void delayStep();
    void stallAsTheKnobDeliversIt_data();
    void stallAsTheKnobDeliversIt();
    void lateWaitAfterAnOutage_data();
    void lateWaitAfterAnOutage();
    void steadyLink_data();
    void steadyLink();
    void cleanup();
};

#endif // hifi_AudioJitterBufferTests_h
