//
//  WornChangeTurns.cpp
//  libraries/entities/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornChangeTurns.h"

#include <algorithm>
#include <limits>

void WornChangeTurns::wants(const QUuid& wearerID) {
    if (!_inLine.contains(wearerID)) {
        _inLine.insert(wearerID);
        _line.push_back(wearerID);
    }
}

void WornChangeTurns::forget(const QUuid& wearerID) {
    if (_inLine.remove(wearerID)) {
        _line.erase(std::remove(_line.begin(), _line.end(), wearerID), _line.end());
    }
}

void WornChangeTurns::clear() {
    _line.clear();
    _inLine.clear();
}

int WornChangeTurns::pass(const TakeOne& takeOne, int budget) {
    int touched = 0;
    bool tookOne = false;
    // each turn takes a change (touched grows by at least 1), takes a wearer out of the line, or ends the pass, so the
    // pass always ends
    while (!_line.empty() && (!tookOne || touched < budget)) {
        const QUuid wearerID = _line.front();
        const int room = tookOne ? budget - touched : std::numeric_limits<int>::max();
        int took = 0;
        bool more = false;
        const WornTurn turn = takeOne(wearerID, room, took, more);
        if (turn == WornTurn::NeedsMoreRoom && tookOne) {
            break;  // it keeps the front of the line: the next pass takes its change first
        }
        _line.pop_front();
        _inLine.remove(wearerID);
        if (turn == WornTurn::Took) {
            touched += std::max(took, 1);
            tookOne = true;
            if (more) {
                wants(wearerID);
            }
        }
        // a wearer with nothing to take now leaves the line until it has a change again
    }
    return touched;
}

void WornPendingItems::changed(const QUuid& itemID, quint64 since) {
    if (!_since.contains(itemID)) {
        _since.insert(itemID, since);
        _order.insert({ since, itemID });
    }
}

void WornPendingItems::done(const QUuid& itemID) {
    auto found = _since.find(itemID);
    if (found != _since.end()) {
        _order.erase({ found.value(), itemID });
        _since.erase(found);
    }
}

QUuid WornPendingItems::oldest() const {
    return _order.empty() ? QUuid() : _order.begin()->second;
}

bool WornBuiltItems::parentOf(const QUuid& itemID, QUuid& parentID) const {
    auto found = _parentOf.constFind(itemID);
    if (found == _parentOf.constEnd()) {
        return false;
    }
    parentID = found.value();
    return true;
}

void WornBuiltItems::build(const QUuid& itemID, const QUuid& parentID) {
    auto found = _parentOf.find(itemID);
    if (found != _parentOf.end()) {
        if (found.value() == parentID) {
            return;
        }
        unlink(itemID, found.value());
        found.value() = parentID;
    } else {
        _parentOf.insert(itemID, parentID);
    }
    _children[parentID].push_back(itemID);
}

void WornBuiltItems::unlink(const QUuid& itemID, const QUuid& parentID) {
    auto children = _children.find(parentID);
    if (children != _children.end()) {
        children.value().removeOne(itemID);
        if (children.value().isEmpty()) {
            _children.erase(children);
        }
    }
}

std::vector<QUuid> WornBuiltItems::remove(const QUuid& itemID) {
    std::vector<QUuid> removed;
    if (!_parentOf.contains(itemID)) {
        return removed;
    }
    removed.push_back(itemID);
    const std::vector<QUuid> below = under(itemID);
    removed.insert(removed.end(), below.begin(), below.end());
    for (const QUuid& id : removed) {
        auto found = _parentOf.find(id);
        if (found != _parentOf.end()) {
            unlink(id, found.value());
            _parentOf.erase(found);
        }
    }
    return removed;
}

namespace {

// level by level below id through the children index; each item once, even if the index held a loop
void walkUnder(const QHash<QUuid, QVector<QUuid>>& children, const QUuid& id, std::vector<QUuid>& found,
               int& levelsUnder) {
    levelsUnder = 0;
    QSet<QUuid> seen { id };
    size_t levelStart = 0;
    auto visit = [&](const QUuid& parentID) {
        auto kids = children.constFind(parentID);
        if (kids == children.constEnd()) {
            return;
        }
        for (const QUuid& child : kids.value()) {
            if (!seen.contains(child)) {
                seen.insert(child);
                found.push_back(child);
            }
        }
    };
    visit(id);
    while (levelStart < found.size()) {
        ++levelsUnder;
        const size_t levelEnd = found.size();
        for (size_t i = levelStart; i < levelEnd; ++i) {
            visit(found[i]);
        }
        levelStart = levelEnd;
    }
}

} // namespace

std::vector<QUuid> WornBuiltItems::under(const QUuid& id) const {
    std::vector<QUuid> found;
    int levelsUnder = 0;
    walkUnder(_children, id, found, levelsUnder);
    return found;
}

AcceptedWornItems WornBuiltItems::accepted() const {
    AcceptedWornItems accepted;
    accepted.parentOf = [this](const QUuid& id, QUuid& parentID) {
        return parentOf(id, parentID);
    };
    accepted.under = [this](const QUuid& id, int& countUnder, int& levelsUnder) {
        std::vector<QUuid> found;
        walkUnder(_children, id, found, levelsUnder);
        countUnder = (int)found.size();
    };
    return accepted;
}

WornFit judgeOtherAvatarsWornChange(const QUuid& wearerID, const QUuid& itemID, const QUuid& newParentID,
                                    const AcceptedWornItems& built, const std::function<bool(const QUuid&)>& isOwnItem,
                                    const WornOutsideParent& outsideParent) {
    // one of the wearer's own items that isn't built is never looked for outside them: it waits
    const WornOutsideParent outside = [&](const QUuid& id, QUuid& parentID) {
        return !isOwnItem(id) && outsideParent && outsideParent(id, parentID);
    };
    WornFit fit = judgeWornChange(wearerID, itemID, newParentID, built, outside);
    if (fit == WornFit::WaitsForParent && !isOwnItem(newParentID)) {
        // another avatar, or an entity that isn't here: the line ends there, as with no parent
        fit = judgeWornChange(wearerID, itemID, QUuid(), built, outside);
    }
    return fit;
}

bool wornLineDue(quint64& lastLineUsecs, quint64 nowUsecs) {
    if (lastLineUsecs != 0 && nowUsecs - lastLineUsecs < WORN_LINE_INTERVAL_USECS) {
        return false;
    }
    lastLineUsecs = nowUsecs;
    return true;
}
