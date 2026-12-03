//
//  AvatarMixerClientData.cpp
//  assignment-client/src/avatars
//
//  Created by Stephen Birarda on 2/4/2014.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "AvatarMixerClientData.h"

#include <algorithm>
#include <cstddef>
#include <udt/PacketHeaders.h>

#include <DependencyManager.h>
#include <NodeList.h>
#include <SharedUtil.h>
#include <EntityTree.h>
#include <ZoneEntityItem.h>

#include "AvatarLogging.h"
#include "AvatarMixerChecks.h"
#include "CarriedEntityChecks.h"
#include "WornIdIndex.h"
#include "WornParents.h"
#include "WornWorldIds.h"

#include "AvatarMixerWorker.h"

// AvatarMixerChecks reads the skeleton by these offsets
static_assert(sizeof(AvatarSkeletonTrait::Header) == avatar_mixer_checks::SKELETON_HEADER_SIZE, "skeleton header");
static_assert(offsetof(AvatarSkeletonTrait::Header, numJoints) == avatar_mixer_checks::SKELETON_NUM_JOINTS_AT, "numJoints");
static_assert(offsetof(AvatarSkeletonTrait::Header, stringTableLength) == avatar_mixer_checks::SKELETON_TABLE_LENGTH_AT,
              "stringTableLength");
static_assert(sizeof(AvatarSkeletonTrait::JointData) == avatar_mixer_checks::SKELETON_JOINT_SIZE, "joint record");
static_assert(offsetof(AvatarSkeletonTrait::JointData, stringStart) == avatar_mixer_checks::SKELETON_STRING_START_AT,
              "stringStart");
static_assert(offsetof(AvatarSkeletonTrait::JointData, stringLength) == avatar_mixer_checks::SKELETON_STRING_LENGTH_AT,
              "stringLength");

using carried_entity_checks::ACTIONS_REFUSAL;
using carried_entity_checks::CarriedRefusal;
using carried_entity_checks::KIND_REFUSAL;
using carried_entity_checks::MATERIAL_PARENT_REFUSAL;
using carried_entity_checks::PARENT_REFUSAL;
using carried_entity_checks::TYPE_CHANGE_REFUSAL;
using carried_entity_checks::ROLE_REFUSAL;
using carried_entity_checks::refusalForCarriedEntity;
using worn_id_index::WornIdContests;
using worn_id_index::WornIdIndexEntries;
using worn_parents::WornParents;
using worn_world_ids::WornIdWaits;

// a wearer's wait list holds at most what the mixer lets it wear at once
static_assert(WornParents::MAX_WAITING == avatar_mixer_checks::AVATAR_ENTITY_LIMITS.maxLive,
              "WornParents::MAX_WAITING follows the mixer's live worn-entity limit");

// the reason in the log for a worn entity whose id a world entity has
const char* const WORLD_ID_REFUSAL = "the id of an entity in the world";
// #393: an id another wearer owns (the first wearer whose version of it came, until it deletes it or goes away)
const char* const CONTESTED_REFUSAL = "an id another avatar wears";

namespace {

// how many worn entities with actions or constraints the mixer didn't pass on: one line a minute while any are
carried_entity_checks::RefusalCount refusedForActions;

void countRefusedForActions(const QUuid& sender) {
    const int refused = refusedForActions.add(usecTimestampNow());
    if (refused > 0) {
        qCInfo(avatars) << "Avatar entities:" << refused << "worn entities with actions or constraints not passed on since"
                        << "the last line (the last from" << sender << ")";
    }
}

// how many worn entities of a kind or with a role others aren't given, or materials not on their wearer's avatar, the
// mixer didn't pass on: one line a minute while any are
carried_entity_checks::RefusalCount refusedForKind;

void countRefusedForKind(const QUuid& sender) {
    const int refused = refusedForKind.add(usecTimestampNow());
    if (refused > 0) {
        qCInfo(avatars) << "Avatar entities:" << refused << "worn entities of a kind or with a role others aren't given,"
                        << "or materials not on their wearer's avatar, not passed on since the last line (the last from"
                        << sender << ")";
    }
}

// counts a refusal for the lines above that count it
void countRefusal(const CarriedRefusal& refusal, const QUuid& sender) {
    if (refusal.reason == ACTIONS_REFUSAL) {
        countRefusedForActions(sender);
    } else if (refusal.reason == KIND_REFUSAL || refusal.reason == ROLE_REFUSAL ||
               refusal.reason == MATERIAL_PARENT_REFUSAL || refusal.reason == PARENT_REFUSAL ||
               refusal.reason == TYPE_CHANGE_REFUSAL) {
        countRefusedForKind(sender);
    }
}

}

namespace {

// how many times the mixer set an avatar's own parent to none (avatarParentRefusal): one line a minute while any are;
// counts only
carried_entity_checks::RefusalCount refusedParents;

// why the parents gate refused a version (WornParents::judge said Refuse)
const char* gateRefusal(const WornParents& parents, const QUuid& id, EntityTypes::EntityType type) {
    const EntityTypes::EntityType passed = parents.passedType(id);
    if (passed != EntityTypes::Unknown && !avatar_entity_rules::typeChangeAllowed(passed, type)) {
        return TYPE_CHANGE_REFUSAL;
    }
    return type == EntityTypes::Material ? MATERIAL_PARENT_REFUSAL : PARENT_REFUSAL;
}

// With no wait list for a wearer (there is none until the mixer's shared state is set up, before its workers start), the
// parent rule still holds, closed: only its wearer or no parent (a Material: only its wearer), as the shared rule reads
// it with no lookup of passed worn entities. nullptr when the parent is allowed.
const char* parentRefusalWithoutWaitList(EntityTypes::EntityType type, const QUuid& parent, const QUuid& wearer) {
    switch (avatar_entity_rules::refusalFor(type, parent, wearer, nullptr)) {
        case avatar_entity_rules::Refusal::MaterialParent:
            return MATERIAL_PARENT_REFUSAL;
        case avatar_entity_rules::Refusal::Parent:
            return PARENT_REFUSAL;
        default:
            return nullptr;   // allowed, or refused for its type by refusalForCarriedEntity already
    }
}

void countRefusedParent() {
    const int refused = refusedParents.add(usecTimestampNow());
    if (refused > 0) {
        qCInfo(avatars) << "Avatars:" << refused << "times an avatar's own parent was itself, another avatar, a server or a"
                        << "worn entity, set to none, since the last line";
    }
}

}

