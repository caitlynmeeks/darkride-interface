//
//  PanelHoldsTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The Vulkan backend's book of a panel's shared pictures (libraries/gpu-vk VKPanelHolds.h): when a draw may read a
//  panel's copy, and how holds are kept and given back. The producer is a counting stand-in for a panel's pool: it
//  says which thread let its last pointer go and how many surfaces were inside it then. No device, no surface.
//
#ifndef hifi_PanelHoldsTests_h
#define hifi_PanelHoldsTests_h

#include <QtTest/QtTest>

class PanelHoldsTests : public QObject {
    Q_OBJECT
private slots:
    // the draw's bind: the three cases, and the two halves of the middle one
    void testNoPictureYetDrawsTheStandIn();
    void testAPictureOfTheSourceNamedNowIsRead();
    void testAMovedStampDrawsTheStandIn();
    // the holds
    void testNoSourceAnswersNothing();
    void testAHoldWaitsForItsFrame();
    void testABusyTakeKeepsNoPlace();
    void testABusyGiveBackStaysInItsPlace();
    void testNoRoomDoesNotAskTheSource();
    void testAHoldGoesBackToItsOwnSource();
    void testTheMostFramesAHoldWasOut();
    void testAFramesCopiesUsedUpDoesNotAskTheNextSource();
    // the 3D side's half of "the view's thread never releases a surface" (the pool's half: tests/surface-mailbox)
    void testTheLastPointerDroppedHereFindsNoSurfaceInside();
    void testOneHoldOutKeepsTheSourceUntilItsGiveBack();
};

#endif
