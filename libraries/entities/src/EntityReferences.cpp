//
//  EntityReferences.cpp
//  libraries/entities/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "EntityReferences.h"

#include "EntityItem.h"
#include "EntityItemProperties.h"

const std::vector<EntityReference>& EntityReferences::all() {
    static const std::vector<EntityReference> references {
        { PROP_PARENT_ID, "parentID", {}, true, true,
          [](const EntityItemProperties& p) { return p.getParentID(); },
          [](EntityItemProperties& p, const QUuid& id) { p.setParentID(id); },
          [](const EntityItem& e) { return e.getParentID(); } },
        { PROP_TRACK_ID, "trackID", { EntityTypes::Track }, false, false,
          [](const EntityItemProperties& p) { return p.getTrackID(); },
          [](EntityItemProperties& p, const QUuid& id) { p.setTrackID(id); },
          [](const EntityItem& e) { return e.getTrackID(); } },
    };
    return references;
}

const EntityReference* EntityReferences::find(const QString& name) {
    for (const EntityReference& reference : all()) {
        if (reference.name == name) {
            return &reference;
        }
    }
    return nullptr;
}

bool EntityReferences::accepts(const EntityReference& reference, EntityTypes::EntityType targetType) {
    if (targetType == EntityTypes::Unknown) {
        return false;
    }
    return reference.targetTypes.isEmpty() || reference.targetTypes.contains(targetType);
}

QStringList EntityReferences::targetTypeNames(const EntityReference& reference) {
    QStringList names;
    for (EntityTypes::EntityType type : reference.targetTypes) {
        names << EntityTypes::getEntityTypeName(type);
    }
    return names;
}

void EntityReferences::remapCopied(EntityItemProperties& properties, const std::function<QUuid(const QUuid&)>& copyOf) {
    for (const EntityReference& reference : all()) {
        if (reference.ownCopyRules) {
            continue;
        }
        const QUuid target = reference.get(properties);
        if (target.isNull()) {
            continue;
        }
        const QUuid copy = copyOf(target);
        if (!copy.isNull()) {
            reference.set(properties, copy);
        }
    }
}

void EntityReferences::remapCopied(EntityItemProperties& properties, const QHash<QUuid, QUuid>& copies) {
    remapCopied(properties, [&copies](const QUuid& target) { return copies.value(target); });
}
