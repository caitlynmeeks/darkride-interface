//
//  OtherAvatarWornItems.cpp
//  interface/src/avatar
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "OtherAvatarWornItems.h"

#include <vector>

#include <AvatarEntityRules.h>
#include <AvatarLogging.h>
#include <EntityContentAddresses.h>
#include <EntityItemID.h>
#include <EntityItemProperties.h>
#include <EntityTree.h>
#include <EntityTreeRenderer.h>
#include <EntityTypes.h>
#include <PerfStat.h>
#include <SharedUtil.h>

#include "OtherAvatar.h"
#include "WornItemNumbers.h"

OtherAvatarWornItems& OtherAvatarWornItems::get() {
    static OtherAvatarWornItems wornItems;
    return wornItems;
}

namespace {

enum class WornRules {
    Wears,           // the worn-item rules allow it: the stacking rule judges it next
    WaitsForParent,  // its parent isn't one it may sit on now: it waits for that parent to be built as one of the
                     // wearer's items, and is judged again then
    Refused          // not built, and not read again until the item changes
};

// How the worn-item rules (AvatarEntityRules.h) judge this version of another person's worn item. properties as read,
// with AVATAR_SELF_ID made the wearer's id; built: the wearer's items built here. why: a few words for the log, for any
// answer but Wears. Under the tree's lock.
WornRules judgeByWornRules(const QUuid& wearerID, const QUuid& itemID, const EntityItemProperties& properties,
                           const WornBuiltItems& built, const EntityTreePointer& tree, QString& why) {
    using namespace avatar_entity_rules;
    const EntityTypes::EntityType type = properties.getType();
    const QUuid parentID = properties.getParentID();

    // its parent: the wearer, no parent (not for a Material), or one of the wearer's items built here
    const AcceptedWornType builtType = [&](const QUuid& id) {
        if (!built.contains(id)) {
            return EntityTypes::Unknown;
        }
        const EntityItemPointer parent = tree->findEntityByEntityItemID(EntityItemID(id));
        return parent && parent->isAvatarEntityOf(wearerID) ? parent->getType() : EntityTypes::Unknown;
    };
    Refusal refusal = refusalFor(type, parentID, wearerID, builtType);
    if (refusal == Refusal::Parent || refusal == Refusal::MaterialParent) {
        why = refusalText(refusal, type);
        // a parent that may yet be built as one of the wearer's items (one not here yet, or not built yet) is waited
        // for; no parent never is
        return parentID.isNull() ? WornRules::Refused : WornRules::WaitsForParent;
    }

    // nor may it play a part physics runs on this computer (a vehicle, a moving frame, a track car): a stand-in with a
    // new id and no parent tells, made only when the version could play one, and never added to the tree
    if (refusal == Refusal::None && mayHavePhysicsRole(properties)) {
        EntityItemProperties standInProperties = properties;
        standInProperties.setParentID(QUuid());
        const EntityItemPointer standIn =
            EntityTypes::constructBaseEntityItem(type, EntityItemID(QUuid::createUuid()), standInProperties);
        if (!standIn || hasPhysicsRole(*standIn)) {
            refusal = Refusal::PhysicsRole;
        }
    }
    if (refusal != Refusal::None) {
        why = refusalText(refusal, type);
        return WornRules::Refused;
    }

    // an app changes a worn item's type under its id only within the shape types, whose type follows their shape;
    // for any other type it takes the item off and wears a new one
    const EntityItemPointer entity = tree->findEntityByEntityItemID(EntityItemID(itemID));
    if (entity && entity->isAvatarEntityOf(wearerID) && !typeChangeAllowed(entity->getType(), type)) {
        why = QStringLiteral("its type changed");
        return WornRules::Refused;
    }
    return WornRules::Wears;
}

}