AvatarMixerClientData::AvatarMixerClientData(const QUuid& nodeID, Node::LocalID nodeLocalID) : NodeData(nodeID, nodeLocalID) {
    // in case somebody calls getSessionUUID on the AvatarData instance, make sure it has the right ID
    _avatar->setID(nodeID);
}

AvatarMixerClientData::~AvatarMixerClientData() = default;

uint64_t AvatarMixerClientData::getLastOtherAvatarEncodeTime(NLPacket::LocalID otherAvatar) const {
    const auto itr = _lastOtherAvatarEncodeTime.find(otherAvatar);
    if (itr != _lastOtherAvatarEncodeTime.end()) {
        return itr->second;
    }
    return 0;
}

void AvatarMixerClientData::setLastOtherAvatarEncodeTime(NLPacket::LocalID otherAvatar, uint64_t time) {
    auto itr = _lastOtherAvatarEncodeTime.find(otherAvatar);
    if (itr != _lastOtherAvatarEncodeTime.end()) {
        itr->second = time;
    } else {
        _lastOtherAvatarEncodeTime.emplace(std::pair<NLPacket::LocalID, uint64_t>(otherAvatar, time));
    }
}

void AvatarMixerClientData::queuePacket(QSharedPointer<ReceivedMessage> message, SharedNodePointer node) {
    if (!_packetQueue.node) {
        _packetQueue.node = node;
    }
    _packetQueue.push(message);
}

int AvatarMixerClientData::processPackets(const WorkerSharedData& workerSharedData) {
    int packetsProcessed = 0;
    SharedNodePointer node = _packetQueue.node;
    assert(_packetQueue.empty() || node);
    _packetQueue.node.clear();
    if (!_wornIdWaits && workerSharedData.wornWorldIds) {
        _wornIdWaits = std::make_unique<WornIdWaits>(workerSharedData.wornWorldIds, getNodeID());
    }
    if (!_wornIdEntries && workerSharedData.wornIds) {
        _wornIdEntries = std::make_unique<WornIdIndexEntries>(workerSharedData.wornIds);
    }
    if (!_wornParents && workerSharedData.wornParents) {
        _wornParents = std::make_unique<WornParents>(workerSharedData.wornParents, getNodeID());
    }
    if (!_wornIdContests && workerSharedData.wornIds && workerSharedData.wornParents) {
        _wornIdContests = std::make_unique<WornIdContests>(workerSharedData.wornIds, workerSharedData.wornParents,
                                                           getNodeID());
    }

    while (!_packetQueue.empty()) {
        auto& packet = _packetQueue.front();

        packetsProcessed++;

        switch (packet->getType()) {
            case PacketType::AvatarData:
                parseData(*packet, workerSharedData);
                break;
            case PacketType::SetAvatarTraits:
                processSetTraitsMessage(*packet, workerSharedData, *node);
                break;
            case PacketType::BulkAvatarTraitsAck:
                processBulkAvatarTraitsAckMessage(*packet);
                break;
            default:
                Q_UNREACHABLE();
        }
        _packetQueue.pop();
    }
    assert(_packetQueue.empty());

    const quint64 frameNow = usecTimestampNow();
    resolveWornWorldIds(frameNow);
    if (_wornIdContests && _wornIdContests->hasWaiting()) {
        pollWornIdContests(frameNow);
    }

    if (_wornParents) {
        // children due again (taken away by a parent a second ago, a deep chain, the re-send budget) and the age bound,
        // at most once a second while any wait; then the counts line, when one is due
        const quint64 now = usecTimestampNow();
        if (_wornParents->hasWork(now)) {
            const QUuid wearer = getNodeID();
            _wornParents->tick(now,
                [this, now](const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data,
                            EntityTypes::EntityType type, const QUuid& parent) {
                    WornIdWaits::Step step = WornIdWaits::Step::Pass;
                    if (_wornIdWaits) {
                        step = _wornIdWaits->step(id, version, data, now);
                    }
                    if (step == WornIdWaits::Step::InWorld) {
                        refuseWornEntity(id, version, WORLD_ID_REFUSAL, QString(), getNodeID());
                        return worn_parents::Admitted::Refused;
                    }
                    if (step == WornIdWaits::Step::Held) {
                        _wornParents->held(id, version, type, parent);
                        return worn_parents::Admitted::Held;
                    }
                    passOnWornEntity(id, version, data, type, parent);
                    return worn_parents::Admitted::Passed;
                },
                [this, &wearer](const QUuid& id, AvatarTraits::TraitVersion version) {
                    countRefusal({ PARENT_REFUSAL, QString() }, wearer);
                    refuseWornEntity(id, version, PARENT_REFUSAL, QString(), wearer);
                });
        }
        const QString line = _wornParents->shared().lineDue(now);
        if (!line.isEmpty()) {
            qCInfo(avatars) << qPrintable(line);
        }
        // #399: this wearer's changes past the worn limits, at most a line a minute
        const QString limitLine = _wornParents->limitLineDue(now);
        if (!limitLine.isEmpty()) {
            qCInfo(avatars) << qPrintable(limitLine);
        }
        const QString idsLine = _wornParents->shared().contestLineDue(now);
        if (!idsLine.isEmpty()) {
            qCInfo(avatars) << qPrintable(idsLine);
        }
    }

    // a parent judged before an id was passed on as worn is judged again (a quiet app sends nothing new): one atomic
    // read a frame; the parent itself is read only when the index moved on (after the wait list's passes above)
    if (workerSharedData.wornIds && workerSharedData.wornIds->generation() != _parentJudgedGeneration) {
        judgeAvatarParent(workerSharedData);
    }

    return packetsProcessed;
}

namespace {
using std::static_pointer_cast;

// Operator to find if a point is within an avatar-priority (hero) Zone Entity.
struct FindContainingZone {
    glm::vec3 position;
    bool isInPriorityZone { false };
    float priorityZoneVolume { std::numeric_limits<float>::max() };

