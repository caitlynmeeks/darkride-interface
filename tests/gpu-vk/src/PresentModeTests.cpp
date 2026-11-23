//
//  PresentModeTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "PresentModeTests.h"

#include <vector>

#include <vk/Swapchain.h>

QTEST_GUILESS_MAIN(PresentModeTests)

using namespace vkutil;

namespace {
using Modes = std::vector<VkPresentModeKHR>;
const VkPresentModeKHR FIFO = VK_PRESENT_MODE_FIFO_KHR;
const VkPresentModeKHR RELAXED = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
const VkPresentModeKHR IMMEDIATE = VK_PRESENT_MODE_IMMEDIATE_KHR;
const VkPresentModeKHR MAILBOX = VK_PRESENT_MODE_MAILBOX_KHR;
const UnsyncedOrder ORDERS[] { UnsyncedOrder::ImmediateFirst, UnsyncedOrder::MailboxFirst };
}

void PresentModeTests::testThrottledIsFifoWhateverIsOffered() {
    for (UnsyncedOrder order : ORDERS) {
        QCOMPARE(choosePresentMode(Modes { FIFO, IMMEDIATE, MAILBOX }, false, order), FIFO);
        QCOMPARE(choosePresentMode(Modes { IMMEDIATE }, false, order), FIFO);
        QCOMPARE(choosePresentMode(Modes {}, false, order), FIFO);
    }
}

void PresentModeTests::testImmediateFirst() {
    const UnsyncedOrder order = UnsyncedOrder::ImmediateFirst;
    QCOMPARE(choosePresentMode(Modes { FIFO, MAILBOX, IMMEDIATE }, true, order), IMMEDIATE);
    QCOMPARE(choosePresentMode(Modes { FIFO, IMMEDIATE }, true, order), IMMEDIATE);
    QCOMPARE(choosePresentMode(Modes { FIFO, MAILBOX }, true, order), MAILBOX);
}

void PresentModeTests::testMailboxFirst() {
    const UnsyncedOrder order = UnsyncedOrder::MailboxFirst;
    QCOMPARE(choosePresentMode(Modes { FIFO, IMMEDIATE, MAILBOX }, true, order), MAILBOX);
    QCOMPARE(choosePresentMode(Modes { FIFO, MAILBOX }, true, order), MAILBOX);
    QCOMPARE(choosePresentMode(Modes { FIFO, IMMEDIATE }, true, order), IMMEDIATE);   // only where MAILBOX is not offered
}

void PresentModeTests::testNeitherOfferedIsFifo() {
    for (UnsyncedOrder order : ORDERS) {
        QCOMPARE(choosePresentMode(Modes { FIFO }, true, order), FIFO);
        QCOMPARE(choosePresentMode(Modes { FIFO, RELAXED }, true, order), FIFO);
    }
}

void PresentModeTests::testAnEmptyListIsFifo() {
    for (UnsyncedOrder order : ORDERS) {
        QCOMPARE(choosePresentMode(Modes {}, true, order), FIFO);
    }
}

void PresentModeTests::testTheListsOrderDoesNotMatter() {
    QCOMPARE(choosePresentMode(Modes { MAILBOX, IMMEDIATE, FIFO }, true, UnsyncedOrder::ImmediateFirst), IMMEDIATE);
    QCOMPARE(choosePresentMode(Modes { IMMEDIATE, MAILBOX, FIFO }, true, UnsyncedOrder::ImmediateFirst), IMMEDIATE);
    QCOMPARE(choosePresentMode(Modes { MAILBOX, IMMEDIATE, FIFO }, true, UnsyncedOrder::MailboxFirst), MAILBOX);
    QCOMPARE(choosePresentMode(Modes { IMMEDIATE, MAILBOX, FIFO }, true, UnsyncedOrder::MailboxFirst), MAILBOX);
}

void PresentModeTests::testOtherModesAreNeverChosen() {
    // a mode this helper does not know (the relaxed FIFO, a shared-image mode) is never the answer
    const VkPresentModeKHR shared = VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR;
    for (UnsyncedOrder order : ORDERS) {
        QCOMPARE(choosePresentMode(Modes { RELAXED, shared }, true, order), FIFO);
        QCOMPARE(choosePresentMode(Modes { shared, RELAXED, FIFO }, true, order), FIFO);
    }
}