void OtherAvatarWornItems::intake(OtherAvatar& avatar) {
    const QUuid avatarID = avatar.getID();
    Wearer& wearer = _wearers[avatarID];
    if (wearer.avatar != &avatar) {
        // a new avatar under this session id (the same person, back after a lost avatar mixer): nothing of before holds
        _turns.forget(avatarID);
        wearer = Wearer();
        wearer.avatar = &avatar;
    }

    PackedAvatarEntityMap packed;
    avatar._avatarEntitiesLock.withReadLock([&] {
        packed = avatar._packedAvatarEntityData;
    });
    for (auto itr = packed.constBegin(); itr != packed.constEnd(); ++itr) {
        const QUuid& itemID = itr.key();
        const uint32_t hash = qHash(itr.value());
        auto state = avatar._avatarEntityDataHashes.constFind(itemID);
        if (state != avatar._avatarEntityDataHashes.constEnd() && state.value().success && state.value().hash == hash) {
            continue;  // this version is built (or left as it is): nothing to take
        }
        Item& item = wearer.items[itemID];
        if (item.seen && item.seenHash == hash) {
            continue;  // this version waits already, or was taken and not built
        }
        unhold(wearer, itemID, item);
        item.seen = true;
        item.seenHash = hash;
        item.since = _passes;
        wearer.pending.changed(itemID, item.since);
    }

    // taken away: each goes in its turn, with the built items under it
    const AvatarEntityIDs removed = avatar.getAndClearRecentlyRemovedIDs();
    for (const QUuid& itemID : removed) {
        if (packed.contains(itemID)) {
            continue;
        }
        auto item = wearer.items.find(itemID);
        if (item != wearer.items.end()) {
            unhold(wearer, itemID, item.value());
            item.value().seen = false;
        } else if (!avatar._avatarEntityDataHashes.contains(itemID)) {
            continue;  // never seen here
        }
        wearer.pending.changed(itemID, _passes);
    }

    if (packed.size() != avatar._avatarEntityForRecording.size()) {
        avatar.createRecordingIDs();
    }
    if (!wearer.pending.isEmpty()) {
        _turns.wants(avatarID);
    }
}

void OtherAvatarWornItems::pass(const std::function<std::shared_ptr<AvatarData>(const QUuid&)>& avatarOf) {
    if (_turns.isEmpty()) {
        return;
    }
    auto treeRenderer = DependencyManager::get<EntityTreeRenderer>();
    EntityTreePointer tree = treeRenderer ? treeRenderer->getTree() : nullptr;
    if (!tree) {
        return;
    }
    PerformanceTimer perfTimer("wornItems");
    ++_passes;
    // the avatars in line, looked up before the tree's lock is taken (the avatar hash has its own lock)
    QHash<QUuid, std::shared_ptr<OtherAvatar>> avatars;
    for (const QUuid& avatarID : _turns.waiting()) {
        auto wearer = _wearers.constFind(avatarID);
        const std::shared_ptr<AvatarData> found = avatarOf(avatarID);
        if (wearer != _wearers.constEnd() && found &&
            found.get() == static_cast<const AvatarData*>(wearer.value().avatar)) {
            avatars.insert(avatarID, std::static_pointer_cast<OtherAvatar>(found));
        }
    }
    tree->withWriteLock([&] {
        _turns.pass([&](const QUuid& avatarID, int room, int& touched, bool& more) {
            auto wearer = _wearers.find(avatarID);
            auto avatar = avatars.constFind(avatarID);
            if (wearer == _wearers.end() || avatar == avatars.constEnd()) {
                return WornTurn::NothingToTake;  // gone, or not the avatar this state was kept for
            }
            const WornTurn turn = takeTurn(*avatar.value(), wearer.value(), tree, room, touched);
            more = !wearer.value().pending.isEmpty();
            return turn;
        });
    });
}

void OtherAvatarWornItems::forget(const QUuid& avatarID) {
    _turns.forget(avatarID);
    _wearers.remove(avatarID);
}

void OtherAvatarWornItems::forgetAll() {
    _turns.clear();
    _wearers.clear();
}