    static bool operation(const OctreeElementPointer& element, void* extraData) {
        auto findContainingZone = static_cast<FindContainingZone*>(extraData);
        if (element->getAACube().contains(findContainingZone->position)) {
            const EntityTreeElementPointer entityTreeElement = static_pointer_cast<EntityTreeElement>(element);
            entityTreeElement->forEachEntity([&findContainingZone](EntityItemPointer item) {
                if (item->getType() == EntityTypes::Zone && item->contains(findContainingZone->position)) {
                    auto zoneItem = static_pointer_cast<ZoneEntityItem>(item);
                    auto avatarPriorityProperty = zoneItem->getAvatarPriority();
                    float volume = zoneItem->getVolumeEstimate();
                    if (avatarPriorityProperty != COMPONENT_MODE_INHERIT
                        && volume < findContainingZone->priorityZoneVolume) {  // Smaller volume wins
                        findContainingZone->isInPriorityZone = avatarPriorityProperty == COMPONENT_MODE_ENABLED;
                        findContainingZone->priorityZoneVolume = volume;
                    }
                }
            });
            return true;  // Keep recursing
        } else {          // Position isn't within this subspace, so end recursion.
            return false;
        }
    }
};

}  // namespace

int AvatarMixerClientData::parseData(ReceivedMessage& message, const WorkerSharedData& workerSharedData) {
    // pull the sequence number from the data first
    uint16_t sequenceNumber;

    message.readPrimitive(&sequenceNumber);

    if (sequenceNumber < _lastReceivedSequenceNumber && _lastReceivedSequenceNumber != UINT16_MAX) {
        incrementNumOutOfOrderSends();
    }
    _lastReceivedSequenceNumber = sequenceNumber;
    glm::vec3 oldPosition = _avatar->getClientGlobalPosition();
    bool oldHasPriority = _avatar->getHasPriority();

    // compute the offset to the data payload
    if (!_avatar->parseDataFromBuffer(message.readWithoutCopy(message.getBytesLeftToRead()))) {
        return false;
    }

    // Regardless of what the client says, restore the priority as we know it without triggering any update.
    _avatar->setHasPriorityWithoutTimestampReset(oldHasPriority);

    // the avatar's own parent, as it stands after this packet (it may have come in an earlier one: an app sends it only
    // when it changes). A packet cut short is read up to where it ends, so its parent is judged here too.
    judgeAvatarParent(workerSharedData);

    auto newPosition = _avatar->getClientGlobalPosition();
    if (newPosition != oldPosition || _avatar->getNeedsHeroCheck()) {
        EntityTree& entityTree = *workerSharedData.entityTree;
        FindContainingZone findContainingZone{ newPosition };
        entityTree.recurseTreeWithOperation(&FindContainingZone::operation, &findContainingZone);
        bool currentlyHasPriority = findContainingZone.isInPriorityZone;
        if (currentlyHasPriority != _avatar->getHasPriority()) {
            _avatar->setHasPriority(currentlyHasPriority);
        }
        _avatar->setNeedsHeroCheck(false);
    }

    return true;
}

void AvatarMixerClientData::judgeAvatarParent(const WorkerSharedData& workerSharedData) {
    // never itself, another avatar or a worn entity; asked only while it isn't none (a rider on a seat: one lookup of
    // each kind). The generation is read first: an id added during the lookups is judged at the next frame.
    const auto& wornIds = workerSharedData.wornIds;
    _parentJudgedGeneration = wornIds ? wornIds->generation() : 0;
    const QUuid parentID = _avatar->getParentID();
    if (parentID.isNull()) {
        return;
    }
    const QString refusal = avatar_mixer_checks::avatarParentRefusal(parentID,
        [](const QUuid& id) { return !DependencyManager::get<NodeList>()->nodeWithUUID(id).isNull(); },
        [&wornIds](const QUuid& id) { return wornIds && wornIds->contains(id); });
    if (!refusal.isEmpty()) {
        _avatar->clearParent();
        countRefusedParent();
    }
}

