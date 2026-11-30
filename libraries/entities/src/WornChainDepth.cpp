//
//  WornChainDepth.cpp
//  libraries/entities/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornChainDepth.h"

#include <algorithm>
#include <vector>

#include <QtCore/QSet>

#include <SharedUtil.h>

#include "EntityItem.h"
#include "EntityItemID.h"
#include "EntityTree.h"

WornFit judgeWornChange(const QUuid& wearerID, const QUuid& itemID, const QUuid& newParentID,
                        const AcceptedWornItems& accepted, const WornOutsideParent& outsideParent,
                        int maxDepth, int maxUnder) {
    auto endsTheLine = [&](const QUuid& id) {
        return id.isNull() || id == wearerID || id == AVATAR_SELF_ID;
    };

    // where the item is now, if it is accepted: the accepted items above it (a new parent among them moves it inside
    // the same branch, which adds nothing under them). The accepted items keep to the limits, so their line is looked at
    // no further than maxDepth.
    std::vector<QUuid> aboveNow;
    QUuid parentNow;
    const bool isAccepted = accepted.parentOf(itemID, parentNow);
    if (isAccepted) {
        QUuid id = parentNow;
        for (int step = 0; step < maxDepth && !endsTheLine(id) && id != itemID; ++step) {
            QUuid parentID;
            if (!accepted.parentOf(id, parentID)) {
                break;
            }
            aboveNow.push_back(id);
            id = parentID;
        }
    }

    // the accepted items under the item move with it: the ones naming it as their parent, and every level below them,
    // whether or not the item itself is accepted (an item taken away and sent again under the same id finds the items
    // left under it). Asked only once the item has a parent above it: an item worn on the avatar (or on no parent) is no
    // deeper than the limit with everything under it, as the accepted items keep to the limits, so a flat item never
    // asks.
    int countUnderItem = 0;
    int levelsUnderItem = 0;
    bool askedUnderItem = false;
    auto askUnderItem = [&] {
        if (!askedUnderItem) {
            askedUnderItem = true;
            accepted.under(itemID, countUnderItem, levelsUnderItem);
        }
    };

    // the new line of parents, from the new parent up: each parent adds a level to the deepest item that moves. The
    // accepted items reached from the new parent through accepted items alone are the ones it is counted under.
    int levelsAbove = 0;
    std::vector<QUuid> line;
    bool throughAccepted = true;
    int outsideAsked = 0;
    QUuid id = newParentID;
    while (!endsTheLine(id)) {
        if (id == itemID) {
            return WornFit::TooDeep;  // the item would be under itself
        }
        QUuid parentID;
        if (accepted.parentOf(id, parentID)) {
            if (throughAccepted) {
                line.push_back(id);
            }
        } else if (outsideParent && outsideAsked < maxDepth) {
            ++outsideAsked;
            if (!outsideParent(id, parentID)) {
                if (id == newParentID) {
                    return WornFit::WaitsForParent;
                }
                break;  // an avatar, or an entity that isn't here: the line ends
            }
            throughAccepted = false;
        } else {
            if (id == newParentID) {
                return WornFit::WaitsForParent;
            }
            break;
        }
        askUnderItem();
        if (1 + levelsUnderItem + ++levelsAbove > maxDepth) {
            return WornFit::TooDeep;  // also ends a loop of parents above the item
        }
        id = parentID;
    }

    for (const QUuid& above : line) {
        if (std::find(aboveNow.begin(), aboveNow.end(), above) != aboveNow.end()) {
            continue;  // already under it
        }
        int countUnder = 0;
        int levelsUnder = 0;
        accepted.under(above, countUnder, levelsUnder);
        if (countUnder + 1 + countUnderItem > maxUnder) {
            return WornFit::TooMany;
        }
    }
    return WornFit::Fits;
}

AcceptedWornItems acceptedWornItemsOf(const QHash<QUuid, QUuid>& parents) {
    const QHash<QUuid, QUuid>* map = &parents;
    // each parent's children, made the first time under is asked
    auto children = std::make_shared<QHash<QUuid, std::vector<QUuid>>>();
    auto made = std::make_shared<bool>(false);

    AcceptedWornItems accepted;
    accepted.parentOf = [map](const QUuid& id, QUuid& parentID) {
        auto found = map->find(id);
        if (found == map->end()) {
            return false;
        }
        parentID = found.value();
        return true;
    };
    accepted.under = [map, children, made](const QUuid& id, int& countUnder, int& levelsUnder) {
        if (!*made) {
            for (auto itr = map->constBegin(); itr != map->constEnd(); ++itr) {
                (*children)[itr.value()].push_back(itr.key());
            }
            *made = true;
        }
        // level by level; an item is counted once even if the map holds a loop
        countUnder = 0;
        levelsUnder = 0;
        QSet<QUuid> seen { id };
        std::vector<QUuid> level { id };
        while (!level.empty()) {
            std::vector<QUuid> next;
            for (const QUuid& parent : level) {
                auto kids = children->constFind(parent);
                if (kids == children->constEnd()) {
                    continue;
                }
                for (const QUuid& child : kids.value()) {
                    if (!seen.contains(child)) {
                        seen.insert(child);
                        next.push_back(child);
                    }
                }
            }
            if (!next.empty()) {
                ++levelsUnder;
                countUnder += (int)next.size();
            }
            level.swap(next);
        }
    };
    return accepted;
}

WornOutsideParent treeOutsideParent(const EntityTreePointer& tree) {
    return [tree](const QUuid& id, QUuid& parentID) {
        if (!tree || id.isNull()) {
            return false;
        }
        EntityItemPointer entity = tree->findEntityByEntityItemID(EntityItemID(id));
        if (!entity) {
            return false;
        }
        parentID = entity->getParentID();
        return true;
    };
}
