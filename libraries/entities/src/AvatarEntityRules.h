//
//  AvatarEntityRules.h
//  libraries/entities/src
//
//  Which entities another person's avatar may wear: the avatar mixer passes on, and an app adds to its tree, only an
//  entity whose type is on this allow-list (a type not on it, one added later included, is refused until it is added
//  here), whose parent is its wearer, no parent, or one of the wearer's own worn entities that was already passed on
//  (the mixer) or built (the app), and a Material only on its wearer or on such a worn entity that isn't a Material.
//  The mixer and the app use these same rules, each with its own lookup of the wearer's worn entities: the mixer the
//  ones it passed on, the app the ones it built. Called without a lookup, only the wearer and no parent pass.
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

class EntityItem;
class EntityItemProperties;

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
    Parent,          // its parent isn't its wearer, no parent, or one of the wearer's accepted worn entities
    MaterialParent,  // a Material whose parent isn't its wearer or one of the wearer's accepted worn entities
    PhysicsRole      // it plays a part physics runs on every computer that shows it (hasPhysicsRole)
};

// Why another person's worn entity is refused, or Refusal::None. parentID as the wearer sent it (AVATAR_SELF_ID means
// the wearer) or as the app maps it (the wearer's id). Judged again on every change: the parent can change.
Refusal refusalFor(EntityTypes::EntityType type, const QUuid& parentID, const QUuid& wearerID,
                   const AcceptedWornType& acceptedWornType);

inline bool mayBeWornByAnother(EntityTypes::EntityType type, const QUuid& parentID, const QUuid& wearerID,
                               const AcceptedWornType& acceptedWornType) {
    return refusalFor(type, parentID, wearerID, acceptedWornType) == Refusal::None;
}

// Whether an entity plays a part that physics runs on every computer that shows it: a vehicle of any kind or one of its
// wheels (a vehicle type other than "none"), a moving frame (its frame property or its userData marker), or a car on a
// track. Another person's worn entity may play none of them (Refusal::PhysicsRole). It reads only properties every entity
// has, so the mixer's read of an entity's common properties and the app's own entity give the same answer.
bool hasPhysicsRole(const EntityItem& entity);

// Whether a version could play such a part, read from its properties: true whenever hasPhysicsRole could be, so an app
// builds an entity to ask hasPhysicsRole only then.
bool mayHavePhysicsRole(const EntityItemProperties& properties);

// Whether a version, as an app reads it, plays such a part: hasPhysicsRole asked of a stand-in built from its
// properties (its own type, a new id, no parent; never added to a tree), built only when mayHavePhysicsRole says it
// could. True when no stand-in of its type can be built. "Could" isn't rare: any userData holding the word "frame" (a
// keyframe, an iframe, a picture frame) builds one for each version.
bool versionHasPhysicsRole(const EntityItemProperties& properties);

// Whether a worn entity built as one type may take a version of another type under the same id: the same type, or
// another of the shape types (Box, Sphere and Shape are one kind of entity whose type follows its shape, so a change of
// shape changes its type). Any other change of type under an id is refused: an app takes the entity off and wears a new
// one instead.
bool typeChangeAllowed(EntityTypes::EntityType builtType, EntityTypes::EntityType versionType);

// The refusal in a few words for the log: the type's name, or the rule. Empty for Refusal::None.
QString refusalText(Refusal refusal, EntityTypes::EntityType type);

}

#endif // hifi_AvatarEntityRules_h