void AvatarMixerClientData::processSetTraitsMessage(ReceivedMessage& message,
                                                    const WorkerSharedData& workerSharedData,
                                                    Node& sendingNode) {
    // Trying to read more bytes than available, bail
    if (message.getBytesLeftToRead() < qint64(sizeof(AvatarTraits::TraitVersion))) {
        logRefusedData("a traits packet", "no version", sendingNode.getUUID());
        return;
    }

    // pull the trait version from the message
    AvatarTraits::TraitVersion packetTraitVersion;
    message.readPrimitive(&packetTraitVersion);

    bool anyTraitsChanged = false;

    while (message.getBytesLeftToRead() > 0) {
        // for each trait in the packet, apply it if the trait version is newer than what we have

        // Trying to read more bytes than available, bail
        if (message.getBytesLeftToRead() < qint64(sizeof(AvatarTraits::TraitType))) {
            logRefusedData("a traits packet", "a trait cut short", sendingNode.getUUID());
            return;
        }

        AvatarTraits::TraitType traitType;
        message.readPrimitive(&traitType);

        if (AvatarTraits::isSimpleTrait(traitType)) {
            // Trying to read more bytes than available, bail
            if (message.getBytesLeftToRead() < qint64(sizeof(AvatarTraits::TraitWireSize))) {
                logRefusedData("a traits packet", "a trait cut short", sendingNode.getUUID());
                return;
            }

            AvatarTraits::TraitWireSize traitSize;
            message.readPrimitive(&traitSize);

            // a simple trait has no deleted form (DELETED_TRAIT_SIZE is for instances)
            if (traitSize < 0 || traitSize > message.getBytesLeftToRead()) {
                logRefusedData("a traits packet", QString("a trait of size %1").arg(traitSize), sendingNode.getUUID());
                break;
            }

            if (packetTraitVersion > _lastReceivedTraitVersions[traitType]) {
                QByteArray traitData = message.read(traitSize);
                const QString refusal = traitType == AvatarTraits::SkeletonData
                    ? avatar_mixer_checks::skeletonRefusal(traitData) : QString();
                if (!refusal.isEmpty()) {
                    // dropped: nothing is unpacked or passed on, and the version stays, so a good one still applies
                    logRefusedData("a skeleton", refusal, sendingNode.getUUID());
                    continue;
                }
                _avatar->processTrait(traitType, traitData);
                _lastReceivedTraitVersions[traitType] = packetTraitVersion;
                anyTraitsChanged = true;
            } else {
                message.seek(message.getPosition() + traitSize);
            }
        } else {
            // Trying to read more bytes than available, bail
            if (message.getBytesLeftToRead() < qint64(NUM_BYTES_RFC4122_UUID + sizeof(AvatarTraits::TraitWireSize))) {
                logRefusedData("a traits packet", "a trait cut short", sendingNode.getUUID());
                return;
            }

            AvatarTraits::TraitInstanceID instanceID = QUuid::fromRfc4122(message.readWithoutCopy(NUM_BYTES_RFC4122_UUID));

            AvatarTraits::TraitWireSize traitSize;
            message.readPrimitive(&traitSize);

            if (traitSize < -1 || traitSize > message.getBytesLeftToRead()) {
                logRefusedData("a traits packet", QString("an instance of size %1").arg(traitSize), sendingNode.getUUID());
                break;
            }

            if (traitType == AvatarTraits::AvatarEntity || traitType == AvatarTraits::Grab ||
                traitType == AvatarTraits::AvatarMenuParameters) {
                // a new id is taken within the limits for its kind and the rate (security #52)
                auto& instances = _lastReceivedTraitVersions.getInstanceIDValuePairs(traitType);
                auto listed = std::find_if(instances.begin(), instances.end(),
                                           [&instanceID](const auto& pair) { return pair.id == instanceID; });
                if (listed == instances.end()) {
                    const auto& limits = traitType == AvatarTraits::AvatarEntity ? avatar_mixer_checks::AVATAR_ENTITY_LIMITS
                        : traitType == AvatarTraits::Grab ? avatar_mixer_checks::GRAB_LIMITS
                        : avatar_mixer_checks::MENU_PARAMETERS_LIMITS;
                    const int live = (int)std::count_if(instances.begin(), instances.end(),
                                                        [](const auto& pair) { return pair.value > 0; });
                    QString refusal = avatar_mixer_checks::newInstanceRefusal(live, (int)instances.size(),
                        traitSize == AvatarTraits::DELETED_TRAIT_SIZE, limits);
                    if (refusal.isEmpty() && !_newInstanceRate.take(usecTimestampNow())) {
                        refusal = QString("new ids faster than %1 a second").arg(avatar_mixer_checks::NewInstanceRate::PER_SECOND);
                    }
                    if (!refusal.isEmpty()) {
                        // not listed, not passed on; the app's next version of it is judged again
                        logRefusedData(traitType == AvatarTraits::AvatarEntity ? "an avatar entity"
                                       : traitType == AvatarTraits::Grab ? "a grab" : "menu parameters",
                                       refusal, sendingNode.getUUID());
                        message.seek(message.getPosition() + std::max<qint64>(traitSize, 0));
                        continue;
                    }
                }
                auto& instanceVersionRef = listed != instances.end()
                    ? listed->value : _lastReceivedTraitVersions.getInstanceValueRef(traitType, instanceID);

                if (packetTraitVersion > instanceVersionRef) {
                    if (traitSize == AvatarTraits::DELETED_TRAIT_SIZE) {
                        _refusedCarriedEntities.erase(instanceID);
                        dropWornIdWaits(instanceID);
                        if (traitType == AvatarTraits::AvatarEntity && _wornIdEntries) {
                            _wornIdEntries->gone(instanceID);
                        }
                        if (traitType == AvatarTraits::AvatarEntity && _wornIdContests) {
                            // its claim is let go (handed to one waiter), or its wait for another wearer's id ends
                            _wornIdContests->deleted(instanceID);
                        }
                        if (traitType == AvatarTraits::AvatarEntity && _wornParents) {
                            // what was passed on under it is taken away with it, and waits for it again
                            _wornParents->deleted(instanceID, usecTimestampNow(),
                                [this](const QUuid& child, AvatarTraits::TraitVersion version) {
                                    takeAwayOnly(child, version);
                                },
                                [this](const QUuid& child) {
                                    return _avatar->packTraitInstance(AvatarTraits::AvatarEntity, child);
                                });
                        }
                        _avatar->processDeletedTraitInstance(traitType, instanceID);
                        // Mixer doesn't need deleted IDs.
                        _avatar->getAndClearRecentlyRemovedIDs();

                        // to track a deleted instance but keep version information
                        // the avatar mixer uses the negative value of the sent version
                        instanceVersionRef = -packetTraitVersion;
                    } else {
                        QByteArray traitData = message.read(traitSize);
                        if (traitType == AvatarTraits::AvatarEntity && _wornIdContests &&
                            !_wornIdContests->owns(instanceID)) {
                            // (an owned id's version, e.g. a script's every frame, costs this one lookup and nothing else)
                            // #393: an id belongs to the first wearer whose version of it came; another wearer's
                            // version under it is passed on to nobody: it waits for the id, or is refused (and, sent
                            // to nobody, it adds nothing to the wearer's re-send budget: no noteUpload)
                            const WornIdContests::Arrival arrival = _wornIdContests->arrive(instanceID,
                                packetTraitVersion, traitData, sendingNode.getPublicSocket().getAddress(),
                                usecTimestampNow());
                            if (arrival != WornIdContests::Arrival::Mine) {
                                dropWornIdWaits(instanceID);
                                if (arrival == WornIdContests::Arrival::Refused) {
                                    const CarriedRefusal contested { CONTESTED_REFUSAL, QString() };
                                    countRefusal(contested, sendingNode.getUUID());
                                    refuseWornEntity(instanceID, packetTraitVersion, contested.reason, contested.value,
                                                     sendingNode.getUUID());
                                } else {
                                    if (_wornParents) {
                                        _wornParents->dropWaiting(instanceID);
                                        _wornParents->dropHeld(instanceID);
                                    }
                                    takeAwayWornEntity(instanceID, packetTraitVersion);
                                }
                                anyTraitsChanged = true;
                                continue;
                            }
                        }
                        CarriedRefusal refusal;
                        if (traitType == AvatarTraits::AvatarEntity) {
                            refusal = refusalForCarriedEntity(traitData, sendingNode.getUUID());
                            if (_wornParents) {
                                const quint64 now = usecTimestampNow();
                                _wornParents->noteUpload(traitData.size(), now);
                                // a newer version is judged as a new one: an older one waiting or held goes
                                _wornParents->dropWaiting(instanceID);
                                _wornParents->dropHeld(instanceID);
                                if (refusal.reason.isEmpty()) {
                                    // the arrival gate: its parent is its wearer, none, or one of the wearer's passed
                                    // worn entities; one that may still come waits, never held or passed on meanwhile
                                    const worn_parents::Gate gate =
                                        _wornParents->judge(instanceID, refusal.type, refusal.parent);
                                    if (gate == worn_parents::Gate::Refuse) {
                                        refusal.reason = gateRefusal(*_wornParents, instanceID, refusal.type);
                                    } else if (gate == worn_parents::Gate::Wait) {
                                        dropWornIdWaits(instanceID);
                                        waitForWornParent(instanceID, packetTraitVersion, traitData, refusal.parent, now);
                                        anyTraitsChanged = true;
                                        continue;
                                    }
                                }
                            } else if (refusal.reason.isEmpty()) {
                                if (const char* parentRefusal =
                                        parentRefusalWithoutWaitList(refusal.type, refusal.parent, sendingNode.getUUID())) {
                                    refusal.reason = parentRefusal;
                                }
                            }
                        }
                        WornIdWaits::Step step = WornIdWaits::Step::Pass;
                        if (refusal.reason.isEmpty() && traitType == AvatarTraits::AvatarEntity && _wornIdWaits) {
                            step = _wornIdWaits->step(instanceID, packetTraitVersion, traitData, usecTimestampNow());
                            if (step == WornIdWaits::Step::InWorld) {
                                refusal = { WORLD_ID_REFUSAL, QString() };
                            }
                        }
                        if (!refusal.reason.isEmpty()) {
                            countRefusal(refusal, sendingNode.getUUID());
                            if (step != WornIdWaits::Step::InWorld) {
                                // refused for another reason: nothing of it waits or is kept aside (a world entity's id:
                                // step() kept this version aside, until a fresh "not found" for its id)
                                dropWornIdWaits(instanceID);
                            }
                            refuseWornEntity(instanceID, packetTraitVersion, refusal.reason, refusal.value,
                                             sendingNode.getUUID());
                        } else if (step == WornIdWaits::Step::Held) {
                            // nobody else gets it yet, and its version stays: passed on or refused when the answer
                            // about its id comes (resolveWornWorldIds); its type and parent kept for the final gate
                            if (traitType == AvatarTraits::AvatarEntity && _wornParents) {
                                _wornParents->held(instanceID, packetTraitVersion, refusal.type, refusal.parent);
                            }
                            continue;
                        } else if (traitType == AvatarTraits::AvatarEntity && _wornParents) {
                            // passed on now (the gate was judged just above): its waiting children go next
                            passOnWornEntity(instanceID, packetTraitVersion, traitData, refusal.type, refusal.parent);
                            releaseWornChildren(instanceID, usecTimestampNow());
                        } else {
                            _refusedCarriedEntities.erase(instanceID);
                            _avatar->processTraitInstance(traitType, instanceID, traitData);
                            instanceVersionRef = packetTraitVersion;
                            if (traitType == AvatarTraits::AvatarEntity && _wornIdEntries) {
                                _wornIdEntries->worn(instanceID);   // passed on: in the index of worn ids
                            }
                        }
                    }

                    anyTraitsChanged = true;
                } else {
                    // an older version: skipped (a delete has no data: its size, -1, isn't a step back)
                    message.seek(message.getPosition() + std::max<qint64>(traitSize, 0));
                }
            } else {
                logRefusedData("a traits packet", "an instance of a kind the mixer doesn't take", sendingNode.getUUID());
                break;
            }
        }
    }

    if (anyTraitsChanged) {
        _lastReceivedTraitsChange = std::chrono::steady_clock::now();
    }
}