WornTurn OtherAvatarWornItems::takeTurn(OtherAvatar& avatar, Wearer& wearer, const EntityTreePointer& tree, int room,
                                        int& touched) {
    const QUuid itemID = wearer.pending.oldest();
    if (itemID.isNull()) {
        return WornTurn::NothingToTake;
    }
    // a change touches the item and the built items under it (they move, change or go with it)
    const bool isBuilt = wearer.built.contains(itemID);
    const int cost = 1 + (isBuilt ? (int)wearer.built.under(itemID).size() : 0);
    if (cost > room) {
        return WornTurn::NeedsMoreRoom;
    }
    touched = cost;
    wearer.pending.done(itemID);

    // its latest bytes
    QByteArray data;
    bool present = false;
    avatar._avatarEntitiesLock.withReadLock([&] {
        auto found = avatar._packedAvatarEntityData.constFind(itemID);
        if (found != avatar._packedAvatarEntityData.constEnd()) {
            present = true;
            data = found.value();
        }
    });

    if (!present) {
        // taken away: it leaves the tree with the built items under it, which wait for it again
        removeBuilt(avatar, wearer, tree, itemID);
        auto item = wearer.items.find(itemID);
        if (item != wearer.items.end()) {
            unhold(wearer, itemID, item.value());
            wearer.items.erase(item);
        }
        return WornTurn::Took;
    }

    Item& item = wearer.items[itemID];
    const uint32_t hash = qHash(data);
    auto state = avatar._avatarEntityDataHashes.constFind(itemID);
    if (state != avatar._avatarEntityDataHashes.constEnd() && state.value().success && state.value().hash == hash) {
        item.seen = false;  // back to the version that is built: the built version's hash says what comes next
        return WornTurn::Took;
    }
    // the version this turn reads: taken, whatever comes of it, so the same bytes aren't taken again
    item.seen = true;
    item.seenHash = hash;

    // sanity check data
    QUuid id;
    EntityTypes::EntityType type;
    EntityTypes::extractEntityTypeAndID((unsigned char*)(data.data()), data.size(), type, id);
    if (id != itemID || !EntityTypes::typeIsValid(type)) {
        return WornTurn::Took;  // corrupt: nothing built; its next version is read again
    }

    EntityItemProperties properties;
    int32_t bytesLeftToRead = data.size();
    unsigned char* dataAt = (unsigned char*)(data.data());
    // FIXME: This function will cause unintented changes in SpaillyNestable
    // E.g overriding the ID index of an exisiting entity to temporary entity
    // in the following map QHash<QUuid, SpatiallyNestableWeakPointer> _children;
    // Andrew Meadows will address this issue
    if (!properties.constructFromBuffer(dataAt, bytesLeftToRead)) {
        return WornTurn::Took;  // properties are corrupt
    }
    // another avatar's item is built only with every number in it finite (the entity server's rule for an edit,
    // tested on the read item's own fields: WornItemNumbers.h)
    if (!wornItemNumbersFinite(properties)) {
        return WornTurn::Took;  // a number that isn't finite: this version isn't built, the item keeps the one it has
    }
    if (properties.getParentID() == AVATAR_SELF_ID) {
        properties.setParentID(avatar.getID());
    }
    const QUuid parentID = properties.getParentID();
    item.parentID = parentID;

    // another person's avatar wears only what the worn-item rules allow, judged on every version: one it may not wear
    // isn't built, an earlier version built under its id is removed with the built items under it (they wait for it),
    // and this version isn't read again until the item changes, or (one whose parent it may not sit on now) until that
    // parent is built as one of the wearer's items
    QString why;
    const WornRules rules = judgeByWornRules(avatar.getID(), itemID, properties, wearer.built, tree, why);
    if (rules != WornRules::Wears) {
        if (isBuilt) {
            removeBuilt(avatar, wearer, tree, itemID);
        }
        if (rules == WornRules::WaitsForParent) {
            hold(wearer, itemID, item, Held::Waits);
        }
        // waiting for one of the wearer's items that isn't built yet is no refusal: it is built with that item
        const bool waitsForOwnItem = rules == WornRules::WaitsForParent && !wearer.built.contains(parentID) &&
                                     wearer.items.contains(parentID);
        if (!waitsForOwnItem && wornLineDue(wearer.lastRefusedLineUsecs, usecTimestampNow())) {
            qCWarning(avatars).noquote() << QString("Worn item %1 of %2 isn't shown: %3.")
                                                 .arg(itemID.toString(), avatar.getID().toString(), why);
        }
        return WornTurn::Took;
    }

    // a new version under the parent it is built on needs no judging; any other change is judged against the built items
    QUuid builtParentID;
    const bool sameParent = isBuilt && wearer.built.parentOf(itemID, builtParentID) && builtParentID == parentID;
    if (!sameParent) {
        const WornFit fit = judgeOtherAvatarsWornChange(
            avatar.getID(), itemID, parentID, wearer.built.accepted(),
            [&wearer](const QUuid& ownID) { return wearer.items.contains(ownID); }, treeOutsideParent(tree));
        if (fit != WornFit::Fits) {
            if (isBuilt) {
                removeBuilt(avatar, wearer, tree, itemID);
            }
            hold(wearer, itemID, item, fit == WornFit::WaitsForParent ? Held::Waits
                                       : fit == WornFit::TooDeep      ? Held::TooDeep
                                                                      : Held::TooMany);
            if (fit != WornFit::WaitsForParent) {
                writeLine(avatar, wearer);
            }
            return WornTurn::Took;
        }
    }

    switch (build(avatar, tree, itemID, hash, properties)) {
        case Built::Built:
            item.seen = false;
            wearer.built.build(itemID, parentID);
            if (!isBuilt) {
                release(wearer, itemID);
            } else if (!sameParent) {
                releaseRefused(wearer);  // it moved: an item too deep or too many may fit now
            }
            break;
        case Built::LeftAsItIs:
            item.seen = false;
            break;
        case Built::Failed:
            break;  // read again at the item's next version
    }
    return WornTurn::Took;
}

