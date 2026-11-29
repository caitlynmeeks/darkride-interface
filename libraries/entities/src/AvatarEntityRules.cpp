//
//  AvatarEntityRules.cpp
//  libraries/entities/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AvatarEntityRules.h"

#include <SharedUtil.h>

namespace avatar_entity_rules {

bool typeMayBeWornByAnother(EntityTypes::EntityType type) {
    switch (type) {
        case EntityTypes::Box:
        case EntityTypes::Sphere:
        case EntityTypes::Shape:
        case EntityTypes::Model:
        case EntityTypes::Text:
        case EntityTypes::Image:
        case EntityTypes::Web:
        case EntityTypes::ParticleEffect:
        case EntityTypes::PolyLine:
        case EntityTypes::Material:
            return true;
        default:
            return false;
    }
}

namespace {

bool isTheWearer(const QUuid& id, const QUuid& wearerID) {
    return id == AVATAR_SELF_ID || (!wearerID.isNull() && id == wearerID);
}

// a Material may sit on its wearer, or on one of the wearer's accepted worn entities that isn't itself a Material
bool materialParentAllowed(const QUuid& parentID, const QUuid& wearerID, const AcceptedWornType& acceptedWornType) {
    if (parentID.isNull()) {
        return false;
    }
    if (isTheWearer(parentID, wearerID)) {
        return true;
    }
    if (!acceptedWornType) {
        return false;
    }
    const EntityTypes::EntityType parentType = acceptedWornType(parentID);
    return parentType != EntityTypes::Material && typeMayBeWornByAnother(parentType);
}

}

Refusal refusalFor(EntityTypes::EntityType type, const QUuid& parentID, const QUuid& wearerID,
                   const AcceptedWornType& acceptedWornType) {
    if (!typeMayBeWornByAnother(type)) {
        return Refusal::Type;
    }
    if (type == EntityTypes::Material && !materialParentAllowed(parentID, wearerID, acceptedWornType)) {
        return Refusal::MaterialParent;
    }
    return Refusal::None;
}

QString refusalText(Refusal refusal, EntityTypes::EntityType type) {
    switch (refusal) {
        case Refusal::None:
            return QString();
        case Refusal::Type:
            return EntityTypes::getEntityTypeName(type);  // "Unknown" for a number that names no type
        case Refusal::MaterialParent:
            return "a material whose parent isn't its wearer";
    }
    return QString();
}

}