void AvatarMixerClientData::refuseWornEntity(const QUuid& id, AvatarTraits::TraitVersion version, const QString& reason,
                                             const QString& value, const QUuid& sender) {
    static const size_t MAX_REFUSALS_REMEMBERED = 256;  // many ids only log again
    if (_refusedCarriedEntities.size() >= MAX_REFUSALS_REMEMBERED) {
        _refusedCarriedEntities.clear();
    }
    // the reason, not the value: a value changed on every update still logs once
    QString& lastRefusal = _refusedCarriedEntities[id];
    if (lastRefusal != reason) {
        qCDebug(avatars) << "Avatar" << sender << "carries entity" << id << "with" << reason << value << "; not passed on";
        lastRefusal = reason;
    }
    // nobody else sees it: taken away, as a deleted one, until a version that passes; with what is passed on under it
    if (_wornParents) {
        _wornParents->dropWaiting(id);
        _wornParents->dropHeld(id);
    }
    takeAwayWornEntity(id, version);
}

void AvatarMixerClientData::takeAwayOnly(const QUuid& id, AvatarTraits::TraitVersion version) {
    // out of the index of worn ids: only what is passed on counts as worn for an avatar's parent (#381 b)
    if (_wornIdEntries) {
        _wornIdEntries->gone(id);
    }
    _avatar->processDeletedTraitInstance(AvatarTraits::AvatarEntity, id);
    _avatar->getAndClearRecentlyRemovedIDs();
    _lastReceivedTraitVersions.getInstanceValueRef(AvatarTraits::AvatarEntity, id) = -version;
    _lastReceivedTraitsChange = std::chrono::steady_clock::now();
}

void AvatarMixerClientData::takeAwayWornEntity(const QUuid& id, AvatarTraits::TraitVersion version) {
    takeAwayOnly(id, version);
    if (_wornParents) {
        // everything passed on under it goes too (its bytes read first), and waits for it again
        _wornParents->takenAway(id, usecTimestampNow(),
            [this](const QUuid& child, AvatarTraits::TraitVersion childVersion) { takeAwayOnly(child, childVersion); },
            [this](const QUuid& child) { return _avatar->packTraitInstance(AvatarTraits::AvatarEntity, child); });
    }
}

void AvatarMixerClientData::passOnWornEntity(const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data,
                                             int type, const QUuid& parent) {
    _refusedCarriedEntities.erase(id);
    _avatar->processTraitInstance(AvatarTraits::AvatarEntity, id, data);
    _lastReceivedTraitVersions.getInstanceValueRef(AvatarTraits::AvatarEntity, id) = version;
    if (_wornIdEntries) {
        _wornIdEntries->worn(id);   // passed on: in the index of worn ids
    }
    if (_wornParents) {
        _wornParents->passed(id, version, (EntityTypes::EntityType)type, parent);
    }
    _lastReceivedTraitsChange = std::chrono::steady_clock::now();
}