OtherAvatarWornItems::Built OtherAvatarWornItems::build(OtherAvatar& avatar, const EntityTreePointer& entityTree,
                                                         const QUuid& entityID, uint32_t newHash,
                                                         EntityItemProperties& properties) {
    properties.setEntityHostType(entity::HostType::AVATAR);
    properties.setOwningAvatarID(avatar.getID());

    // there's no entity-server to tell us we're the simulation owner, so always set the
    // simulationOwner to the owningAvatarID and a high priority.
    properties.setSimulationOwner(avatar.getID(), AVATAR_ENTITY_SIMULATION_PRIORITY);

    // NOTE: if this avatar entity is not attached to us, strip its entity script completely...
    auto attachedScript = properties.getScript();
    if (!avatar.isMyAvatar() && !attachedScript.isEmpty()) {
        QString noScript;
        properties.setScript(noScript);
    }

    auto specifiedHref = properties.getHref();
    if (!avatar.isMyAvatar() && !specifiedHref.isEmpty()) {
        qCDebug(avatars) << "removing entity href from avatar attached entity:" << entityID << "old href:" << specifiedHref;
        QString noHref;
        properties.setHref(noHref);
    }

    // another avatar's entities run no actions on this computer: its own client runs them, and their result
    // arrives in its updates, as with the script above
    if (!avatar.isMyAvatar() && !properties.getActionData().isEmpty()) {
        properties.setActionData(QByteArray());
    }

    // When grabbing avatar entities, they are parented to the joint moving them, then when un-grabbed
    // they go back to the default parent (null uuid).  When un-gripped, others saw the entity disappear.
    // The thinking here is the local position was noticed as changing, but not the parentID (since it is now
    // back to the default), and the entity flew off somewhere.  Marking all changed definitely fixes this,
    // and seems safe (per Seth).
    properties.markAllChanged();

    // when the world isn't local the tree refuses content addresses that name a file on this computer, and
    // the same rule empties them in another visitor's entities before the tree sees them; one warning per
    // entity per property (the tree's), not per blob update
    if (entityTree->refusesContentFromThisComputer()) {
        entityTree->warnRefusedAddresses(EntityItemID(entityID), EntityContentAddresses::clearThisComputer(properties));
    }

    auto stateItr = avatar._avatarEntityDataHashes.find(entityID);
    if (stateItr == avatar._avatarEntityDataHashes.end()) {
        stateItr = avatar._avatarEntityDataHashes.insert(entityID, OtherAvatar::AvatarEntityDataHash(newHash));
    }

    // try to build the entity
    EntityItemPointer entity = entityTree->findEntityByEntityItemID(EntityItemID(entityID));
    if (entity && !entity->isAvatarEntityOf(avatar.getID())) {
        // an entity under this id that isn't one this avatar wears (the world's, this computer's or another
        // avatar's) is left as it is; this data isn't read again until it changes
        stateItr.value().success = true;
        stateItr.value().hash = newHash;
        return Built::LeftAsItIs;
    }
    bool success = true;
    if (entity) {
        QUuid oldParentID = entity->getParentID();

        // Since  has overwrtiiten the back pointer
        // from the parent children map (see comment for function call above),
        // we need to for reset the back pointer in the map correctly by setting the parentID, but
        // since the parentID of the entity has not changed we first need to set it some ither ID,
        // then set the the original ID for the changes to take effect
        // TODO: This is a horrible hack and once properties.constructFromBuffer no longer causes
        // side effects...remove the following three lines

        const QUuid NULL_ID = QUuid("{00000000-0000-0000-0000-000000000005}");
        entity->setParentID(NULL_ID);
        entity->setParentID(oldParentID);

        if (entity->stillHasMyGrab()) {
            // For this case: we want to ignore transform+velocities coming from authoritative OtherAvatar
            // because the MyAvatar is grabbing and we expect the local grab state
            // to have enough information to prevent simulation drift.
            //
            // Clever readers might realize this could cause problems.  For example,
            // if an ignored OtherAvatar were to simultanously grab the object then there would be
            // a noticeable discrepancy between participants in the distributed physics simulation,
            // however the difference would be stable and would not drift.
            properties.clearTransformOrVelocityChanges();
        }
        if (entityTree->updateEntity(entityID, properties)) {
            entity->updateLastEditedFromRemote();
        } else {
            success = false;
        }
        if (oldParentID != entity->getParentID()) {
            if (entity->getParentID() == avatar.getID()) {
                avatar.onAddAttachedAvatarEntity(entityID);
            } else if (oldParentID == avatar.getID()) {
                avatar.onRemoveAttachedAvatarEntity(entityID);
            }
        }
    } else {
        entity = entityTree->addEntity(entityID, properties);
        if (!entity) {
            success = false;
        } else if (entity->getParentID() == avatar.getID()) {
            avatar.onAddAttachedAvatarEntity(entityID);
        }
    }
    stateItr.value().success = success;
    stateItr.value().hash = success ? newHash : 0;
    if (!success) {
        return Built::Failed;
    }
    return entity ? Built::Built : Built::Failed;
}

