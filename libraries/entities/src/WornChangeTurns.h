//
//  WornChangeTurns.h
//  libraries/entities/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  How an app takes other avatars' worn-item changes, a few each frame. Wearers with changes waiting stand in one line
//  and take turns: each turn takes one change of the wearer at the front, which then goes to the back if it has more. A
//  pass (one frame) takes turns until the items they touched reach the budget; the first change of a pass is always
//  taken, so every pass moves on, and a change that needs more room than the pass has left waits at the front for the
//  next pass. With H wearers ahead in the line, a wearer's change is taken within H + 1 passes, whatever they send.
//  Within one wearer, changes go oldest first: a newer version of an item keeps the item's place (only its latest bytes
//  are taken, nothing queues up behind them).
//

#ifndef hifi_WornChangeTurns_h
#define hifi_WornChangeTurns_h

#include <deque>
#include <functional>
#include <set>
#include <utility>
#include <vector>

#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QUuid>
#include <QtCore/QVector>

#include "WornChainDepth.h"

// the most worn items one pass touches, over all wearers: each change taken counts its item and the built items under it
const int MAX_WORN_ITEMS_TOUCHED_PER_PASS = 4;

enum class WornTurn {
    Took,           // a change was taken; touched says how many items it touched (at least 1)
    NothingToTake,  // the wearer has no change it can take now: it leaves the line
    NeedsMoreRoom   // its next change touches more items than the pass has room for: it waits at the front
};

// the line of wearers
class WornChangeTurns {
public:
    // the wearer has changes waiting: it joins the back of the line, unless it stands in it already
    void wants(const QUuid& wearerID);
    // the wearer has gone
    void forget(const QUuid& wearerID);
    void clear();
    bool isWaiting(const QUuid& wearerID) const { return _inLine.contains(wearerID); }
    bool isEmpty() const { return _line.empty(); }
    int size() const { return (int)_line.size(); }
    // the wearers in line, front first
    const std::deque<QUuid>& waiting() const { return _line; }

    // One pass. takeOne(wearer, room, touched, more) takes that wearer's next change when it touches no more than room
    // items (room is unlimited for the first change of the pass), sets touched to the items it touched and more when the
    // wearer has other changes waiting. Answers the items touched in all. An empty line calls nothing.
    using TakeOne = std::function<WornTurn(const QUuid& wearerID, int room, int& touched, bool& more)>;
    int pass(const TakeOne& takeOne, int budget = MAX_WORN_ITEMS_TOUCHED_PER_PASS);

private:
    std::deque<QUuid> _line;
    QSet<QUuid> _inLine;
};

// one wearer's items with a change waiting, oldest first
class WornPendingItems {
public:
    // the item has a new version, seen in pass `since`: it waits from then, or keeps the place it has
    void changed(const QUuid& itemID, quint64 since);
    // the item's change was taken (built, not built, or the item is gone)
    void done(const QUuid& itemID);
    bool isPending(const QUuid& itemID) const { return _since.contains(itemID); }
    bool isEmpty() const { return _since.isEmpty(); }
    int size() const { return _since.size(); }
    // the item waiting longest (ties: the lower id), or a null id when none waits
    QUuid oldest() const;

private:
    QHash<QUuid, quint64> _since;
    std::set<std::pair<quint64, QUuid>> _order;
};

// one wearer's items an app has built, each with the parent its data names, and each parent's built items; kept as items
// are built, moved and removed, so the lookups the rule asks for are always up to date and nothing is rebuilt per change
class WornBuiltItems {
public:
    bool contains(const QUuid& itemID) const { return _parentOf.contains(itemID); }
    bool parentOf(const QUuid& itemID, QUuid& parentID) const;
    int size() const { return _parentOf.size(); }
    // built now, with this parent (a new item, or one that moved)
    void build(const QUuid& itemID, const QUuid& parentID);
    // the item and every built item under it are no longer built: answers them, the item first (none if it wasn't built)
    std::vector<QUuid> remove(const QUuid& itemID);
    // the built items under an id, built or not (the ones naming it as their parent, and every level below them), each
    // once, nearest first
    std::vector<QUuid> under(const QUuid& id) const;
    // the rule's lookups over these items (WornChainDepth.h); they read this object when asked, so it must outlive them
    AcceptedWornItems accepted() const;

private:
    void unlink(const QUuid& itemID, const QUuid& parentID);
    QHash<QUuid, QUuid> _parentOf;
    QHash<QUuid, QVector<QUuid>> _children;
};

// How an app showing a wearer judges one of its worn-item changes against the items it built. As judgeWornChange, with
// one difference: a new parent that is neither one of the wearer's own items nor found by outsideParent (another
// avatar, or an entity that isn't here) ends the line, as no parent does. A parent that is one of the wearer's own items
// not built yet waits for it. isOwnItem says whether an id is one of the wearer's items (built or not); outsideParent is
// asked only for ids that aren't.
WornFit judgeOtherAvatarsWornChange(const QUuid& wearerID, const QUuid& itemID, const QUuid& newParentID,
                                    const AcceptedWornItems& built, const std::function<bool(const QUuid&)>& isOwnItem,
                                    const WornOutsideParent& outsideParent);

// at most one line a minute: true when one may be written now (and then counts it as written)
const quint64 WORN_LINE_INTERVAL_USECS = 60ULL * 1000ULL * 1000ULL;
bool wornLineDue(quint64& lastLineUsecs, quint64 nowUsecs);

#endif // hifi_WornChangeTurns_h