void AvatarMixerClientData::waitForWornParent(const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data,
                                              const QUuid& parent, quint64 now) {
    // nobody else gets it meanwhile: a version of it passed on before is taken away, with what is passed on under it
    takeAwayWornEntity(id, version);
    _wornParents->wait(id, version, data, parent, now, false);   // false: full, refused (counted)
}

void AvatarMixerClientData::releaseWornChildren(const QUuid& parent, quint64 now) {
    if (!_wornParents) {
        return;
    }
    const QUuid wearer = getNodeID();
    _wornParents->release(parent, now,
        [this, now](const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data,
                    EntityTypes::EntityType type, const QUuid& childParent) {
            // through the hold as a new version: its own id may still need an answer
            WornIdWaits::Step step = WornIdWaits::Step::Pass;
            if (_wornIdWaits) {
                step = _wornIdWaits->step(id, version, data, now);
            }
            if (step == WornIdWaits::Step::InWorld) {
                refuseWornEntity(id, version, WORLD_ID_REFUSAL, QString(), getNodeID());
                return worn_parents::Admitted::Refused;
            }
            if (step == WornIdWaits::Step::Held) {
                _wornParents->held(id, version, type, childParent);
                return worn_parents::Admitted::Held;
            }
            passOnWornEntity(id, version, data, type, childParent);
            return worn_parents::Admitted::Passed;
        },
        [this, &wearer](const QUuid& id, AvatarTraits::TraitVersion version) {
            countRefusal({ PARENT_REFUSAL, QString() }, wearer);
            refuseWornEntity(id, version, PARENT_REFUSAL, QString(), wearer);
        });
}

void AvatarMixerClientData::admitContestedWornEntity(const QUuid& id, AvatarTraits::TraitVersion version,
                                                     const QByteArray& data, const QUuid& wearer, quint64 now) {
    // the id is this wearer's now: the checks a new version gets (processSetTraitsMessage), with the rules as they are now;
    // its bytes count in the wearer's upload from here (they may now go to everyone; security's NIT)
    if (_wornParents) {
        _wornParents->noteUpload(data.size(), now);
    }
    CarriedRefusal refusal = refusalForCarriedEntity(data, wearer);
    if (refusal.reason.isEmpty() && _wornParents) {
        const worn_parents::Gate gate = _wornParents->judge(id, refusal.type, refusal.parent);
        if (gate == worn_parents::Gate::Refuse) {
            refusal.reason = gateRefusal(*_wornParents, id, refusal.type);
        } else if (gate == worn_parents::Gate::Wait) {
            dropWornIdWaits(id);
            waitForWornParent(id, version, data, refusal.parent, now);
            _lastReceivedTraitsChange = std::chrono::steady_clock::now();
            return;
        }
    } else if (refusal.reason.isEmpty()) {
        if (const char* parentRefusal = parentRefusalWithoutWaitList(refusal.type, refusal.parent, wearer)) {
            refusal.reason = parentRefusal;
        }
    }
    WornIdWaits::Step step = WornIdWaits::Step::Pass;
    if (refusal.reason.isEmpty() && _wornIdWaits) {
        step = _wornIdWaits->step(id, version, data, now);
        if (step == WornIdWaits::Step::InWorld) {
            refusal = { WORLD_ID_REFUSAL, QString() };
        }
    }
    if (!refusal.reason.isEmpty()) {
        countRefusal(refusal, wearer);
        if (step != WornIdWaits::Step::InWorld) {
            dropWornIdWaits(id);
        }
        refuseWornEntity(id, version, refusal.reason, refusal.value, wearer);
    } else if (step == WornIdWaits::Step::Held) {
        // passed on or refused when the answer about its id comes (resolveWornWorldIds)
        if (_wornParents) {
            _wornParents->held(id, version, refusal.type, refusal.parent);
        }
        return;
    } else if (_wornParents) {
        passOnWornEntity(id, version, data, refusal.type, refusal.parent);
        releaseWornChildren(id, now);
    } else {
        _refusedCarriedEntities.erase(id);
        _avatar->processTraitInstance(AvatarTraits::AvatarEntity, id, data);
        _lastReceivedTraitVersions.getInstanceValueRef(AvatarTraits::AvatarEntity, id) = version;
        if (_wornIdEntries) {
            _wornIdEntries->worn(id);   // passed on: in the index of worn ids
        }
    }
    _lastReceivedTraitsChange = std::chrono::steady_clock::now();
}

void AvatarMixerClientData::pollWornIdContests(quint64 now) {
    const QUuid wearer = getNodeID();
    _wornIdContests->poll(now,
        [this, &wearer, now](const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data) {
            admitContestedWornEntity(id, version, data, wearer, now);
        },
        [this, &wearer](const QUuid& id, AvatarTraits::TraitVersion version) {
            countRefusal({ CONTESTED_REFUSAL, QString() }, wearer);
            refuseWornEntity(id, version, CONTESTED_REFUSAL, QString(), wearer);
        });
}

void AvatarMixerClientData::dropWornIdWaits(const QUuid& id) {
    if (_wornIdWaits) {
        _wornIdWaits->drop(id);
    }
}