void OtherAvatarWornItems::removeBuilt(OtherAvatar& avatar, Wearer& wearer, const EntityTreePointer& tree,
                                       const QUuid& itemID) {
    std::vector<QUuid> removed = wearer.built.remove(itemID);
    const bool wasBuilt = !removed.empty();
    if (!wasBuilt) {
        removed.push_back(itemID);  // not built here: still, no entity of this avatar's stays under its id
    }
    std::vector<EntityItemID> ids(removed.begin(), removed.end());
    tree->deleteAvatarEntitiesOf(avatar.getID(), ids);
    for (size_t i = 0; i < removed.size(); ++i) {
        const QUuid& id = removed[i];
        const auto state = avatar._avatarEntityDataHashes.constFind(id);
        const bool hadVersion = state != avatar._avatarEntityDataHashes.constEnd() && state.value().success;
        const uint32_t builtHash = hadVersion ? state.value().hash : 0;
        avatar._avatarEntityDataHashes.remove(id);
        avatar.onRemoveAttachedAvatarEntity(id);
        if (i > 0) {
            // under its parent as built, until that is built again; one with a newer version waiting keeps its turn
            auto item = wearer.items.find(id);
            if (item != wearer.items.end() && !wearer.pending.isPending(id)) {
                item.value().seen = hadVersion;
                item.value().seenHash = builtHash;
                hold(wearer, id, item.value(), Held::Waits);
            }
        }
    }
    if (wasBuilt) {
        releaseRefused(wearer);  // fewer built items: an item too deep or too many may fit now
    }
}

void OtherAvatarWornItems::hold(Wearer& wearer, const QUuid& itemID, Item& item, Held held) {
    unhold(wearer, itemID, item);
    item.held = held;
    if (held == Held::Waits) {
        wearer.waitingOn[item.parentID].push_back(itemID);
    } else if (held != Held::No) {
        wearer.refused.insert(itemID);
    }
}

void OtherAvatarWornItems::unhold(Wearer& wearer, const QUuid& itemID, Item& item) {
    if (item.held == Held::Waits) {
        auto waiting = wearer.waitingOn.find(item.parentID);
        if (waiting != wearer.waitingOn.end()) {
            waiting.value().removeOne(itemID);
            if (waiting.value().isEmpty()) {
                wearer.waitingOn.erase(waiting);
            }
        }
    } else if (item.held != Held::No) {
        wearer.refused.remove(itemID);
    }
    item.held = Held::No;
}

void OtherAvatarWornItems::release(Wearer& wearer, const QUuid& itemID) {
    const QVector<QUuid> waiting = wearer.waitingOn.take(itemID);
    for (const QUuid& id : waiting) {
        auto item = wearer.items.find(id);
        if (item != wearer.items.end()) {
            item.value().held = Held::No;
            wearer.pending.changed(id, item.value().since);
        }
    }
}

void OtherAvatarWornItems::releaseRefused(Wearer& wearer) {
    for (const QUuid& id : wearer.refused) {
        auto item = wearer.items.find(id);
        if (item != wearer.items.end()) {
            item.value().held = Held::No;
            wearer.pending.changed(id, item.value().since);
        }
    }
    wearer.refused.clear();
}

void OtherAvatarWornItems::writeLine(const OtherAvatar& avatar, Wearer& wearer) {
    if (!wornLineDue(wearer.lastLineUsecs, usecTimestampNow())) {
        return;
    }
    int tooDeep = 0;
    int tooMany = 0;
    for (const QUuid& id : wearer.refused) {
        const Held held = wearer.items.value(id).held;
        tooDeep += held == Held::TooDeep;
        tooMany += held == Held::TooMany;
    }
    qCWarning(avatars).noquote() << QString("Worn items not built for %1: %2 past %3 deep, %4 past %5 on one item.")
                                         .arg(avatar.getID().toString())
                                         .arg(tooDeep)
                                         .arg(MAX_WORN_CHAIN_DEPTH)
                                         .arg(tooMany)
                                         .arg(MAX_WORN_ITEMS_UNDER_ONE);
}
