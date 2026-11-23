//
//  libraries/vk/src/vk/CardChoice.h
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  Which graphics card Vulkan uses, in one place for the probe (Loader.cpp) and the device (Context.cpp).
//
//  THE RULE: among the cards that can be used, a discrete one before an integrated one; the first listed wins a tie.
//
//  A CARD ASKED FOR BY NAME (the app's --graphics-card, for support and testing on a machine with two cards): only
//  cards whose name holds the asked text (letters compared case-blind) are candidates, then the rule above. When no
//  usable card's name holds it, NO card is picked: the caller says so with the names seen and the app draws with
//  OpenGL. Another card is never used in the asked one's place, so a test of one card cannot quietly run on the
//  other.
//
//  Nothing here includes or calls Vulkan, and nothing here uses Qt.
//
#pragma once

#include <string>
#include <vector>

namespace vkutil {

struct CardCandidate {
    std::string name;        // as the driver names it
    bool discrete { false };
    bool usable { true };    // the probe: every card; the device: one whose graphics queue can present to the window
};

// A text that may be asked for: 1 to 64 characters, each a plain printable one (space to '~').
static const size_t MAX_CARD_TEXT = 64;
bool isCardText(const std::string& text);

// The text asked for at this start, empty for none. Set once, by the app, before the probe and before any other
// thread exists; a text that is not isCardText is not stored (false). Read by the probe and by the device's choice.
bool setAskedCard(const std::string& text);
const std::string& askedCard();

// The index of the card the rule picks, -1 for none. asked: empty for none.
int pickCard(const std::vector<CardCandidate>& cards, const std::string& asked);

// The names seen, for a line a person reads: "A, B"; "none" for an empty list. Characters that are not plain
// printable ones are written as '?', and a name is cut at 64, so a driver's name cannot break a log line.
std::string cardNames(const std::vector<CardCandidate>& cards);

// "the graphics card asked for ("<asked>") is not among the cards that can be used here: <names>"
std::string cardNotFound(const std::vector<CardCandidate>& cards, const std::string& asked);

}