void AvatarMixerClientData::resolveWornWorldIds(quint64 now) {
    if (!_wornIdWaits || !_wornIdWaits->hasWork()) {
        return;
    }
    const QUuid wearer = getNodeID();
    std::vector<QUuid> passedNow;   // their waiting children are let go after resolve, never from inside it
    const bool changed = _wornIdWaits->resolve(now,
        _lastReceivedTraitVersions.getInstanceIDValuePairs(AvatarTraits::AvatarEntity),
        [this, &wearer, &passedNow, now](const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data,
                                         bool unparked) {
            CarriedRefusal refusal;
            if (unparked) {
                // kept aside since a world entity had its id: the checks a new version gets (processSetTraitsMessage),
                // now, with the rules as they are now
                refusal = refusalForCarriedEntity(data, wearer);
                if (!refusal.reason.isEmpty()) {
                    countRefusal(refusal, wearer);
                    refuseWornEntity(id, version, refusal.reason, refusal.value, wearer);
                    return;
                }
            }
            if (_wornParents) {
                // the final gate (#378): its parent judged again now, as it may have been taken away while this
                // version was held. Its type and parent were kept when it was held; else read from its bytes
                EntityTypes::EntityType type = refusal.type;
                QUuid parent = refusal.parent;
                const bool kept = _wornParents->takeHeld(id, version, type, parent);
                if (!kept && !unparked) {
                    refusal = refusalForCarriedEntity(data, wearer);
                    if (!refusal.reason.isEmpty()) {
                        countRefusal(refusal, wearer);
                        refuseWornEntity(id, version, refusal.reason, refusal.value, wearer);
                        return;
                    }
                    type = refusal.type;
                    parent = refusal.parent;
                }
                const worn_parents::Gate gate = _wornParents->judge(id, type, parent);
                if (gate == worn_parents::Gate::Refuse) {
                    const CarriedRefusal gateRefused { gateRefusal(*_wornParents, id, type), QString(), type, parent };
                    countRefusal(gateRefused, wearer);
                    refuseWornEntity(id, version, gateRefused.reason, gateRefused.value, wearer);
                    return;
                }
                if (gate == worn_parents::Gate::Wait) {
                    waitForWornParent(id, version, data, parent, now);
                    return;
                }
                passOnWornEntity(id, version, data, type, parent);
                passedNow.push_back(id);
                return;
            }
            // no wait list for this wearer: the parent rule still holds, closed (its wearer or no parent only)
            const CarriedRefusal read = unparked ? refusal : refusalForCarriedEntity(data, wearer);
            if (const char* parentRefusal = parentRefusalWithoutWaitList(read.type, read.parent, wearer)) {
                const CarriedRefusal refused { parentRefusal, QString(), read.type, read.parent };
                countRefusal(refused, wearer);
                refuseWornEntity(id, version, refused.reason, refused.value, wearer);
                return;
            }
            _refusedCarriedEntities.erase(id);
            _avatar->processTraitInstance(AvatarTraits::AvatarEntity, id, data);
            _lastReceivedTraitVersions.getInstanceValueRef(AvatarTraits::AvatarEntity, id) = version;
            if (_wornIdEntries) {
                _wornIdEntries->worn(id);   // passed on: in the index of worn ids
            }
        },
        [this, &wearer](const QUuid& id, AvatarTraits::TraitVersion version) {
            refuseWornEntity(id, version, WORLD_ID_REFUSAL, QString(), wearer);
        },
        [this](const QUuid& id) { return _avatar->packTraitInstance(AvatarTraits::AvatarEntity, id); });
    for (const QUuid& id : passedNow) {
        releaseWornChildren(id, now);
    }
    if (changed) {
        _lastReceivedTraitsChange = std::chrono::steady_clock::now();
    }
}

void AvatarMixerClientData::processBulkAvatarTraitsAckMessage(ReceivedMessage& message) {
    // Avatar Traits flow control marks each outgoing avatar traits packet with a
    // sequence number. The mixer caches the traits sent in the traits packet.
    // Until an ack with the sequence number comes back, all updates to _traits
    // in that packet_ are ignored.  Updates to traits not in that packet will
    // be sent.

    // Look up the avatar/trait data associated with this ack and update the 'last ack' list
    // with it.
    AvatarTraits::TraitMessageSequence seq;
    message.readPrimitive(&seq);
    auto sentAvatarTraitVersions = _perNodePendingTraitVersions.find(seq);
    if (sentAvatarTraitVersions != _perNodePendingTraitVersions.end()) {
        for (auto& perNodeTraitVersions : sentAvatarTraitVersions->second) {
            auto& nodeId = perNodeTraitVersions.first;
            auto& traitVersions = perNodeTraitVersions.second;
            // For each trait that was sent in the traits packet,
            // update the 'acked' trait version.  Traits not
            // sent in the traits packet keep their version.

            // process simple traits
            auto simpleReceivedIt = traitVersions.simpleCBegin();
            while (simpleReceivedIt != traitVersions.simpleCEnd()) {
                if (*simpleReceivedIt != AvatarTraits::DEFAULT_TRAIT_VERSION) {
                    auto traitType =
                        static_cast<AvatarTraits::TraitType>(std::distance(traitVersions.simpleCBegin(), simpleReceivedIt));
                    _perNodeAckedTraitVersions[nodeId][traitType] = *simpleReceivedIt;
                }
                simpleReceivedIt++;
            }

            // process instanced traits
            auto instancedSentIt = traitVersions.instancedCBegin();
            while (instancedSentIt != traitVersions.instancedCEnd()) {
                auto traitType = instancedSentIt->traitType;

                for (auto& sentInstance : instancedSentIt->instances) {
                    auto instanceID = sentInstance.id;
                    const auto sentVersion = sentInstance.value;
                    _perNodeAckedTraitVersions[nodeId].instanceInsert(traitType, instanceID, sentVersion);
                }
                instancedSentIt++;
            }
        }
        _perNodePendingTraitVersions.erase(sentAvatarTraitVersions);
    } else {
        // This can happen either the BulkAvatarTraits was sent with no simple traits,
        // or if the avatar mixer restarts while there are pending
        // BulkAvatarTraits messages in-flight.
        if (seq > getTraitsMessageSequence()) {
            qWarning() << "Received BulkAvatarTraitsAck with future seq (potential avatar mixer restart) " << seq << " from "
                       << message.getSenderSockAddr();
        }
    }
}

uint64_t AvatarMixerClientData::getLastBroadcastTime(NLPacket::LocalID nodeUUID) const {
    // return the matching PacketSequenceNumber, or the default if we don't have it
    auto nodeMatch = _lastBroadcastTimes.find(nodeUUID);
    if (nodeMatch != _lastBroadcastTimes.end()) {
        return nodeMatch->second;
    }
    return 0;
}

uint16_t AvatarMixerClientData::getLastBroadcastSequenceNumber(NLPacket::LocalID nodeID) const {
    // return the matching PacketSequenceNumber, or the default if we don't have it
    auto nodeMatch = _lastBroadcastSequenceNumbers.find(nodeID);
    if (nodeMatch != _lastBroadcastSequenceNumbers.end()) {
        return nodeMatch->second;
    }
    return 0;
}

void AvatarMixerClientData::ignoreOther(SharedNodePointer self, SharedNodePointer other) {
    ignoreOther(self.data(), other.data());
}

