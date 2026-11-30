//
//  WornNoticeLine.cpp
//  interface/src/editor
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornNoticeLine.h"

#include <WornChainDepth.h>

namespace wornnoticeline {

// the design language's lines for a worn item that can't go on (error messages, example 6), word for word; the
// numbers come from the shared limits so the words follow if a limit changes
Line forRefusal(WornItemNotices::Action action, WornItemNotices::Reason reason, int count) {
    using Action = WornItemNotices::Action;
    using Reason = WornItemNotices::Reason;
    const QString deep = QString::number(MAX_WORN_CHAIN_DEPTH);
    const QString many = QString::number(MAX_WORN_ITEMS_UNDER_ONE);
    Line line;
    if (count > 1 && action == Action::Wear) {
        // several in one go (a saved avatar or an outfit put on): one line for all of them
        if (reason == Reason::NotOnWearer) {
            line.text = QString("%1 worn items didn't go on: worn items go on your own avatar, or on something you're "
                                "wearing.").arg(count);
            line.tooltip = "Wear them on your avatar instead.";
        } else {
            line.text = QString("%1 worn items didn't go on: worn items stack up to %2 deep, with up to %3 on one "
                                "item.").arg(count).arg(deep, many);
            line.tooltip = "Take some off, or wear them nearer your avatar.";
        }
        return line;
    }
    if (action == Action::Wear) {
        switch (reason) {
            case Reason::TooMany:
                line.text = QString("Can't wear it there: one worn item can hold up to %1 others, counting items worn "
                                    "on them.").arg(many);
                line.tooltip = "Take one off to add another.";
                break;
            case Reason::TooDeep:
                line.text = QString("Can't wear it there: worn items stack up to %1 deep.").arg(deep);
                line.tooltip = "Wear it on an item nearer your avatar.";
                break;
            case Reason::NotOnWearer:   // not reported yet: these words wait for the source that sends it
                line.text = "Can't wear it there: worn items go on your own avatar, or on something you're wearing.";
                line.tooltip = "Wear it on your avatar instead.";
                break;
        }
        return line;
    }
    // a new parent for one of the person's own worn items (Build mode, or their own script): nothing changed, however
    // many were turned down
    switch (reason) {
        case Reason::TooMany:
            line.text = QString("Can't use that parent: it would put more than %1 worn items on one item.").arg(many);
            break;
        case Reason::TooDeep:
            line.text = QString("Can't use that parent: it would stack worn items more than %1 deep.").arg(deep);
            break;
        case Reason::NotOnWearer:   // not reported yet, as above
            line.text = "Can't use that parent: a worn item can only go on your avatar or on something you're wearing.";
            break;
    }
    line.tooltip = "Nothing changed.";
    return line;
}

}
