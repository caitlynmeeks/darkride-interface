//
//  EntityReferences.h
//  libraries/entities/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Entity references (Unity calls them object reference fields): entity properties that hold another entity's ID, such
//  as parentID and trackID, and what each may point at. One table: the Inspector's slot filters by it, and copy, paste,
//  duplicate, import and undo remap the references by one rule. A target that can't be found reads as empty; its ID
//  stays stored (this computer can't tell a deleted entity from one it hasn't loaded).
//

#ifndef hifi_EntityReferences_h
#define hifi_EntityReferences_h

#include <functional>
#include <vector>

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QUuid>

#include "EntityPropertyFlags.h"
#include "EntityTypes.h"

class EntityItem;
class EntityItemProperties;

struct EntityReference {
    EntityPropertyList property;
    QString name;                                   // the property's name in scripts and the world's file
    QList<EntityTypes::EntityType> targetTypes;     // what it may point at; empty: any entity
    bool avatarAllowed { false };                   // an avatar may be the target too (parentID)
    // the reference has copy rules of its own outside the copied group (parentID: a paste stays on an outside parent,
    // an import without its parent is placed in the world); remapCopied leaves it to each path
    bool ownCopyRules { false };
    std::function<QUuid(const EntityItemProperties&)> get;
    std::function<void(EntityItemProperties&, const QUuid&)> set;
    std::function<QUuid(const EntityItem&)> getFromEntity;
};

class EntityReferences {
public:
    /// Every entity reference property.
    static const std::vector<EntityReference>& all();
    /// The reference property of this name, or nullptr.
    static const EntityReference* find(const QString& name);
    /// Whether an entity of this type may be the reference's target.
    static bool accepts(const EntityReference& reference, EntityTypes::EntityType targetType);
    /// The names of the types it may point at (empty: any entity), for a slot's filter and a script's question.
    static QStringList targetTypeNames(const EntityReference& reference);

    /// For a copy made with others at once (paste, duplicate, import, undo): each reference in the properties whose
    /// target was copied too now names that target's copy; any other is left as it was (a pasted web panel keeps its
    /// zone). copyOf gives a target's copy, or a null ID when the target isn't in the copied group; it is asked only
    /// for set references, so a mapping made on demand (a target copied later in the same pass) works. References with
    /// copy rules of their own (parentID) are left to the caller.
    static void remapCopied(EntityItemProperties& properties, const std::function<QUuid(const QUuid&)>& copyOf);
    /// The same, with the copied group as a map from each source's ID to its copy's.
    static void remapCopied(EntityItemProperties& properties, const QHash<QUuid, QUuid>& copies);
};

#endif  // hifi_EntityReferences_h