void AvatarMixerClientData::ignoreOther(const Node* self, const Node* other) {
    if (!isRadiusIgnoring(other->getUUID())) {
        addToRadiusIgnoringSet(other->getUUID());
        auto killPacket = NLPacket::create(PacketType::KillAvatar, NUM_BYTES_RFC4122_UUID + sizeof(KillAvatarReason), true);
        killPacket->write(other->getUUID().toRfc4122());
        if (_isIgnoreRadiusEnabled) {
            killPacket->writePrimitive(KillAvatarReason::TheirAvatarEnteredYourBubble);
        } else {
            killPacket->writePrimitive(KillAvatarReason::YourAvatarEnteredTheirBubble);
        }
        setLastBroadcastTime(other->getLocalID(), 0);

        resetSentTraitData(other->getLocalID());

        DependencyManager::get<NodeList>()->sendPacket(std::move(killPacket), *self);
    }
}

bool AvatarMixerClientData::isRadiusIgnoring(const QUuid& other) const {
    return std::find(_radiusIgnoredOthers.cbegin(), _radiusIgnoredOthers.cend(), other) != _radiusIgnoredOthers.cend();
}

void AvatarMixerClientData::addToRadiusIgnoringSet(const QUuid& other) {
    if (!isRadiusIgnoring(other)) {
        _radiusIgnoredOthers.push_back(other);
    }
}

void AvatarMixerClientData::removeFromRadiusIgnoringSet(const QUuid& other) {
    auto ignoredOtherIter = std::find(_radiusIgnoredOthers.cbegin(), _radiusIgnoredOthers.cend(), other);
    if (ignoredOtherIter != _radiusIgnoredOthers.cend()) {
        _radiusIgnoredOthers.erase(ignoredOtherIter);
    }
}

void AvatarMixerClientData::logRefusedData(const QString& what, const QString& reason, const QUuid& sender) {
    static const quint64 LOG_INTERVAL_USECS = 60 * USECS_PER_SECOND;
    const quint64 now = usecTimestampNow();
    const int refused = ++_refusedDataSinceLog;
    quint64 last = _lastRefusedDataLogUsecs.load();
    if ((last != 0 && now - last < LOG_INTERVAL_USECS) || !_lastRefusedDataLogUsecs.compare_exchange_strong(last, now)) {
        return;
    }
    _refusedDataSinceLog -= refused;
    qCWarning(avatars) << "Avatar" << sender << "sent" << what << "the mixer dropped:" << reason
                       << QString("(%1 dropped from it since the last line)").arg(refused);
}

void AvatarMixerClientData::resetSentTraitData(Node::LocalID nodeLocalID) {
    _lastSentTraitsTimestamps[nodeLocalID] = TraitsCheckTimestamp();
    _perNodeSentTraitVersions[nodeLocalID].reset();
    _perNodeAckedTraitVersions[nodeLocalID].reset();
    for (auto&& pendingTraitVersions : _perNodePendingTraitVersions) {
        pendingTraitVersions.second[nodeLocalID].reset();
    }
}

void AvatarMixerClientData::readViewFrustumPacket(const QByteArray& message) {
    _currentViewFrustums.clear();

    auto sourceBuffer = reinterpret_cast<const unsigned char*>(message.constData());

    uint8_t numFrustums = 0;
    memcpy(&numFrustums, sourceBuffer, sizeof(numFrustums));
    sourceBuffer += sizeof(numFrustums);

    for (uint8_t i = 0; i < numFrustums; ++i) {
        ConicalViewFrustum frustum;
        sourceBuffer += frustum.deserialize(sourceBuffer);

        _currentViewFrustums.push_back(frustum);
    }
}

bool AvatarMixerClientData::otherAvatarInView(const AABox& otherAvatarBox) {
    return std::any_of(std::begin(_currentViewFrustums), std::end(_currentViewFrustums),
                       [&](const ConicalViewFrustum& viewFrustum) { return viewFrustum.intersects(otherAvatarBox); });
}

void AvatarMixerClientData::loadJSONStats(QJsonObject& jsonObject) const {
    jsonObject["display_name"] = _avatar->getDisplayName();
    jsonObject["num_avs_sent_last_frame"] = _numAvatarsSentLastFrame;
    jsonObject["avg_other_av_starves_per_second"] = getAvgNumOtherAvatarStarvesPerSecond();
    jsonObject["avg_other_av_skips_per_second"] = getAvgNumOtherAvatarSkipsPerSecond();
    jsonObject["total_num_out_of_order_sends"] = _numOutOfOrderSends;

    jsonObject[OUTBOUND_AVATAR_DATA_STATS_KEY] = getOutboundAvatarDataKbps();
    jsonObject[OUTBOUND_AVATAR_TRAITS_STATS_KEY] = getOutboundAvatarTraitsKbps();
    jsonObject[INBOUND_AVATAR_DATA_STATS_KEY] = _avatar->getAverageBytesReceivedPerSecond() / (float)BYTES_PER_KILOBIT;

    jsonObject["av_data_receive_rate"] = _avatar->getReceiveRate();
    jsonObject["recent_other_av_in_view"] = _recentOtherAvatarsInView;
    jsonObject["recent_other_av_out_of_view"] = _recentOtherAvatarsOutOfView;
}

AvatarMixerClientData::TraitsCheckTimestamp AvatarMixerClientData::getLastOtherAvatarTraitsSendPoint(
    Node::LocalID otherAvatar) const {
    auto it = _lastSentTraitsTimestamps.find(otherAvatar);

    if (it != _lastSentTraitsTimestamps.end()) {
        return it->second;
    } else {
        return TraitsCheckTimestamp();
    }
}

void AvatarMixerClientData::cleanupKilledNode(const QUuid&, Node::LocalID nodeLocalID) {
    removeLastBroadcastSequenceNumber(nodeLocalID);
    removeLastBroadcastTime(nodeLocalID);
    _lastSentTraitsTimestamps.erase(nodeLocalID);
    _perNodeSentTraitVersions.erase(nodeLocalID);
    _perNodeAckedTraitVersions.erase(nodeLocalID);
    for (auto&& pendingTraitVersions : _perNodePendingTraitVersions) {
        pendingTraitVersions.second.erase(nodeLocalID);
    }
}
