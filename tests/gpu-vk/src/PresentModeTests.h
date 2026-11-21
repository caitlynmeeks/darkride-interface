//
//  PresentModeTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The present mode a swapchain is made with (vkutil::choosePresentMode, libraries/vk Swapchain.cpp): the order the
//  caller asks for among the modes that do not wait for the display, and FIFO whenever none of them is offered or
//  none was asked for. No surface is asked: the offered lists are made by hand.
//
#ifndef hifi_PresentModeTests_h
#define hifi_PresentModeTests_h

#include <QtTest/QtTest>

class PresentModeTests : public QObject {
    Q_OBJECT
private slots:
    void testThrottledIsFifoWhateverIsOffered();
    void testImmediateFirst();
    void testMailboxFirst();
    void testNeitherOfferedIsFifo();
    void testAnEmptyListIsFifo();
    void testTheListsOrderDoesNotMatter();
    void testOtherModesAreNeverChosen();
};

#endif // hifi_PresentModeTests_h
