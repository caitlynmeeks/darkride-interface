//
//  EntitySizeCheck.h
//  libraries/entities/src
//
//  Created by servers on 2026-11-07.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#pragma once
#ifndef hifi_EntitySizeCheck_h
#define hifi_EntitySizeCheck_h

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUuid>

#include "EntityItemProperties.h"
#include "EntityTypes.h"

/// A value too big for a world, found before an add or edit is applied anywhere: the property, its size and the most
/// that property can hold in this entity. Empty when every value fits.
struct EntitySizeProblem {
    EntityPropertyList property { PROP_LAST_ITEM };
    QString name;   // as scripts know it ("userData")
    QString label;  // as people read it ("User Data")
    int bytes { 0 };
    int limit { 0 };  // rounded down to a multiple of 10

    bool isEmpty() const { return property == PROP_LAST_ITEM; }
    /// "Too big to save: User Data is 1,532 bytes, and one property can hold at most 1,330. Nothing changed."
    /// `label` replaces this->label (the Inspector's own names for its fields).
    QString sentence(const QString& label = QString()) const;
};

/// The client's check before an add or edit, the same one the entity server makes (EntityItem::propertiesTooBigToStream
/// on a stand-in of the entity's type, with EntityItem::STREAM_HEADER_GROWTH): a value the server would refuse, or the
/// client could not send, is refused before anything changes, so nothing is applied on the builder's own copy either.
namespace EntitySizeCheck {
    /// Whether any changed value of `properties` could be too big: compares each text, byte and vector value's size
    /// against a bound below the least any entity can hold. No allocation and no encoding: most edits stop here.
    bool mayCarryTooBigValue(const EntityItemProperties& properties);

    /// The values mayCarryTooBigValue looks at, as scripts name them ("userData", "animation.url"): every one whose size
    /// the sender chooses (a test holds it to the property definitions, EntitySizeCheckTests).
    QStringList checkedPropertyNames();

    /// The first value of `properties` too big for an entity of `type`; empty when every value fits. Measures only
    /// when mayCarryTooBigValue is true. For an Inspector before it commits; addEntity and editEntity call it too.
    EntitySizeProblem findProblem(EntityTypes::EntityType type, const EntityItemProperties& properties);

    /// Logs the refusal (the entity, the property and its size, never the value; once per entity and property) and
    /// tells EntitySizeNotices. `entityID` is null for an add.
    void reportRefusal(const EntitySizeProblem& problem, const QUuid& entityID, bool isAdd);

    /// Whether a new worn item (an entity the visitor's own avatar carries) of `type` with `properties` fits what an
    /// avatar can carry (AvatarTraits::MAXIMUM_TRAIT_SIZE): a stand-in of the type is packed once, as the sender packs
    /// the item itself. True when no stand-in can be made: the sender's own pack still decides. The item's data is
    /// appended without a list for a next pass, as the sender appends it.
    bool wornItemFits(EntityTypes::EntityType type, const EntityItemProperties& properties);

    /// The same for a change to a worn item: a stand-in holding what `entity` holds now, with `change` applied.
    bool wornItemFitsWith(const EntityItemPointer& entity, const EntityItemProperties& change);

    /// Logs that a worn item wasn't made (`entityID` null) or wasn't changed, and what to do (never a value; once per
    /// item for a change, and no more than once in a few seconds for new items), and tells EntitySizeNotices.
    void reportWornItemRefusal(const QUuid& entityID);

    /// What reportWornItemRefusal tells EntitySizeNotices, for a person to read.
    QString wornItemSentence(bool isAdd);
}

/// Refusals of EntitySizeCheck, for the app's own editor: C++ only, not part of any script API.
class EntitySizeNotices : public QObject {
    Q_OBJECT
public:
    static EntitySizeNotices* instance();

signals:
    /// An add (`entityID` null) or edit refused before it was applied. `byWorldScript` when a world's own script made it
    /// (ScriptCaller::isWorld): no message on screen for those, only the log's warning. For a worn item that would hold
    /// more than an avatar can carry, `property` is empty, `bytes` is 0 and `limit` is the most an avatar carries. For a
    /// parent that would make a parenting loop (EntityScriptingInterface::wouldMakeParentingLoop), `property` is
    /// "parentID", `bytes` and `limit` are 0, and `sentence` is EntityScriptingInterface::parentingLoopSentence.
    void refused(const QUuid& entityID, const QString& property, int bytes, int limit, const QString& sentence,
                 bool byWorldScript);
};

#endif // hifi_EntitySizeCheck_h
