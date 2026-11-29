//
//  AvatarEntityRules.h
//  libraries/entities/src
//
//  Which entities another person's avatar may wear: the avatar mixer passes on, and an app adds to its tree, only an
//  entity whose type is on this allow-list (a type not on it, one added later included, is refused until it is added
//  here), and a Material only when its parent is its wearer, or one of the wearer's own worn entities that was already
//  passed on (the mixer) or accepted (the app). The mixer and the app use these same rules.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_AvatarEntityRules_h
#define hifi_AvatarEntityRules_h

#include <functional>

#include <QtCore/QString>
#include <QtCore/QUuid>

#include "EntityTypes.h"

namespace avatar_entity_rules {

// Whether another person's avatar may wear an entity of this type at all.
bool typeMayBeWornByAnother(EntityTypes::EntityType type);

// The type of one of the wearer's own worn entities by its id, counting only one the wearer wears now that was already
// passed on (the mixer) or accepted (the app); EntityTypes::Unknown for any other id. A worn entity that is only listed
// in the wearer's data, refused or not judged yet, is Unknown.
using AcceptedWornType = std::function<EntityTypes::EntityType(const QUuid& id)>;

enum class Refusal {
    None,            // may be worn
    Type,            // its type isn't on the list
    MaterialParent   // a Material whose parent isn't its wearer or one of the wearer's accepted worn entities
};

// Why another person's worn entity is refused, or Refusal::None. parentID as the wearer sent it (AVATAR_SELF_ID means
// the wearer) or as the app maps it (the wearer's id). Judged again on every change: the parent can change.
Refusal refusalFor(EntityTypes::EntityType type, const QUuid& parentID, const QUuid& wearerID,
                   const AcceptedWornType& acceptedWornType);

inline bool mayBeWornByAnother(EntityTypes::EntityType type, const QUuid& parentID, const QUuid& wearerID,
                               const AcceptedWornType& acceptedWornType) {
    return refusalFor(type, parentID, wearerID, acceptedWornType) == Refusal::None;
}

// The refusal in a few words for the log: the type's name, or the material rule. Empty for Refusal::None.
QString refusalText(Refusal refusal, EntityTypes::EntityType type);

}

#endif // hifi_AvatarEntityRules_h
