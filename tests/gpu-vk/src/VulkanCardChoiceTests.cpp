//
//  VulkanCardChoiceTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "VulkanCardChoiceTests.h"

#include <string>
#include <vector>

#include <vk/CardChoice.h>

QTEST_GUILESS_MAIN(VulkanCardChoiceTests)

using namespace vkutil;

namespace {
// a laptop with two cards, the integrated one listed first
std::vector<CardCandidate> twoCards() {
    return { { "AMD Radeon(TM) 780M", false, true }, { "NVIDIA GeForce RTX 5060 Laptop GPU", true, true } };
}
}

void VulkanCardChoiceTests::testTheRuleWithNothingAsked() {
    QCOMPARE(pickCard({}, ""), -1);
    QCOMPARE(pickCard(twoCards(), ""), 1);   // a discrete card before an integrated one
    // the first listed wins a tie
    QCOMPARE(pickCard({ { "A", false, true }, { "B", false, true } }, ""), 0);
    QCOMPARE(pickCard({ { "A", true, true }, { "B", true, true } }, ""), 0);
    // a card that cannot draw to the window is never picked
    std::vector<CardCandidate> cards = twoCards();
    cards[1].usable = false;
    QCOMPARE(pickCard(cards, ""), 0);
    cards[0].usable = false;
    QCOMPARE(pickCard(cards, ""), -1);
}

void VulkanCardChoiceTests::testACardAskedForByName() {
    QCOMPARE(pickCard(twoCards(), "780M"), 0);      // the integrated one, though a discrete one is there
    QCOMPARE(pickCard(twoCards(), "radeon"), 0);    // letters case-blind
    QCOMPARE(pickCard(twoCards(), "RTX"), 1);
    QCOMPARE(pickCard(twoCards(), "rtx 5060"), 1);
    QCOMPARE(pickCard(twoCards(), "GPU"), 1);       // only one name holds it
    QCOMPARE(pickCard(twoCards(), "a"), 1);         // both hold it: the rule decides among them
    // a card that isn't there: none, never the other one
    QCOMPARE(pickCard(twoCards(), "Arc"), -1);
    QCOMPARE(pickCard(twoCards(), "RTX 5060 Laptop GPU and more"), -1);
    // the asked card is there and cannot draw to the window: none
    std::vector<CardCandidate> cards = twoCards();
    cards[0].usable = false;
    QCOMPARE(pickCard(cards, "780M"), -1);
    QCOMPARE(QByteArray::fromStdString(cardNotFound(cards, "780M")),
             QByteArray("the graphics card asked for (\"780M\") is not among the cards that can be used here: "
                        "AMD Radeon(TM) 780M (cannot draw to the window), NVIDIA GeForce RTX 5060 Laptop GPU"));
}

void VulkanCardChoiceTests::testWhichTextsMayBeAsked() {
    QVERIFY(isCardText("RTX"));
    QVERIFY(isCardText("AMD Radeon(TM) 780M"));
    QVERIFY(isCardText(std::string(64, 'x')));
    QVERIFY(!isCardText(""));
    QVERIFY(!isCardText(std::string(65, 'x')));
    QVERIFY(!isCardText("RTX\n5060"));
    QVERIFY(!isCardText(std::string("RTX\0", 4)));
    QVERIFY(!isCardText("Radeon\xe2\x84\xa2"));   // not a plain character
    QVERIFY(!isCardText("\x7f"));

    // a refused text is not stored; a good one is, and is what the probe and the device read
    QVERIFY(askedCard().empty());
    QVERIFY(!setAskedCard("RTX\t5060"));
    QVERIFY(askedCard().empty());
    QVERIFY(setAskedCard("RTX"));
    QCOMPARE(QByteArray::fromStdString(askedCard()), QByteArray("RTX"));
}

void VulkanCardChoiceTests::testTheNamesInALine() {
    QCOMPARE(QByteArray::fromStdString(cardNames({})), QByteArray("none"));
    QCOMPARE(QByteArray::fromStdString(cardNames(twoCards())),
             QByteArray("AMD Radeon(TM) 780M, NVIDIA GeForce RTX 5060 Laptop GPU"));
    // a driver's name cannot break a line: other characters become '?', a long name is cut at 64
    QCOMPARE(QByteArray::fromStdString(cardNames({ { "Card\nGraphics backend: fake", true, true } })),
             QByteArray("Card?Graphics backend: fake"));
    QCOMPARE(QByteArray::fromStdString(cardNames({ { std::string(200, 'n'), true, true } })), QByteArray(64, 'n'));
}
