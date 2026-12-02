//
//  AvatarParentLoop.h
//  libraries/avatars/src
//
//  Whether a parent given to this computer's own avatar would make a parenting loop: the parent is the avatar itself,
//  or its chain of parents leads back to the avatar. Walked by ids only, before anything is set, so a refused parent
//  never reaches the avatar and nothing walks a loop.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_AvatarParentLoop_h
#define hifi_AvatarParentLoop_h

#include <functional>

#include <QtCore/QUuid>
#include <QtCore/QVector>

namespace avatar_parent_loop {

// The most steps walked up from a parent: the same cap as SpatiallyNestable's own loop check (MAX_PARENTING_CHAIN_SIZE),
// past which a walk of the avatar's place would trip it.
const int MAX_PARENT_STEPS = 30;

// The parent id of the thing found here under an id. found is false when nothing here has that id.
using ParentOf = std::function<QUuid(const QUuid& id, bool& found)>;

// Whether giving my avatar this parent would make a parenting loop: the parent is AVATAR_SELF_ID or my avatar's own id,
// or walking up from it by ids meets one of them, or the walk runs past MAX_PARENT_STEPS steps. No parent never makes a
// loop. An id not found here ends the walk with no loop: a seat not loaded yet is kept, as before, and the loop breaker
// ends a loop it closes later.
bool wouldLoop(const QUuid& parentID, const QUuid& myID, const ParentOf& parentOf);

// Whether giving a thing this parent would make a parenting loop, for any thing (an entity): the parent is one of
// `targets` (the thing's own ids), or walking up from it by ids meets one of them, or the walk runs past MAX_PARENT_STEPS
// steps. Unlike wouldLoop, my avatar is no stop: the walk goes on through my avatar's own parent. No parent never makes
// a loop; an id not found here ends the walk with no loop. With no targets, only a walk past MAX_PARENT_STEPS refuses.
bool reachesAny(const QUuid& parentID, const QVector<QUuid>& targets, const ParentOf& parentOf);

}

#endif // hifi_AvatarParentLoop_h
