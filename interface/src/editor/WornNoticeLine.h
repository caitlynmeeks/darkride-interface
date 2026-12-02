//
//  WornNoticeLine.h
//  interface/src/editor
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  What the wearer reads when one of their own worn items didn't go on (WornItemNotices::refused): the first sentence
//  for Build mode's status bar or the banner's first line, the second for its tooltip or the banner's second line.
//  Fixed words chosen from the action, the reason and the count alone: never an item's name, id or owner. Apart from
//  the Editor so it can be tested alone.
//

#ifndef hifi_WornNoticeLine_h
#define hifi_WornNoticeLine_h

#include <QtCore/QString>

#include <WornItemNotices.h>

namespace wornnoticeline {

struct Line {
    QString text;      // sentence 1: the status bar's line, or the banner's first line
    QString tooltip;   // sentence 2: the status bar's tooltip, or the banner's second line
};

// count: how many didn't go on in one go (1 or less: one item)
Line forRefusal(WornItemNotices::Action action, WornItemNotices::Reason reason, int count);

}

#endif // hifi_WornNoticeLine_h
