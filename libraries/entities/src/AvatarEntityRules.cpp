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

#include "EntityItem.h"
#include "EntityItemProperties.h"
#include "VehiclePropertyGroup.h"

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

// any other worn entity may sit on its wearer, on no parent (one put down in the world), or on one of the wearer's
// accepted worn entities
bool parentAllowed(const QUuid& parentID, const QUuid& wearerID, const AcceptedWornType& acceptedWornType) {
    if (parentID.isNull() || isTheWearer(parentID, wearerID)) {
        return true;
    }
    return acceptedWornType && typeMayBeWornByAnother(acceptedWornType(parentID));
}

}

Refusal refusalFor(EntityTypes::EntityType type, const QUuid& parentID, const QUuid& wearerID,
                   const AcceptedWornType& acceptedWornType) {
    if (!typeMayBeWornByAnother(type)) {
        return Refusal::Type;
    }
    if (type == EntityTypes::Material) {
        return materialParentAllowed(parentID, wearerID, acceptedWornType) ? Refusal::None : Refusal::MaterialParent;
    }
    return parentAllowed(parentID, wearerID, acceptedWornType) ? Refusal::None : Refusal::Parent;
}

namespace {

// any vehicle type but none counts, a kind added later included
bool namesAVehicleKind(const QString& vehicleType) {
    return !vehicleType.isEmpty() && vehicleType != VehicleType::NONE;
}

}

bool hasPhysicsRole(const EntityItem& entity) {
    return namesAVehicleKind(entity.getVehicleProperties().getType()) || entity.isVehicle() || entity.isWheel()
        || entity.isFrame() || !entity.getTrackID().isNull();
}

bool mayHavePhysicsRole(const EntityItemProperties& properties) {
    // the userData marker is read by EntityItem::setUserData only when the text holds "frame"
    return namesAVehicleKind(properties.getVehicle().getType()) || properties.getFrame()
        || !properties.getTrackID().isNull() || properties.getUserData().contains("frame");
}

bool versionHasPhysicsRole(const EntityItemProperties& properties) {
    if (!mayHavePhysicsRole(properties)) {
        return false;
    }
    EntityItemProperties standInProperties = properties;
    standInProperties.setParentID(QUuid());
    const EntityItemPointer standIn = EntityTypes::constructBaseEntityItem(properties.getType(),
                                                                           EntityItemID(QUuid::createUuid()),
                                                                           standInProperties);
    return !standIn || hasPhysicsRole(*standIn);
}

namespace {

// one kind of entity (ShapeEntityItem), whose type follows its shape
bool isShapeType(EntityTypes::EntityType type) {
    return type == EntityTypes::Box || type == EntityTypes::Sphere || type == EntityTypes::Shape;
}

}

bool typeChangeAllowed(EntityTypes::EntityType builtType, EntityTypes::EntityType versionType) {
    return builtType == versionType || (isShapeType(builtType) && isShapeType(versionType));
}

QString refusalText(Refusal refusal, EntityTypes::EntityType type) {
    switch (refusal) {
        case Refusal::None:
            return QString();
        case Refusal::Type:
            return EntityTypes::getEntityTypeName(type);  // "Unknown" for a number that names no type
        case Refusal::Parent:
            return "a worn entity whose parent isn't its wearer";
        case Refusal::MaterialParent:
            return "a material whose parent isn't its wearer";
        case Refusal::PhysicsRole:
            return "a vehicle, a moving platform or a track car";
    }
    return QString();
}

}
