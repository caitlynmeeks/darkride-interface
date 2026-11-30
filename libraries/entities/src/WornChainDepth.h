//
//  WornChainDepth.h
//  libraries/entities/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  How far one avatar's worn items may stack: at most MAX_WORN_CHAIN_DEPTH in one line of parents, and at most
//  MAX_WORN_ITEMS_UNDER_ONE worn items under any one of them, counting every level below it. One rule for the avatar
//  mixer, the wearer's own app and every app that shows the wearer, so all of them keep the same items.
//
//  A change (a new item, or an item with a new parent) is judged against the items already accepted: the ones the mixer
//  passed on, the ones an app built, the ones the wearer's app keeps. An item worn on the avatar itself, on one of its
//  joints or on no parent is 1 deep, and each parent that is another of the same avatar's accepted items adds one. An
//  item that moves takes the accepted items under it along, so their number counts under every new parent and the
//  deepest of them counts for depth. What a caller does with an item that doesn't fit is its own choice (the mixer
//  waits, an app showing the wearer doesn't build it, the wearer's app says why and keeps nothing).
//

#ifndef hifi_WornChainDepth_h
#define hifi_WornChainDepth_h

#include <functional>
#include <memory>

#include <QtCore/QHash>
#include <QtCore/QUuid>

class EntityTree;
using EntityTreePointer = std::shared_ptr<EntityTree>;

// the most worn items in one line of parents
const int MAX_WORN_CHAIN_DEPTH = 4;
// the most worn items under any one worn item, every level below it counted
const int MAX_WORN_ITEMS_UNDER_ONE = 8;

enum class WornFit {
    Fits,
    WaitsForParent,  // its parent is neither the wearer, nor no parent, nor an accepted item (it may not be here yet)
    TooDeep,         // more than MAX_WORN_CHAIN_DEPTH in a line, or a loop of parents
    TooMany          // more than MAX_WORN_ITEMS_UNDER_ONE under one item
};

// the wearer's accepted items, as the caller keeps them
struct AcceptedWornItems {
    // true when id is one of the accepted items, with the parent its data names (as sent: AVATAR_SELF_ID stands for the
    // wearer)
    std::function<bool(const QUuid& id, QUuid& parentID)> parentOf;
    // for any id, accepted or not: how many accepted items are under it (naming it as their parent, and every level
    // below them), and how many levels below it the deepest of them sits (0 and 0 when none)
    std::function<void(const QUuid& id, int& countUnder, int& levelsUnder)> under;
};

// for an id that is neither the wearer nor one of its accepted items: true when it is an entity in this app's tree,
// which counts in the line, with its parent's id in parentID. Only an app showing the wearer passes one, for a mixer
// that doesn't judge parents; without it such a parent waits.
using WornOutsideParent = std::function<bool(const QUuid& id, QUuid& parentID)>;

// whether itemID with newParentID fits beside the accepted items. When both limits are broken the answer is TooDeep.
// accepted.parentOf is asked at most 2 * (maxDepth + 1) times, accepted.under at most maxDepth + 1 times and
// outsideParent at most maxDepth times, whatever the accepted items hold.
WornFit judgeWornChange(const QUuid& wearerID, const QUuid& itemID, const QUuid& newParentID,
                        const AcceptedWornItems& accepted, const WornOutsideParent& outsideParent = nullptr,
                        int maxDepth = MAX_WORN_CHAIN_DEPTH, int maxUnder = MAX_WORN_ITEMS_UNDER_ONE);

// AcceptedWornItems over a map of accepted item id -> parent id. The map is read when asked, not copied: it must
// outlive the answer and not change while the answer is in use.
AcceptedWornItems acceptedWornItemsOf(const QHash<QUuid, QUuid>& parents);

// outsideParent over this app's tree. It takes only the tree's entity-map lock and each entity's own id lock, never the
// tree's own lock, so it may be asked while the caller holds the tree's write lock.
WornOutsideParent treeOutsideParent(const EntityTreePointer& tree);

#endif // hifi_WornChainDepth_h
