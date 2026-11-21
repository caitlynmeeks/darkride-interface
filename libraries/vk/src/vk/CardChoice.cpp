//
//  libraries/vk/src/vk/CardChoice.cpp
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors. MIT License.
//
//  See CardChoice.h.
//
#include "CardChoice.h"

namespace vkutil {

namespace {

bool plain(char c) {
    return c >= ' ' && c <= '~';
}

char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

// does `name` hold `text`, letters compared case-blind (ASCII letters only: the asked text has no others)
bool holds(const std::string& name, const std::string& text) {
    if (text.size() > name.size()) {
        return false;
    }
    for (size_t at = 0; at + text.size() <= name.size(); ++at) {
        size_t i = 0;
        while (i < text.size() && lower(name[at + i]) == lower(text[i])) {
            ++i;
        }
        if (i == text.size()) {
            return true;
        }
    }
    return false;
}

std::string& stored() {
    static std::string text;
    return text;
}

std::string printable(const std::string& name) {
    std::string out;
    for (size_t i = 0; i < name.size() && i < MAX_CARD_TEXT; ++i) {
        out.push_back(plain(name[i]) ? name[i] : '?');
    }
    return out;
}

}   // namespace

bool isCardText(const std::string& text) {
    if (text.empty() || text.size() > MAX_CARD_TEXT) {
        return false;
    }
    for (char c : text) {
        if (!plain(c)) {
            return false;
        }
    }
    return true;
}

bool setAskedCard(const std::string& text) {
    if (!isCardText(text)) {
        return false;
    }
    stored() = text;
    return true;
}

const std::string& askedCard() {
    return stored();
}

int pickCard(const std::vector<CardCandidate>& cards, const std::string& asked) {
    int picked = -1;
    int best = -1;
    for (size_t i = 0; i < cards.size(); ++i) {
        const CardCandidate& card = cards[i];
        if (!card.usable || (!asked.empty() && !holds(card.name, asked))) {
            continue;
        }
        const int score = card.discrete ? 2 : 1;
        if (score > best) {
            best = score;
            picked = (int)i;
        }
    }
    return picked;
}

std::string cardNames(const std::vector<CardCandidate>& cards) {
    std::string names;
    for (const CardCandidate& card : cards) {
        if (!names.empty()) {
            names += ", ";
        }
        names += printable(card.name);
        if (!card.usable) {
            names += " (cannot draw to the window)";
        }
    }
    return names.empty() ? std::string("none") : names;
}

std::string cardNotFound(const std::vector<CardCandidate>& cards, const std::string& asked) {
    return "the graphics card asked for (\"" + printable(asked) + "\") is not among the cards that can be used here: "
        + cardNames(cards);
}

}
