//
//  EntityTree.cpp
//  libraries/entities/src
//
//  Created by Brad Hefta-Gaub on 12/4/13.
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "EntityTree.h"
#include "ActionDataCheck.h"
#include "EntityContentAddresses.h"
#include "EntityReferences.h"
#include <QtCore/QDateTime>
#include <QtCore/QQueue>

#include <algorithm>
#include <cmath>
#include <functional>
#include <mutex>
#include <set>
#include <unordered_set>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>

#include <Extents.h>
#include <PerfStat.h>
#include <Profile.h>

#include "EntitySimulation.h"
#include <PlainScriptValue.h>

#include "AddEntityOperator.h"
#include "UpdateEntityOperator.h"
#include "DirtyOctreeElementOperator.h"
#include "QVariantGLM.h"
#include "EntitiesLogging.h"
#include "RecurseOctreeToMapOperator.h"
#include "RecurseOctreeToJSONOperator.h"
#include "LogHandler.h"
#include "EntityEditFilters.h"
#include "EntityDynamicFactoryInterface.h"
#include "WebEntityItem.h"
#include "ScriptAddressCheck.h"
#include "ScriptCaller.h"
#include <shared/WireStream.h>

static const quint64 DELETED_ENTITIES_EXTRA_USECS_TO_CONSIDER = USECS_PER_MSEC * 50;
const float EntityTree::DEFAULT_MAX_TMP_ENTITY_LIFETIME = 60 * 60; // 1 hour
static const QString DOMAIN_UNLIMITED = "domainUnlimited";

static thread_local bool addingCopyOfWorldEntity = false;

EntityTree::CopyOfWorldEntity::CopyOfWorldEntity(bool isCopyOfWorldEntity) : _previous(addingCopyOfWorldEntity) {
    addingCopyOfWorldEntity = isCopyOfWorldEntity;
}

EntityTree::CopyOfWorldEntity::~CopyOfWorldEntity() {
    addingCopyOfWorldEntity = _previous;
}

bool EntityTree::CopyOfWorldEntity::isActive() {
    return addingCopyOfWorldEntity;
}

bool EntityTree::CopyOfWorldEntity::originIsWorlds(const EntityItemPointer& original) {
    return !original || !original->isVisitorsOwn();
}

EntityTree::EntityTree(bool shouldReaverage) :
    Octree(shouldReaverage)
{
    resetClientEditStats();
}

EntityTree::~EntityTree() {
    // NOTE: to eraseAllOctreeElements() in this context is useless because
    // any OctreeElements in the tree still have shared backpointers to this Tree
    // which means the dtor never would have been called in the first place!
    //
    // I'm keeping this useless commented-out line to remind us:
    // we don't need shared pointer overhead for EntityTrees.
    // TODO: EntityTreeElement::_tree should be raw back pointer.
    // AND: EntityItem::_element should be a raw back pointer.
    //eraseAllOctreeElements(false); // KEEP THIS
}

void EntityTree::setEntityScriptSourceWhitelist(const QString& entityScriptSourceWhitelist) { 
    #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
    _entityScriptSourceWhitelist = entityScriptSourceWhitelist.split(',', QString::SkipEmptyParts);
    #else
    _entityScriptSourceWhitelist = entityScriptSourceWhitelist.split(',', Qt::SkipEmptyParts);
    #endif
}


void EntityTree::createRootElement() {
    _rootElement = createNewElement();
}

OctreeElementPointer EntityTree::createNewElement(unsigned char* octalCode) {
    auto newElement = EntityTreeElementPointer(new EntityTreeElement(octalCode));
    newElement->setTree(std::static_pointer_cast<EntityTree>(shared_from_this()));
    return std::static_pointer_cast<OctreeElement>(newElement);
}

QVector<EntityItemID> EntityTree::getWorldsAvatarEntityIDs() const {
    QVector<EntityItemID> ids;
    QReadLocker locker(&_entityMapLock);
    for (const auto& entity : _entityMap) {
        if (entity && entity->isMyAvatarEntity() && entity->getLocalOwner() == entity::LocalOwner::WORLD) {
            ids.push_back(entity->getEntityItemID());
        }
    }
    return ids;
}

QVector<EntityItemID> EntityTree::getKeptEntityIDsWithScripts() const {
    QVector<EntityItemID> ids;
    QReadLocker locker(&_entityMapLock);
    for (const auto& entity : _entityMap) {
        if (entity && entity->isKeptOnWorldChange() && !entity->getScript().isEmpty()) {
            ids.push_back(entity->getEntityItemID());
        }
    }
    return ids;
}

void EntityTree::eraseDomainAndNonOwnedEntities() {
    emit clearingEntities();

    if (_simulation) {
        // local-entities are not in the simulation, so we clear ALL
        _simulation->clearEntities();
    }

    this->withWriteLock([&] {
        QHash<EntityItemID, EntityItemPointer> savedEntities;
        // NOTE: lock the Tree first, then lock the _entityMap.
        // It should never be done the other way around.
        QReadLocker locker(&_entityMapLock);
        foreach(EntityItemPointer entity, _entityMap) {
            EntityTreeElementPointer element = entity->getElement();
            if (element) {
                element->cleanupDomainAndNonOwnedEntities();
            }
            if (!getIsServer()) {
                if (entity->isKeptOnWorldChange()) {
                    savedEntities[entity->getEntityItemID()] = entity;
                } else {
                    int32_t spaceIndex = entity->getSpaceIndex();
                    if (spaceIndex != -1) {
                        // stale spaceIndices will be freed later
                        _staleProxies.push_back(spaceIndex);
                    }
                }
            }
        }
        _entityMap.swap(savedEntities);
    });

    resetClientEditStats();
    clearDeletedEntities();

    {
        QWriteLocker locker(&_needsParentFixupLock);
        QVector<EntityItemWeakPointer> needParentFixup;

        foreach (EntityItemWeakPointer entityItem, _needsParentFixup) {
            auto entity = entityItem.lock();
            if (entity && entity->isKeptOnWorldChange()) {
                needParentFixup.push_back(entityItem);
            }
        }

        _needsParentFixup = needParentFixup;
    }
}

void EntityTree::eraseAllOctreeElements(bool createNewRoot) {
    emit clearingEntities();

    if (_simulation) {
        _simulation->clearEntities();
    }
    QHash<EntityItemID, EntityItemPointer> localMap;
    localMap.swap(_entityMap);
    this->withWriteLock([&] {
        foreach(EntityItemPointer entity, localMap) {
            EntityTreeElementPointer element = entity->getElement();
            if (element) {
                element->cleanupEntities();
            }
            if (!getIsServer()) {
                int32_t spaceIndex = entity->getSpaceIndex();
                if (spaceIndex != -1) {
                    // assume stale spaceIndices will be freed later
                    _staleProxies.push_back(spaceIndex);
                }
            }
        }
        _tombstones.clear();
        _tombstoneOrder.clear();
    });
    localMap.clear();
    Octree::eraseAllOctreeElements(createNewRoot);

    resetClientEditStats();
    clearDeletedEntities();

    {
        QWriteLocker locker(&_needsParentFixupLock);
        _needsParentFixup.clear();
    }
}

void EntityTree::readBitstreamToTree(const unsigned char* bitstream,
            uint64_t bufferSizeBytes, ReadBitstreamToTreeParams& args) {
    Octree::readBitstreamToTree(bitstream, bufferSizeBytes, args);

    // add entities
    QHash<EntityItemID, EntityItemPointer>::const_iterator itr;
    for (itr = _entitiesToAdd.constBegin(); itr != _entitiesToAdd.constEnd(); ++itr) {
        const EntityItemPointer& entityItem = itr.value();
        AddEntityOperator theOperator(getThisPointer(), entityItem);
        recurseTreeWithOperator(&theOperator);
        postAddEntity(entityItem);
    }
    _entitiesToAdd.clear();

    // move entities
    if (_entityMover.hasMovingEntities()) {
        PerformanceTimer perfTimer("recurseTreeWithOperator");
        recurseTreeWithOperator(&_entityMover);
        _entityMover.reset();
    }
}

void EntityTree::setRefusesContentFromThisComputer(bool refuses) {
    if (_refusesContentFromThisComputer.exchange(refuses) != refuses) {
        QMutexLocker locker(&_refusedAddressesWarnedLock);
        _refusedAddressesWarned.clear();
    }
}

void EntityTree::warnRefusedAddresses(const EntityItemID& entityID, const QStringList& propertyNames) {
    if (propertyNames.isEmpty()) {
        return;
    }
    _refusedAddressesCount += propertyNames.size();
    QStringList fresh;
    {
        QMutexLocker locker(&_refusedAddressesWarnedLock);
        const QString id = entityID.toString();
        for (const QString& name : propertyNames) {
            const QString key = id + "/" + name;
            if (!_refusedAddressesWarned.contains(key)) {
                _refusedAddressesWarned.insert(key);
                fresh << name;
            }
        }
    }
    if (!fresh.isEmpty()) {
        qCWarning(entities) << "Entity" << entityID << ":" << fresh.join(", ")
                            << "name a file on the builder's computer, not on this one; not loaded";
    }
}

void EntityTree::warnNotWorldEntityData(const EntityItemID& entityID) {
    // one line per id, for the first few hundred ids; then one line saying the rest go unlogged
    const int MAX_IDS_WARNED = 256;
    QMutexLocker locker(&_refusedAddressesWarnedLock);
    if (_notWorldEntityDataWarned.size() > MAX_IDS_WARNED || _notWorldEntityDataWarned.contains(entityID)) {
        return;
    }
    if (_notWorldEntityDataWarned.size() == MAX_IDS_WARNED) {
        _notWorldEntityDataWarned.insert(EntityItemID());   // the set's one entry past the limit: logged once
        qCWarning(entities) << "Entity data from the entity server for" << MAX_IDS_WARNED
                            << "ids held here by entities that aren't world entities was not applied; more such ids"
                            << "are not applied and not logged";
        return;
    }
    _notWorldEntityDataWarned.insert(entityID);
    qCWarning(entities) << "Entity data from the entity server for" << entityID
                        << "is not applied: that id is held here by an entity that isn't a world entity";
}

int EntityTree::readEntityDataFromBuffer(const unsigned char* data, int bytesLeftToRead, ReadBitstreamToTreeParams& args) {
    const unsigned char* dataAt = data;
    int bytesRead = 0;
    uint16_t numberOfEntities = 0;
    int expectedBytesPerEntity = EntityItem::expectedBytes();

    args.elementsPerPacket++;
    args.refusesContentFromThisComputer = _refusesContentFromThisComputer.load();
    args.refusedAddresses.clear();

    if (bytesLeftToRead >= (int)sizeof(numberOfEntities)) {
        // read our entities in....
        numberOfEntities = *(uint16_t*)dataAt;

        dataAt += sizeof(numberOfEntities);
        bytesLeftToRead -= (int)sizeof(numberOfEntities);
        bytesRead += sizeof(numberOfEntities);

        if (bytesLeftToRead >= (int)(numberOfEntities * expectedBytesPerEntity)) {
            for (uint16_t i = 0; i < numberOfEntities; i++) {
                int bytesForThisEntity = 0;
                EntityItemID entityItemID = EntityItemID::readEntityItemIDFromBuffer(dataAt, bytesLeftToRead);
                EntityItemPointer entity = findEntityByEntityItemID(entityItemID);

                if (entity && !entity->isDomainEntity()) {
                    // the entity server sends world entities only: data under the id of an entity worn by an avatar
                    // or local to this computer is read into a throwaway item of the packet's type, so the next
                    // entity's data is found where it starts, and the entity here is left as it is. The throwaway
                    // applies none of it (readPastOnly): it never takes a parent, so nothing outside it knows it.
                    EntityItemPointer throwaway = EntityTypes::constructEntityItem(dataAt, bytesLeftToRead);
                    if (throwaway) {
                        args.readPastOnly = true;
                        bytesForThisEntity = throwaway->readEntityDataFromBuffer(dataAt, bytesLeftToRead, args);
                        args.readPastOnly = false;
                        args.refusedAddresses.clear();
                    }
                    warnNotWorldEntityData(entityItemID);
                    if (bytesForThisEntity <= 0 || args.readFailed) {
                        // where the next entity's data starts isn't known: the rest of the packet is dropped
                        bytesRead += bytesLeftToRead;
                        break;
                    }
                } else if (entity) {
                    // the scripts to run, "" while they're off: turning them off or on is a change of script
                    QString entityScriptBefore = entity->getScriptToRun();
                    QUuid parentIDBefore = entity->getParentID();
                    QString entityServerScriptsBefore = entity->getServerScriptsToRun();
                    quint64 entityScriptTimestampBefore = entity->getScriptTimestamp();

                    bytesForThisEntity = entity->readEntityDataFromBuffer(dataAt, bytesLeftToRead, args);
                    if (!args.refusedAddresses.isEmpty()) {
                        warnRefusedAddresses(entityItemID, args.refusedAddresses);
                        args.refusedAddresses.clear();
                    }
                    if (args.readFailed) {
                        // a field claimed more than the packet holds: the fields read whole before it stand, the
                        // rest of the packet is abandoned (its cursor can't be trusted)
                        qCWarning(entities) << "Entity data for" << entityItemID << "passes the end of its packet; the rest of the packet is dropped";
                        if (entity->getDirtyFlags()) {
                            entityChanged(entity);
                        }
                        bytesRead += bytesLeftToRead;
                        break;
                    }
                    if (entity->getDirtyFlags()) {
                        entityChanged(entity);
                    }
                    _entityMover.addEntityToMoveList(entity, entity->getQueryAACube());

                    QString entityScriptAfter = entity->getScriptToRun();
                    QString entityServerScriptsAfter = entity->getServerScriptsToRun();
                    quint64 entityScriptTimestampAfter = entity->getScriptTimestamp();
                    bool reload = entityScriptTimestampBefore != entityScriptTimestampAfter;

                    // If the script value has changed on us, or it's timestamp has changed to force
                    // a reload then we want to send out a script changing signal...
                    if (reload || entityScriptBefore != entityScriptAfter) {
                        emitEntityScriptChanging(entityItemID, reload); // the entity script has changed
                    }
                    if (reload || entityServerScriptsBefore != entityServerScriptsAfter) {
                        emitEntityServerScriptChanging(entityItemID, reload); // the entity server script has changed
                    }

                    QUuid parentIDAfter = entity->getParentID();
                    if (parentIDBefore != parentIDAfter) {
                        addToNeedsParentFixupList(entity);
                    }
                } else {
                    entity = EntityTypes::constructEntityItem(dataAt, bytesLeftToRead);
                    if (entity) {
                        bytesForThisEntity = entity->readEntityDataFromBuffer(dataAt, bytesLeftToRead, args);
                        if (!args.refusedAddresses.isEmpty()) {
                            warnRefusedAddresses(entityItemID, args.refusedAddresses);
                            args.refusedAddresses.clear();
                        }
                        if (args.readFailed) {
                            // a new entity whose data passes the end of its packet is not added, and the rest of
                            // the packet is abandoned
                            qCWarning(entities) << "New entity" << entityItemID << "passes the end of its packet; not added, the rest of the packet is dropped";
                            bytesRead += bytesLeftToRead;
                            break;
                        }

                        // don't add if we've recently deleted....
                        if (!isDeletedEntity(entityItemID)) {
                            _entitiesToAdd.insert(entityItemID, entity);

                            if (entity->getCreated() == UNKNOWN_CREATED_TIME) {
                                entity->recordCreationTime();
                            }
                        #ifdef WANT_DEBUG
                        } else {
                                qCDebug(entities) << "Received packet for previously deleted entity [" <<
                                        entityItemID << "] ignoring. (inside " << __FUNCTION__ << ")";
                        #endif
                        }
                    }
                }
                // Move the buffer forward to read more entities
                dataAt += bytesForThisEntity;
                bytesLeftToRead -= bytesForThisEntity;
                bytesRead += bytesForThisEntity;
            }
        }
    }

    return bytesRead;
}

bool EntityTree::handlesEditPacketType(PacketType packetType) const {
    // we handle these types of "edit" packets
    switch (packetType) {
        case PacketType::EntityAdd:
        case PacketType::EntityClone:
        case PacketType::EntityEdit:
        case PacketType::EntityErase:
        case PacketType::EntityPhysics:
            return true;
        default:
            return false;
    }
}

/// Adds a new entity item to the tree
void EntityTree::postAddEntity(EntityItemPointer entity) {
    assert(entity);

    // check to see if we need to simulate this entity..
    if (_simulation) {
        _simulation->addEntity(entity);
    }

    if (!entity->getParentID().isNull()) {
        addToNeedsParentFixupList(entity);
    }

    _isDirty = true;

    // find and hook up any entities with this entity as a (previously) missing parent
    fixupNeedsParentFixups();

    emit addingEntity(entity->getEntityItemID());
    emit addingEntityPointer(entity.get());
}

// Whether a node's rights cover changing or deleting an entity: someone who may only make temporary entities may only
// change temporary ones. A permanent entity takes the right to make permanent entities, or the right to change locks.
bool EntityTree::senderMayChange(const SharedNodePointer& senderNode, const EntityItemPointer& entity) {
    if (senderNode->isAllowedEditor() || senderNode->getCanRez() || senderNode->getCanRezCertified()) {
        return true;
    }
    return (senderNode->getCanRezTmp() || senderNode->getCanRezTmpCertified()) &&
        entity->getLifetime() != ENTITY_ITEM_IMMORTAL_LIFETIME;
}

// Whether a delete from a node that can't change locks may go ahead: the entity, and every child the delete takes with
// it, unlocked and within the node's rights (senderMayChange).
bool EntityTree::senderMayDelete(const SharedNodePointer& senderNode, const EntityItemPointer& entity) {
    if (entity->getLocked() || !senderMayChange(senderNode, entity)) {
        return false;
    }
    for (SpatiallyNestablePointer child : entity->getChildren()) {
        if (child && child->getNestableType() == NestableType::Entity &&
            !senderMayDelete(senderNode, std::static_pointer_cast<EntityItem>(child))) {
            return false;
        }
    }
    return true;
}

std::atomic<uint64_t> EntityTree::_streamChecksRun { 0 };

namespace {

// The smallest edit that can carry a property too big for the stream: the stream's room, less its section header
// (6 bytes) and the most an entity's stream header can take besides the property (id 16, type 2, created 8, last
// edited 8, two time deltas 9 each, property flags up to 50 in all, rounded up to 128). An edit's own header only
// makes a shorter edit carry less. Should this be too high, the stream itself still drops what it can't send
// (EntityTreeSendThread), with its warning.
const int STREAM_SECTION_HEADER_SIZE = 6;
const int MAX_STREAM_ENTITY_HEADER_SIZE = 128;
int streamCheckSize() {
    // worked out on first use, not at load time: the room comes from the networking library's packet tables
    static const int size = EntityItem::streamSectionRoom() - STREAM_SECTION_HEADER_SIZE - MAX_STREAM_ENTITY_HEADER_SIZE;
    return size;
}

// The stand-in's margin (EntityItem::STREAM_HEADER_GROWTH): the client's check before an add or edit
// (EntitySizeCheck) measures with the same one.
const int STREAM_HEADER_GROWTH = EntityItem::STREAM_HEADER_GROWTH;

// How far after a refused too-big edit its sender's copy is put back (sendBackRefusedTooBigEdit): a margin over the
// sender's clock-offset estimate. For that long the entity's later edits keep this time.
const quint64 REFUSED_TOO_BIG_LEAD = 100 * USECS_PER_MSEC;

// One warning per entity and property for the server's life, whoever sends it, and at most this many in all
std::mutex tooBigWarningsMutex;
std::set<std::pair<QUuid, int>> tooBigWarnings;
const size_t MAX_TOO_BIG_WARNINGS = 1000;

}

void EntityTree::warnTooBigToStream(const EntityItem& probe, const EntityPropertyFlags& tooBig, const EntityItemID& entityID,
                                    bool isAdd, const SharedNodePointer& senderNode) {
    for (int flag = (int)tooBig.firstFlag(); flag <= (int)tooBig.lastFlag(); flag++) {
        const EntityPropertyList property = (EntityPropertyList)flag;
        if (!tooBig.getHasProperty(property)) {
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(tooBigWarningsMutex);
            if (tooBigWarnings.size() > MAX_TOO_BIG_WARNINGS) {
                return;
            }
            if (!tooBigWarnings.insert({ entityID, flag }).second) {
                continue;
            }
            if (tooBigWarnings.size() > MAX_TOO_BIG_WARNINGS) {
                qCWarning(entities) << "more adds and edits refused for a property too big to stream; no more of these"
                    << "warnings until the entity server restarts";
                return;
            }
        }
        const int needed = probe.streamRoomNeededAlone(property, true);
        qCWarning(entities).noquote() << "User [" + (senderNode ? senderNode->getUUID() : QUuid()).toString() + "]"
            << (isAdd ? "add of" : "edit of") << "entity" << entityID.toString()
            << "(" + EntityTypes::getEntityTypeName(probe.getType()) + ")" << "refused: property"
            << EntityItem::propertyName(property) << "needs"
            << (needed < 0 ? QString("more than %1").arg(2 * MAX_APPENDED_VALUE_LENGTH) : QString::number(needed))
            << "bytes alone, more than the" << EntityItem::streamSectionRoom() - STREAM_HEADER_GROWTH
            << "the server allows for it (a stream packet's" << EntityItem::streamSectionRoom()
            << "less" << STREAM_HEADER_GROWTH << "for its header to grow)";
    }
}

namespace {
// who sent an edit, in words: the world's own servers' edits come from our code, an app's from anyone's
QString senderInWords(const SharedNodePointer& senderNode) {
    if (!senderNode) {
        return "this server";
    }
    switch (senderNode->getType()) {
        case NodeType::PhysicsServer:
            return "the world's physics server (ours) " + senderNode->getUUID().toString();
        case NodeType::EntityScriptServer:
            return "the world's script server (ours) " + senderNode->getUUID().toString();
        case NodeType::Agent:
            return "an app or agent " + senderNode->getUUID().toString();
        default:
            return QString("a node of type %1 ").arg(QChar::fromLatin1((char)senderNode->getType()))
                   + senderNode->getUUID().toString();
    }
}
}

void EntityTree::countRefusedEdit(const SharedNodePointer& senderNode, bool notFinite) {
    _refusedEdits++;
    _refusedEditsUnlogged++;
    if (notFinite) {
        _notFiniteEdits++;
        _notFiniteEditsUnlogged++;
    }
    const quint64 LINE_EVERY = 60 * USECS_PER_SECOND;
    const quint64 now = usecTimestampNow();
    if (_refusedEditsLoggedAt == 0 || now - _refusedEditsLoggedAt >= LINE_EVERY) {
        qCInfo(entities).noquote() << QString("%1 edit(s) refused as they were read since the last such line (%2 with a "
                                              "number that isn't finite, %3 running past their end), the last from %4; "
                                              "%5 so far")
                                          .arg(_refusedEditsUnlogged).arg(_notFiniteEditsUnlogged)
                                          .arg(_refusedEditsUnlogged - _notFiniteEditsUnlogged)
                                          .arg(senderInWords(senderNode)).arg((uint64_t)_refusedEdits);
        _refusedEditsUnlogged = 0;
        _notFiniteEditsUnlogged = 0;
        _refusedEditsLoggedAt = now;
    }
}

std::atomic<uint64_t> EntityTree::_editsStampedAhead { 0 };
std::atomic<uint64_t> EntityTree::_largestStampLeadUsec { 0 };
std::atomic<uint64_t> EntityTree::_sendBacksSkipped { 0 };
std::atomic<uint64_t> EntityTree::_lockedUpdatesRefused { 0 };
std::atomic<uint64_t> EntityTree::_lockedCubesNotHolding { 0 };
std::atomic<uint64_t> EntityTree::_lockedUpdatesLoggedAt { 0 };

void EntityTree::countLockedUpdateRefused() {
    _lockedUpdatesRefused++;
    const quint64 LINE_EVERY = USECS_PER_SECOND;
    const quint64 now = usecTimestampNow();
    if (now - _lockedUpdatesLoggedAt >= LINE_EVERY) {
        _lockedUpdatesLoggedAt = now;
        qCInfo(entities).noquote() << QString("%1 update(s) of locked entities from the physics server refused so far "
                                              "(%2 for a query cube that did not hold the entity)")
                                          .arg((uint64_t)_lockedUpdatesRefused).arg((uint64_t)_lockedCubesNotHolding);
    }
}

bool EntityTree::serverRunsCar(const EntityItemPointer& entity) {
    return !entity->getTrackID().isNull() || entity->isVehicle();
}

// One walk of the entity's parents, to the top. It reads each link's own parent pointer as it stands
// (getImmediateParent) and looks nothing up: the caller holds the tree's lock, and a parent that isn't known yet is
// a chain that can't be walked. Each parent is an entity and gives its children no scale, so a place goes up a link
// by the parent's place and rotation alone; a child fixed to a joint of a model is not worked out here.
bool EntityTree::ridesServerCar(const EntityItemPointer& entity, glm::vec3& worldPosition) {
    const int MOST_LINKS = 30;   // as SpatiallyNestable's own limit; a loop of parents ends here too
    glm::vec3 place = entity->getLocalPosition();
    bool rides = false;
    SpatiallyNestablePointer link = entity;
    for (int links = 0; ; links++) {
        const QUuid parentID = link->getParentID();
        if (parentID.isNull()) {
            worldPosition = place;
            return rides;
        }
        if (links == MOST_LINKS) {
            return false;
        }
        SpatiallyNestablePointer parent = link->getImmediateParent();
        if (!parent || parent->getNestableType() != NestableType::Entity || parent->getID() != parentID) {
            return false;
        }
        EntityItemPointer parentEntity = std::static_pointer_cast<EntityItem>(parent);
        if (link->getParentJointIndex() != INVALID_JOINT_INDEX && parentEntity->getType() == EntityTypes::Model) {
            return false;
        }
        place = parent->getLocalPosition() + parent->getLocalOrientation() * place;
        rides = rides || serverRunsCar(parentEntity);
        link = parent;
    }
}

// The allow-list of updateEntity's lock rule. Only what is named here is copied into a new update, which replaces
// the one given: a property the engine gains later is dropped unless it is added here. Never the parent, the
// parent's joint, the dimensions, a script, the user data, the name or the lock.
bool EntityTree::keepWhatServerRuns(const EntityItemPointer& entity, EntityItemProperties& properties) {
    EntityItemProperties kept;
    bool any = false;
    if (entity->getType() == EntityTypes::Track) {
        // the train's state, on an entity that is a Track itself (whatever type the update names)
        if (properties.trainDistanceChanged()) { kept.setTrainDistance(properties.getTrainDistance()); any = true; }
        if (properties.trainSpeedChanged()) { kept.setTrainSpeed(properties.getTrainSpeed()); any = true; }
        if (properties.trainReversedChanged()) { kept.setTrainReversed(properties.getTrainReversed()); any = true; }
        if (properties.trainDwellChanged()) { kept.setTrainDwell(properties.getTrainDwell()); any = true; }
        if (properties.trainStationChanged()) { kept.setTrainStation(properties.getTrainStation()); any = true; }
        if (properties.trainTimeChanged()) { kept.setTrainTime(properties.getTrainTime()); any = true; }
    } else if (serverRunsCar(entity)) {
        // a car the physics server takes: where it is, how it moves, who simulates it, and its query cube
        if (properties.positionChanged()) { kept.setPosition(properties.getPosition()); any = true; }
        if (properties.rotationChanged()) { kept.setRotation(properties.getRotation()); any = true; }
        if (properties.velocityChanged()) { kept.setVelocity(properties.getVelocity()); any = true; }
        if (properties.angularVelocityChanged()) { kept.setAngularVelocity(properties.getAngularVelocity()); any = true; }
        if (properties.accelerationChanged()) { kept.setAcceleration(properties.getAcceleration()); any = true; }
        if (properties.simulationOwnerChanged()) { kept.setSimulationOwner(properties.getSimulationOwner()); any = true; }
        if (properties.queryAACubeChanged()) { kept.setQueryAACube(properties.getQueryAACube()); any = true; }
    } else if (properties.queryAACubeChanged()) {
        // anything that rides such a car: its query cube alone, and only a cube that holds the entity where the
        // walk of its parents puts it
        glm::vec3 place;
        if (ridesServerCar(entity, place)) {
            if (properties.getQueryAACube().contains(place)) {
                kept.setQueryAACube(properties.getQueryAACube());
                any = true;
            } else {
                _lockedCubesNotHolding++;
            }
        }
    }
    if (!any) {
        return false;
    }
    kept.setLastEdited(properties.getLastEdited());
    properties = kept;
    return true;
}

namespace {
// A per-sender budget of send-backs: at most this many a second to one sender, and this many at once. Beyond it a
// refused edit is still refused, without a send-back.
const float SEND_BACKS_PER_SECOND = 5.0f;
const float SEND_BACK_BURST = 10.0f;
struct SendBackBudget {
    quint64 refilledAt;
    float left;
};
std::mutex sendBackBudgetsMutex;
QHash<QUuid, SendBackBudget> sendBackBudgets;

bool takeSendBack(const QUuid& sender, quint64 now) {
    std::lock_guard<std::mutex> lock(sendBackBudgetsMutex);
    const quint64 FULL_AFTER = (quint64)(SEND_BACK_BURST / SEND_BACKS_PER_SECOND * USECS_PER_SECOND);
    if (sendBackBudgets.size() > 1024) {
        // a sender idle long enough is back to a full budget, the same as one never seen
        for (auto it = sendBackBudgets.begin(); it != sendBackBudgets.end();) {
            if (now > it->refilledAt + FULL_AFTER) {
                it = sendBackBudgets.erase(it);
            } else {
                ++it;
            }
        }
    }
    auto it = sendBackBudgets.find(sender);
    if (it == sendBackBudgets.end()) {
        sendBackBudgets.insert(sender, { now, SEND_BACK_BURST - 1.0f });
        return true;
    }
    const quint64 elapsed = now > it->refilledAt ? now - it->refilledAt : 0;
    const float left = std::min(SEND_BACK_BURST,
        it->left + (float)elapsed / (float)USECS_PER_SECOND * SEND_BACKS_PER_SECOND);
    it->refilledAt = std::max(now, it->refilledAt);
    if (left < 1.0f) {
        it->left = left;
        return false;
    }
    it->left = left - 1.0f;
    return true;
}
}

// A refused edit is taken back on its sender's screen too: the client shows its own edit at once, and takes the server's
// copy only if it was edited later. So the entity goes out again (all of it, as ever), last edited after the refused
// edit. Physics updates aren't sent back: they come many times a second, and are refused as before.
//   - The new time is counted from the refused edit's time but never from later than now: it is never ahead of
//     this server's clock.
//   - The entity's element and the elements above it are marked changed, as the simulation does when it changes an
//     entity itself (SimpleEntitySimulation): a viewer whose view hasn't moved rescans only changed elements, so with
//     the time alone a sender standing still got its copy back only if something else near it was edited later.
//   - Each visitor has a budget of send-backs (takeSendBack); beyond it the edit is refused without one. The
//     domain's own script server and physics server have none.
// True when the entity was marked for sending.
bool EntityTree::sendBackRefusedEdit(const EntityItemPointer& entity, const EntityItemProperties& refused,
                                     const SharedNodePointer& senderNode) {
    if (getIsServer()) {
        const quint64 now = usecTimestampNow();
        // the domain's own servers (the script server, the physics server) aren't visitors: no budget for them
        const bool domainServer = senderNode && (senderNode->getType() == NodeType::EntityScriptServer ||
                                                 senderNode->getType() == NodeType::PhysicsServer);
        if (senderNode && !domainServer && !takeSendBack(senderNode->getUUID(), now)) {
            _sendBacksSkipped++;
            return false;
        }
        entity->setLastEdited(std::max(now, std::min(refused.getLastEdited(), now) + 1));
        entity->markAsChangedOnServer();
        if (auto element = entity->getElement()) {
            DirtyOctreeElementOperator op(element);
            recurseTreeWithOperator(&op);
        }
        return true;
    }
    return false;
}

// The same for an edit refused because a value is too big to stream, made to reach a sender who stands still:
//   - its element and the elements above it are marked changed, as the simulation does when it changes an entity
//     itself (SimpleEntitySimulation): a viewer whose view hasn't moved rescans only changed elements, so with the
//     entity's time alone its copy came back only if something else in the same element was edited later;
//   - the new time is REFUSED_TOO_BIG_LEAD after the edit, counted from no later than now (so never more than that
//     ahead of this server's clock, whatever time the sender wrote): a margin over the sender's clock-offset estimate.
//     A client takes a time ahead of its own clock as now (EntityItem::readEntityDataFromBuffer).
void EntityTree::sendBackRefusedTooBigEdit(const EntityItemPointer& entity, const EntityItemProperties& refused) {
    if (getIsServer()) {
        const quint64 now = usecTimestampNow();
        entity->setLastEdited(std::max(now, std::min(refused.getLastEdited(), now) + REFUSED_TOO_BIG_LEAD));
        entity->markAsChangedOnServer();
        if (auto element = entity->getElement()) {
            DirtyOctreeElementOperator op(element);
            recurseTreeWithOperator(&op);
        }
    }
}

bool EntityTree::updateEntity(const EntityItemID& entityID, const EntityItemProperties& properties, const SharedNodePointer& senderNode, bool isPhysics) {
    EntityItemPointer entity;
    {
        QReadLocker locker(&_entityMapLock);
        entity = _entityMap.value(entityID);
    }
    if (!entity) {
        return false;
    }
    return updateEntity(entity, properties, senderNode, isPhysics);
}

bool EntityTree::updateEntity(EntityItemPointer entity, const EntityItemProperties& origProperties,
        const SharedNodePointer& senderNode, bool isPhysics) {
    EntityTreeElementPointer containingElement = entity->getElement();
    if (!containingElement) {
        return false;
    }

    EntityItemProperties properties = origProperties;

    bool allowLockChange;
    bool allowAnyRez;
    QUuid senderID;
    if (senderNode.isNull()) {
        auto nodeList = DependencyManager::get<NodeList>();
        allowLockChange = nodeList->isAllowedEditor();
        allowAnyRez = (
            nodeList->getThisNodeCanRez() || 
            nodeList->getThisNodeCanRezCertified() || 
            nodeList->getThisNodeCanRezTmp() || 
            nodeList->getThisNodeCanRezTmpCertified() 
        ); 
        senderID = nodeList->getSessionUUID();
    } else {
        allowLockChange = senderNode->isAllowedEditor();
        allowAnyRez = (
            senderNode->getCanRez() || 
            senderNode->getCanRezCertified() ||
            senderNode->getCanRezTmp() ||
            senderNode->getCanRezTmpCertified()
        );
        // a temporary right alone changes only temporary entities: a permanent one is treated as by someone without rez
        // rights (below: simulation properties only, and only if it can be grabbed)
        if (allowAnyRez && getIsServer() && !senderMayChange(senderNode, entity)) {
            allowAnyRez = false;
        }
        senderID = senderNode->getUUID();
    }

    if (!allowLockChange && (entity->getLocked() != properties.getLocked())) {
        qCDebug(entities) << "Refusing disallowed lock adjustment.";
        if (!isPhysics) {
            sendBackRefusedEdit(entity, properties, senderNode);
        }
        return false;
    }

    // A lock stops edits by people and scripts; the world's own physics server still runs a locked train. On the
    // entity server, from the physics server's node and from no one else, a locked entity takes:
    //   - a Track: its train's state (distance, speed, direction, dwell, station, time);
    //   - a car on a track, or a vehicle: its place, rotation, speeds, acceleration, simulator and query cube;
    //   - anything that rides such a car: its query cube, when the cube holds it.
    // Everything else such an update carries is dropped here, before anything of it is filed, set, saved or sent on,
    // and an update left with nothing is refused whole and counted. What is kept then goes the way of an unlocked
    // entity's update below, simulation rules and all. An update that changes the lock is not one of these: it goes
    // the unlock-only way, alone. The tests that cost nothing come first: an unlocked entity, and any other sender,
    // leave at the first two.
    bool lockHolds = entity->getLocked();
    if (lockHolds && senderNode && senderNode->getType() == NodeType::PhysicsServer && getIsServer()
            && !properties.lockedChanged()) {
        if (!keepWhatServerRuns(entity, properties)) {
            countLockedUpdateRefused();
            return false;
        }
        lockHolds = false;
    }

    // enforce support for locked entities. If an entity is currently locked, then the only
    // property we allow you to change is the locked property.
    if (lockHolds) {
        if (properties.lockedChanged()) {
            bool wantsLocked = properties.getLocked();
            if (!wantsLocked) {
                EntityItemProperties tempProperties;
                tempProperties.setLocked(wantsLocked);
                tempProperties.setLastEdited(properties.getLastEdited());

                bool success;
                AACube queryCube = entity->getQueryAACube(success);
                if (!success) {
                    qCWarning(entities) << "failed to get query-cube for" << entity->getID();
                }
                UpdateEntityOperator theOperator(getThisPointer(), containingElement, entity, queryCube);
                recurseTreeWithOperator(&theOperator);
                if (entity->setProperties(tempProperties)) {
                    emit editingEntityPointer(entity);
                }
                _isDirty = true;
            }
        }
    } else {
        if (getIsServer()) {
            // An entity parked at the world's bounds (EntitySimulation::parkEntityAtBounds) keeps its place when a
            // sender who may move the world's entities but not change them gives it a place at or beyond the
            // bounds: the update's simulation part (place, rotation, speeds, acceleration, simulator, query cube)
            // is not taken, whatever the update says of its simulator and whatever else it carries, and the entity
            // is sent to the sender as it is, at most once a second (EntitySimulation::parkedMoveNotTaken). A place
            // inside the bounds is taken as ever. An update that names another parent passes whole: the parent
            // rules below decide that one. The tests that read only the update come first, the sender's rights
            // next, the entity last: an update without a place, or with a place inside the bounds, leaves at the
            // first two lines.
            if (properties.positionChanged()
                    && glm::any(glm::greaterThanEqual(glm::abs(properties.getPosition()), glm::vec3((float)HALF_TREE_SCALE)))
                    && !allowAnyRez && senderNode && _simulation && entity->isDomainEntity()
                    && !(properties.parentIDChanged() && properties.getParentID() != entity->getParentID())
                    && EntitySimulation::isParkedAtBounds(entity)
                    && (entity->getGrabProperties().getGrabbable() || entity->getGrabProperties().getEquippable())) {
                if (_simulation->parkedMoveNotTaken(entity->getID(), usecTimestampNow())
                        && sendBackRefusedEdit(entity, properties, senderNode)) {
                    _simulation->parkedMoveAnswered();
                }
                // what such a sender may change besides (below: the simulation properties and the parent's joint)
                if (!properties.parentJointIndexChanged()
                        || properties.getParentJointIndex() == entity->getParentJointIndex()) {
                    return false;
                }
                properties.clearSimulationRestrictedProperties();
                properties.setParentJointIndexChanged(true);
                properties.setSimulationOwnerChanged(false);
                properties.setQueryAACubeChanged(false);
            }
            // For a sender who may change the entity, it stays as it is when a simulator's update would only park
            // it again where it stands (a park costs a walk of the tree and a change for every viewer, and a
            // simulator repeats its update many times a second): the update's simulation part is dropped here,
            // before anything of it is filed, taken or sent on. Only an update that names its sender as the
            // simulator; an ordinary edit, and any place inside the bounds, pass as ever. This rule reads what the
            // update says of itself, which is enough only because it changes no outcome (the entity would be parked
            // at the very place it stands at) and holds only for a sender who may change the entity anyway: it is
            // not to be widened to other senders or other outcomes. The tests that read only the update come first:
            // an ordinary edit leaves at the first line, a simulator's update inside the bounds at the second.
            if (properties.simulationOwnerChanged() && properties.positionChanged()
                    && glm::any(glm::greaterThanEqual(glm::abs(properties.getPosition()), glm::vec3((float)HALF_TREE_SCALE)))
                    && allowAnyRez && !entity->getDynamic() && entity->isDomainEntity() && !senderID.isNull()
                    && properties.getSimulationOwner().getID() == senderID
                    && _simulation && _simulation->wouldOnlyParkAgain(entity, properties.getPosition())) {
                bool parentChanged = properties.parentIDChanged();
                bool parentJointChanged = properties.parentJointIndexChanged();
                properties.clearSimulationRestrictedProperties();
                properties.setParentIDChanged(parentChanged);
                properties.setParentJointIndexChanged(parentJointChanged);
                properties.setSimulationOwnerChanged(false);
                properties.setQueryAACubeChanged(false);
                if (properties.getChangedProperties().isEmpty()) {
                    return false;
                }
            }
            bool simulationBlocked = !entity->getSimulatorID().isNull();
            if (properties.simulationOwnerChanged()) {
                QUuid submittedID = properties.getSimulationOwner().getID();
                // a legit interface will only submit their own ID or NULL:
                if (submittedID.isNull()) {
                    if (entity->getSimulatorID() == senderID) {
                        // We only allow the simulation owner to clear their own simulationID's.
                        simulationBlocked = false;
                        properties.clearSimulationOwner(); // clear everything
                    }
                    // else: We assume the sender really did believe it was the simulation owner when it sent
                } else if (submittedID == senderID) {
                    // Only the physics server simulates at its priority: a bid at or above it from any other node is
                    // taken at one below, so the server's cars and vehicles stay its own (vehicle master plan entry 16).
                    if (properties.getSimulationOwner().getPriority() >= SERVER_SIMULATION_PRIORITY &&
                            (!senderNode || senderNode->getType() != NodeType::PhysicsServer)) {
                        properties.setSimulationPriority(SERVER_SIMULATION_PRIORITY - 1);
                    }
                    // the sender is trying to take or continue ownership
                    if (entity->getSimulatorID().isNull()) {
                        // the sender is taking ownership
                        if (properties.getSimulationOwner().getPriority() == VOLUNTEER_SIMULATION_PRIORITY) {
                            // the entity-server always promotes VOLUNTEER to RECRUIT to avoid ownership thrash
                            // when dynamic objects first activate and multiple participants bid simultaneously
                            properties.setSimulationPriority(RECRUIT_SIMULATION_PRIORITY);
                        }
                        simulationBlocked = false;
                    } else if (entity->getSimulatorID() == senderID) {
                        // the sender is asserting ownership, maybe changing priority
                        simulationBlocked = false;
                        // the entity-server always promotes VOLUNTEER to RECRUIT to avoid ownership thrash
                        // when dynamic objects first activate and multiple participants bid simultaneously
                        if (properties.getSimulationOwner().getPriority() == VOLUNTEER_SIMULATION_PRIORITY) {
                            properties.setSimulationPriority(RECRUIT_SIMULATION_PRIORITY);
                        }
                    } else {
                        // the sender is trying to steal ownership from another simulator
                        // so we apply the rules for ownership change:
                        // (1) higher priority wins
                        // (2) equal priority wins if ownership filter has expired
                        // (3) VOLUNTEER priority is promoted to RECRUIT
                        uint8_t oldPriority = entity->getSimulationPriority();
                        uint8_t newPriority = properties.getSimulationOwner().getPriority();
                        // an equal bid wins once the lockout the entity keeps for its current owner has run out
                        // (SimulationOwner::updateExpiry at each change of owner)
                        if (newPriority > oldPriority ||
                             (newPriority == oldPriority && entity->getSimulationOwner().hasExpired())) {
                            simulationBlocked = false;
                            if (properties.getSimulationOwner().getPriority() == VOLUNTEER_SIMULATION_PRIORITY) {
                                properties.setSimulationPriority(RECRUIT_SIMULATION_PRIORITY);
                            }
                        }
                    }
                    if (!simulationBlocked) {
                        entity->setSimulationOwnershipExpiry(usecTimestampNow() + MAX_INCOMING_SIMULATION_UPDATE_PERIOD);
                    }
                } else {
                    // the entire update is suspect --> ignore it
                    return false;
                }
            } else if (simulationBlocked) {
                simulationBlocked = senderID != entity->getSimulatorID();
                if (!simulationBlocked) {
                    entity->setSimulationOwnershipExpiry(usecTimestampNow() + MAX_INCOMING_SIMULATION_UPDATE_PERIOD);
                }
            }
            if (simulationBlocked) {
                // squash ownership and physics-related changes.
                // TODO? replace these eight calls with just one?
                // Except a teleport (PHYSICS.md round 7): an explicit edit of position or rotation (not a physics update)
                // of an entity the physics server holds, off a track (a car on a track stays read-only), is let through;
                // the physics server adopts it, standing still where it was put, and its next update carries it to
                // everyone. A script's edit of a dynamic entity carries a poke bid, which loses to the server's priority
                // and is squashed with the velocities as ever.
                bool teleport = !isPhysics
                    && entity->getSimulationPriority() == SERVER_SIMULATION_PRIORITY && entity->getTrackID().isNull()
                    && (properties.positionChanged() || properties.rotationChanged());
                properties.setSimulationOwnerChanged(false);
                if (!teleport) {
                    properties.setPositionChanged(false);
                    properties.setRotationChanged(false);
                } else {
                    // held against the physics server's updates already on their way, which carry the old pose, for as
                    // long as the teleport may take to reach the physics server (seconds, at times: PHYSICS.md round 7)
                    const quint64 TELEPORT_HOLD = 10 * USECS_PER_SECOND;
                    EntityItem::PendingTeleport pending;
                    pending.position = properties.positionChanged() ? properties.getPosition() : entity->getLocalPosition();
                    pending.rotation = properties.rotationChanged() ? properties.getRotation() : entity->getLocalOrientation();
                    pending.expiry = usecTimestampNow() + TELEPORT_HOLD;
                    entity->setPendingTeleport(pending);
                    if (wantTerseEditLogging()) {
                        qCDebug(entities) << (senderNode ? senderNode->getUUID() : QUuid()) << "teleports" << entity->getName()
                            << entity->getID() << "from" << entity->getLocalPosition() << "to" << pending.position;
                    }
                }
                properties.setVelocityChanged(false);
                properties.setAngularVelocityChanged(false);
                properties.setAccelerationChanged(false);
                properties.setParentIDChanged(false);
                properties.setParentJointIndexChanged(false);

                if (wantTerseEditLogging()) {
                    qCDebug(entities) << (senderNode ? senderNode->getUUID().toString() : QString("null")) << "physical edits suppressed";
                }
            } else if (isPhysics) {
                EntityItem::PendingTeleport pending = entity->getPendingTeleport();
                if (pending.expiry != 0) {
                    // the owner's update, while a teleport waits for it to take the new pose: one sent before it heard
                    // of the teleport carries the old pose and would undo it, so its motion is dropped (its other
                    // properties, the vehicle's state among them, go through) until an update arrives at the teleport
                    const float ARRIVED_DISTANCE = 0.5f;   // m
                    const float ARRIVED_ANGLE = 0.1f;      // rad
                    bool arrived = (!properties.positionChanged()
                            || glm::distance(properties.getPosition(), pending.position) < ARRIVED_DISTANCE)
                        && (!properties.rotationChanged()
                            || glm::angle(properties.getRotation() * glm::inverse(pending.rotation)) < ARRIVED_ANGLE)
                        && (properties.positionChanged() || properties.rotationChanged());
                    if (arrived || usecTimestampNow() > pending.expiry) {
                        if (!arrived) {
                            qCDebug(entities) << "teleport of" << entity->getName() << entity->getID() << "not taken up by its owner";
                        }
                        entity->setPendingTeleport(EntityItem::PendingTeleport());
                    } else {
                        properties.setPositionChanged(false);
                        properties.setRotationChanged(false);
                        properties.setVelocityChanged(false);
                        properties.setAngularVelocityChanged(false);
                        properties.setAccelerationChanged(false);
                        properties.setLastEditedByChanged(false);   // the teleport stays someone else's edit
                    }
                }
                // the physics server (beside this one, one clock) sending an update a second old is worth a line
                const quint64 STALE_UPDATE = USECS_PER_SECOND;
                quint64 now = usecTimestampNow();
                if (entity->getSimulationPriority() == SERVER_SIMULATION_PRIORITY && properties.positionChanged()
                        && properties.getLastEdited() + STALE_UPDATE < now) {
                    qCDebug(entities) << "an update of" << entity->getName() << entity->getID() << "from its owner"
                        << (senderNode ? senderNode->getUUID() : QUuid()) << "is" << (int64_t)(now - properties.getLastEdited()) / 1000 << "ms old";
                }
            }
        }
        // else client accepts what the server says

        // A parent at its lifetime's end takes no new children, from anyone, and nor does anything under it (a timed
        // child going with it, that child's children): it waits while its children are set down a limited number a
        // frame (deleteDeadEntities), and children hung back on it, or on something going with it, would keep it
        // waiting. An edit naming one is refused whole (sent back; a simulation's update is counted instead, as below).
        // So is one naming a parent this server deleted a moment ago (a tombstone): sent before its sender heard of the
        // delete, it would hang the entity on a parent no one has.
        if (getIsServer() && properties.parentIDChanged() && !properties.getParentID().isNull() &&
                properties.getParentID() != entity->getParentID()) {
            if (parentTakesNoChildren(properties.getParentID())) {
                countRefusedParent(isPhysics, senderID);   // a count in the log, not a line each
                if (!isPhysics && senderNode) {
                    sendBackRefusedEdit(entity, properties, senderNode);
                }
                return false;
            }
        }

        // A sender who may change only how a grabbable or equippable entity moves (below) may parent it to its own
        // avatar, to nothing, or to a moving frame (the physics' frame crossing, PHYSICS.md round 8), or leave its parent
        // as it is. Any other parent (another avatar, any other entity) refuses the whole edit: the sender is sent the
        // entity as it is, so its app snaps back (taking only the parent away would apply the edit's local terms as world).
        bool movesOnly = !(allowAnyRez || entity->isAvatarEntity() || entity->isLocalEntity());
        if (movesOnly && getIsServer() && senderNode && properties.parentIDChanged()) {
            const QUuid parentID = properties.getParentID();
            bool allowed = parentID.isNull() || parentID == senderID || parentID == entity->getParentID();
            if (!allowed) {
                EntityItemPointer parentEntity = findEntityByEntityItemID(parentID);
                allowed = parentEntity && parentEntity->isFrame();
            }
            if (!allowed) {
                // counted, not a line each (a simulation keeps sending its updates, a changed app its edits); a
                // simulator's update isn't sent back, as with its other refusals
                countRefusedParent(isPhysics, senderID);
                if (!isPhysics) {
                    sendBackRefusedEdit(entity, properties, senderNode);
                }
                return false;
            }
        }

        QString entityScriptBefore = entity->getScriptToRun();
        QString entityServerScriptsBefore = entity->getServerScriptsToRun();
        quint64 entityScriptTimestampBefore = entity->getScriptTimestamp();
        uint32_t preFlags = entity->getDirtyFlags();

        AACube newQueryAACube;
        if (properties.queryAACubeChanged()) {
            newQueryAACube = properties.getQueryAACube();
        } else {
            newQueryAACube = entity->getQueryAACube();
        }
        UpdateEntityOperator theOperator(getThisPointer(), containingElement, entity, newQueryAACube);
        recurseTreeWithOperator(&theOperator);

        // avatar entities can be set to any property
        // this is somewhat malicious but it's only as long as the user is in world
        if (allowAnyRez || entity->isAvatarEntity() || entity->isLocalEntity()) {
            if (entity->setProperties(properties)) {
                emit editingEntityPointer(entity);
            }
        } else {
            // if not allowed to rez but entity is grabbable or equippable, only allow simulation properties
            if (entity->getGrabProperties().getGrabbable() || entity->getGrabProperties().getEquippable()) {
                #define prop properties
                EntityItemProperties tmp;
                
                if (prop.simulationOwnerChanged()) tmp.setSimulationOwner(prop.getSimulationOwner());
                if (prop.positionChanged()) tmp.setPosition(prop.getPosition());
                if (prop.rotationChanged()) tmp.setRotation(prop.getRotation());
                if (prop.velocityChanged()) tmp.setVelocity(prop.getVelocity());
                if (prop.angularVelocityChanged()) tmp.setAngularVelocity(prop.getAngularVelocity());
                if (prop.accelerationChanged()) tmp.setAcceleration(prop.getAcceleration());
                if (prop.parentIDChanged()) tmp.setParentID(prop.getParentID());
                if (prop.parentJointIndexChanged()) tmp.setParentJointIndex(prop.getParentJointIndex());

                if (prop.lastEditedByChanged()) tmp.setLastEditedBy(prop.getLastEditedBy());
                tmp.setLastEdited(prop.getLastEdited());
               
                if (entity->setProperties(tmp)) {
                    emit editingEntityPointer(entity);
                }
            } else {
                if (!isPhysics) {
                    sendBackRefusedEdit(entity, properties, senderNode);
                }
                return false;
            }
        }

        // if the entity has children, run UpdateEntityOperator on them.  If the children have children, recurse
        QQueue<SpatiallyNestablePointer> toProcess;
        foreach (SpatiallyNestablePointer child, entity->getChildren()) {
            if (child && child->getNestableType() == NestableType::Entity) {
                toProcess.enqueue(child);
            }
        }

        while (!toProcess.empty()) {
            EntityItemPointer childEntity = std::static_pointer_cast<EntityItem>(toProcess.dequeue());
            if (!childEntity) {
                continue;
            }
            EntityTreeElementPointer childContainingElement = childEntity->getElement();
            if (!childContainingElement) {
                continue;
            }

            bool success;
            AACube queryCube = childEntity->getQueryAACube(success);
            if (!success) {
                addToNeedsParentFixupList(childEntity);
                continue;
            }
            if (!childEntity->getParentID().isNull()) {
                addToNeedsParentFixupList(childEntity);
            }

            UpdateEntityOperator theChildOperator(getThisPointer(), childContainingElement, childEntity, queryCube);
            recurseTreeWithOperator(&theChildOperator);
            foreach (SpatiallyNestablePointer childChild, childEntity->getChildren()) {
                if (childChild && childChild->getNestableType() == NestableType::Entity) {
                    toProcess.enqueue(childChild);
                }
            }
        }

        _isDirty = true;

        uint32_t newFlags = entity->getDirtyFlags() & ~preFlags;
        if (newFlags) {
            if (entity->isSimulated()) {
                assert((bool)_simulation);
                if (newFlags & DIRTY_SIMULATION_FLAGS) {
                    _simulation->changeEntity(entity);
                }
            } else {
                // normally the _simulation clears ALL dirtyFlags, but when not possible we do it explicitly
                entity->clearDirtyFlags();
            }
        }

        QString entityScriptAfter = entity->getScriptToRun();
        quint64 entityScriptTimestampAfter = entity->getScriptTimestamp();
        bool reload = entityScriptTimestampBefore != entityScriptTimestampAfter;
        if (entityScriptBefore != entityScriptAfter || reload) {
            emitEntityScriptChanging(entity->getEntityItemID(), reload); // the entity script has changed
        }
        // an entity script server's own edit, such as a server script turning its entity's scripts off: the entity
        // server's echo of it changes nothing there any more. Not on a new scriptTimestamp: a server script bumping it
        // (to have clients reload) would reload itself, every time over if it does so in its preload
        if (entityServerScriptsBefore != entity->getServerScriptsToRun()) {
            emitEntityServerScriptChanging(entity->getEntityItemID(), false);
        }
    }

    // TODO: this final containingElement check should eventually be removed (or wrapped in an #ifdef DEBUG).
    if (!entity->getElement()) {
        qCWarning(entities) << "EntityTree::updateEntity() we no longer have a containing element for entityID="
                << entity->getEntityItemID();
        return false;
    }

    return true;
}

EntityItemPointer EntityTree::addEntity(const EntityItemID& entityID, const EntityItemProperties& properties, bool isClone, const bool isImport) {
    EntityItemProperties props = properties;

    auto nodeList = DependencyManager::get<NodeList>();
    if (!nodeList) {
        qCDebug(entities) << "EntityTree::addEntity -- can't get NodeList";
        return nullptr;
    }

    if (properties.getEntityHostType() == entity::HostType::DOMAIN && getIsClient() &&
        !nodeList->getThisNodeCanRez() && !nodeList->getThisNodeCanRezTmp() &&
        !nodeList->getThisNodeCanRezCertified() && !nodeList->getThisNodeCanRezTmpCertified() && 
        !_serverlessDomain && !isClone && !isImport) {
        return nullptr;
    }

    bool recordCreationTime = false;
    if (props.getCreated() == UNKNOWN_CREATED_TIME) {
        // the entity's creation time was not specified in properties, which means this is a NEW entity
        // and we must record its creation time
        recordCreationTime = true;
    }

    // You should not call this on existing entities that are already part of the tree! Call updateEntity()
    EntityTreeElementPointer containingElement = getContainingElement(entityID);
    if (containingElement) {
        qCWarning(entities) << "EntityTree::addEntity() on existing entity item with entityID=" << entityID
                          << "containingElement=" << containingElement.get();
        return nullptr;
    }

    if (ScriptCaller::isRetired()) {
        // a world that was left makes nothing more, whichever way it asks (security #32)
        ScriptCaller::logRetiredRefusal("Entities", "addEntity");
        return nullptr;
    }

    // construct the instance of the entity
    EntityTypes::EntityType type = props.getType();
    EntityItemPointer result = EntityTypes::constructEntityItem(type, entityID, props);

    if (result) {
        if (recordCreationTime) {
            result->recordCreationTime();
        }
        // who made it, before anything else can see it: a world's script (the guards mark its calls on its own thread),
        // or a copy of a world's entity, is the world; otherwise the visitor's side (the app, the visitor's own scripts)
        const bool madeByWorld = ScriptCaller::isWorld() || CopyOfWorldEntity::isActive();
        if (result->isLocalEntity()) {
            result->setLocalOwner(madeByWorld ? entity::LocalOwner::WORLD : entity::LocalOwner::VISITOR);
        } else if (result->isMyAvatarEntity() && madeByWorld) {
            // an avatar entity a world's script made (a hat the world hands out) is the world's: it may change it
            // while the visitor is there, and it is never saved with the visitor's avatar (MyAvatar)
            result->setLocalOwner(entity::LocalOwner::WORLD);
        }
        // Recurse the tree and store the entity in the correct tree element
        AddEntityOperator theOperator(getThisPointer(), result);
        recurseTreeWithOperator(&theOperator);
        postAddEntity(result);
    }
    return result;
}

void EntityTree::emitEntityScriptChanging(const EntityItemID& entityItemID, bool reload) {
    emit entityScriptChanging(entityItemID, reload);
}

void EntityTree::emitEntityServerScriptChanging(const EntityItemID& entityItemID, bool reload) {
    emit entityServerScriptChanging(entityItemID, reload);
}

void EntityTree::notifyNewCollisionSoundURL(const QString& newURL, const EntityItemID& entityID) {
    emit newCollisionSoundURL(QUrl(newURL), entityID);
}

void EntityTree::setSimulation(EntitySimulationPointer simulation) {
    this->withWriteLock([&] {
        if (simulation) {
            // assert that the simulation's backpointer has already been properly connected
            assert(simulation->getEntityTree().get() == this);
        }
        if (_simulation && _simulation != simulation) {
            _simulation->clearEntities();
        }
        _simulation = simulation;
    });
}

void EntityTree::deleteEntity(const EntityItemID& entityID, bool force, bool ignoreWarnings) {
    // NOTE: can be called without lock because deleteEntitiesByID() will lock
    std::vector<EntityItemID> ids;
    ids.push_back(entityID);
    deleteEntitiesByID(ids, force, ignoreWarnings);
}

void EntityTree::unhookChildAvatar(const EntityItemID entityID) {
    if (!getIsServer()) {
        EntityItemPointer entity = findEntityByEntityItemID(entityID);
        entity->forEachDescendant([&](SpatiallyNestablePointer child) {
            if (child->getNestableType() == NestableType::Avatar) {
                child->setParentID(QUuid());
            }
        });
    }
}

void EntityTree::cleanupCloneIDs(const EntityItemID& entityID) {
    EntityItemPointer entity = findEntityByEntityItemID(entityID);
    if (entity) {
        // remove clone ID from its clone origin's clone ID list if clone origin exists
        const QUuid& cloneOriginID = entity->getCloneOriginID();
        if (!cloneOriginID.isNull()) {
            EntityItemPointer cloneOrigin = findEntityByID(cloneOriginID);
            if (cloneOrigin) {
                cloneOrigin->removeCloneID(entityID);
            }
        }
        // clear the clone origin ID on any clones that this entity had
        const QVector<QUuid>& cloneIDs = entity->getCloneIDs();
        foreach(const QUuid& cloneChildID, cloneIDs) {
            EntityItemPointer cloneChild = findEntityByEntityItemID(cloneChildID);
            if (cloneChild) {
                cloneChild->setCloneOriginID(QUuid());
            }
        }
    }
}

void EntityTree::recursivelyFilterAndCollectForDelete(const EntityItemPointer& entity, std::vector<EntityItemPointer>& entitiesToDelete, bool force) const {
    // tree must be read-locked before calling this method
    //TODO: assert(treeIsLocked);
    assert(entity);
    if (entity->getElement() && (std::find(entitiesToDelete.begin(), entitiesToDelete.end(), entity) == entitiesToDelete.end())) {
        // filter
        bool allowed = force;
        if (!allowed) {
            bool wasChanged = false;
            auto startFilter = usecTimestampNow();
            EntityItemProperties dummyProperties;
            allowed = filterProperties(entity, dummyProperties, dummyProperties, wasChanged, FilterType::Delete);
            auto endFilter = usecTimestampNow();
            _totalFilterTime += endFilter - startFilter;
        }
        if (allowed) {
            entitiesToDelete.push_back(entity);
            for (SpatiallyNestablePointer child : entity->getChildren()) {
                if (child && child->getNestableType() == NestableType::Entity) {
                    EntityItemPointer childEntity = std::static_pointer_cast<EntityItem>(child);
                    recursivelyFilterAndCollectForDelete(childEntity, entitiesToDelete, force);
                }
            }
        }
    }
}

void EntityTree::deleteEntitiesByID(const std::vector<EntityItemID>& ids, bool force, bool ignoreWarnings) {
    // this method has two paths:
    // (a) entity-server: applies delete filter
    // (b) interface-client: deletes local- and my-avatar-entities immediately, submits domainEntity deletes to the entity-server
    if (getIsServer()) {
        withWriteLock([&] {
            std::vector<EntityItemPointer> entitiesToDelete;
            entitiesToDelete.reserve(ids.size());
            for (auto id : ids) {
                EntityItemPointer entity;
                {
                    QReadLocker locker(&_entityMapLock);
                    entity = _entityMap.value(id);
                }
                if (entity) {
                    recursivelyFilterAndCollectForDelete(entity, entitiesToDelete, force);
                }
            }
            if (!entitiesToDelete.empty()) {
                deleteEntitiesByPointer(entitiesToDelete);
            }
        });
    } else {
        std::vector<EntityItemID> domainEntitiesIDs;
        std::vector<EntityItemPointer> entitiesToDelete;
        entitiesToDelete.reserve(ids.size());
        QUuid sessionID = DependencyManager::get<NodeList>()->getSessionUUID();
        withWriteLock([&] {
            for (auto id : ids) {
                EntityItemPointer entity;
                {
                    QReadLocker locker(&_entityMapLock);
                    entity = _entityMap.value(id);
                }
                if (entity) {
                    if (entity->isDomainEntity()) {
                        // domain-entity deletes must round-trip through entity-server
                        domainEntitiesIDs.push_back(id);
                    } else if (force || entity->isLocalEntity() || entity->isMyAvatarEntity()) {
                        entitiesToDelete.push_back(entity);
                        entity->collectChildrenForDelete(entitiesToDelete, sessionID);
                    }
                }
            }
            if (!entitiesToDelete.empty()) {
                deleteEntitiesByPointer(entitiesToDelete);
            }
        });
        if (!domainEntitiesIDs.empty() && _simulation) {
            for (auto id : domainEntitiesIDs) {
                _simulation->queueEraseDomainEntity(id);
            }
        }
    }
}

std::vector<EntityItemPointer> EntityTree::deleteAvatarEntitiesOf(const QUuid& avatarID,
                                                                  const std::vector<EntityItemID>& entityIDs) {
    // a non-null id: collectChildrenForDelete takes null to mean every child, of any kind
    static const QUuid COLLECT_LOCAL_CHILDREN = AVATAR_SELF_ID;
    std::vector<EntityItemPointer> theirs;
    withWriteLock([&] {
        std::vector<EntityItemPointer> entitiesToDelete;
        entitiesToDelete.reserve(entityIDs.size());
        for (const auto& id : entityIDs) {
            EntityItemPointer entity;
            {
                QReadLocker locker(&_entityMapLock);
                entity = _entityMap.value(id);
            }
            if (entity && entity->isAvatarEntityOf(avatarID) &&
                std::find(entitiesToDelete.begin(), entitiesToDelete.end(), entity) == entitiesToDelete.end()) {
                entitiesToDelete.push_back(entity);
                theirs.push_back(entity);
                entity->collectChildrenForDelete(entitiesToDelete, COLLECT_LOCAL_CHILDREN);
            }
        }
        if (!entitiesToDelete.empty()) {
            deleteEntitiesByPointer(entitiesToDelete);
        }
    });
    return theirs;
}

void EntityTree::deleteEntitiesByPointer(const std::vector<EntityItemPointer>& entities) {
    // tree must be write-locked before calling this method
    //TODO: assert(treeIsLocked);
    // NOTE: there is no entity validation (i.e. is entity in tree?) nor snarfing of children beyond this point.
    // Get those done BEFORE calling this method.
    for (auto entity : entities) {
        cleanupCloneIDs(entity->getID());
    }
    DeleteEntityOperator theOperator(getThisPointer());
    for (auto entity : entities) {
        if (entity->getElement()) {
            theOperator.addEntityToDeleteList(entity);
            emit deletingEntity(entity->getID());
            emit deletingEntityPointer(entity.get());
        }
    }

    if (!theOperator.getEntities().empty()) {
        recurseTreeWithOperator(&theOperator);
        // a delete removes every entity it was given, whether the walk reached it or not: one the walk didn't reach (its
        // element is still the one it was found in) leaves that element here, as a reached one does
        for (const auto& details : theOperator.getEntities()) {
            if (details.entity->getElement() == details.containingElement &&
                details.containingElement->removeEntityItem(details.entity, true)) {
                details.containingElement->markWithChangedTime();
                clearEntityMapEntry(details.entity->getEntityItemID());
            }
        }
        processRemovedEntities(theOperator);
        _isDirty = true;
    }
}

void EntityTree::processRemovedEntities(const DeleteEntityOperator& theOperator) {
    // NOTE: assume tree already write-locked because this method only called in deleteEntitiesByPointer()
    quint64 deletedAt = usecTimestampNow();
    const RemovedEntities& entities = theOperator.getEntities();
    foreach(const EntityToDeleteDetails& details, entities) {
        EntityItemPointer theEntity = details.entity;
        // mark it dead first: the simulation's delete hook asserts it, and the renderers' update passes and shape
        // checks skip a dead entity
        theEntity->die();
        if (getIsServer()) {
            // the list of deletes lasts only until every client has been told; a tombstone outlasts it, for late edits
            addTombstone(theEntity->getEntityItemID(), deletedAt);
            // set up the deleted entities ID
            QWriteLocker recentlyDeletedEntitiesLocker(&_recentlyDeletedEntitiesLock);
            _recentlyDeletedEntityItemIDs.insert(deletedAt, theEntity->getEntityItemID());
        } else {
            theEntity->forEachDescendant([&](SpatiallyNestablePointer child) {
                if (child->getNestableType() == NestableType::Avatar) {
                    child->setParentID(QUuid());
                }
            });

            // on the client side, we also remember that we deleted this entity, we don't care about the time
            trackDeletedEntity(theEntity->getEntityItemID());

            int32_t spaceIndex = theEntity->getSpaceIndex();
            if (spaceIndex != -1) {
                // stale spaceIndices will be freed later
                _staleProxies.push_back(spaceIndex);
            }
        }
        if (theEntity->isSimulated()) {
            _simulation->prepareEntityForDelete(theEntity);
        }
    }
}

class RayArgs {
public:
    // Inputs
    glm::vec3 origin;
    glm::vec3 direction;
    glm::vec3 invDirection;
    const QVector<EntityItemID>& entityIdsToInclude;
    const QVector<EntityItemID>& entityIdsToDiscard;
    PickFilter searchFilter;

    // Outputs
    OctreeElementPointer& element;
    float& distance;
    BoxFace& face;
    glm::vec3& surfaceNormal;
    QVariantMap& extraInfo;
    EntityItemID entityID;
};

bool evalRayIntersectionOp(const OctreeElementPointer& element, void* extraData) {
    RayArgs* args = static_cast<RayArgs*>(extraData);
    bool keepSearching = true;
    EntityTreeElementPointer entityTreeElementPointer = std::static_pointer_cast<EntityTreeElement>(element);
    EntityItemID entityID = entityTreeElementPointer->evalRayIntersection(args->origin, args->direction,
        args->element, args->distance, args->face, args->surfaceNormal, args->entityIdsToInclude,
        args->entityIdsToDiscard, args->searchFilter, args->extraInfo);
    if (!entityID.isNull()) {
        args->entityID = entityID;
        // We recurse OctreeElements in order, so if we hit something, we can stop immediately
        keepSearching = false;
    }
    return keepSearching;
}

float evalRayIntersectionSortingOp(const OctreeElementPointer& element, void* extraData) {
    RayArgs* args = static_cast<RayArgs*>(extraData);
    EntityTreeElementPointer entityTreeElementPointer = std::static_pointer_cast<EntityTreeElement>(element);
    float distance = FLT_MAX;
    // If origin is inside the cube, always check this element first
    if (entityTreeElementPointer->getAACube().contains(args->origin)) {
        distance = 0.0f;
    } else {
        float boundDistance = FLT_MAX;
        BoxFace face;
        glm::vec3 surfaceNormal;
        if (entityTreeElementPointer->getAACube().findRayIntersection(args->origin, args->direction, args->invDirection, boundDistance, face, surfaceNormal)) {
            // Don't add this cell if it's already farther than our best distance so far
            if (boundDistance < args->distance) {
                distance = boundDistance;
            }
        }
    }
    return distance;
}

EntityItemID EntityTree::evalRayIntersection(const glm::vec3& origin, const glm::vec3& direction,
                                    QVector<EntityItemID> entityIdsToInclude, QVector<EntityItemID> entityIdsToDiscard,
                                    PickFilter searchFilter, OctreeElementPointer& element, float& distance,
                                    BoxFace& face, glm::vec3& surfaceNormal, QVariantMap& extraInfo,
                                    Octree::lockType lockType, bool* accurateResult) {

    // calculate dirReciprocal like this rather than with glm's scalar / vec3 template to avoid NaNs.
    vec3 dirReciprocal = glm::vec3(direction.x == 0.0f ? 0.0f : 1.0f / direction.x,
                                   direction.y == 0.0f ? 0.0f : 1.0f / direction.y,
                                   direction.z == 0.0f ? 0.0f : 1.0f / direction.z);
    RayArgs args = { origin, direction, dirReciprocal, entityIdsToInclude, entityIdsToDiscard,
            searchFilter, element, distance, face, surfaceNormal, extraInfo, EntityItemID() };
    distance = FLT_MAX;

    bool requireLock = lockType == Octree::Lock;
    bool lockResult = withReadLock([&]{
        recurseTreeWithOperationSorted(evalRayIntersectionOp, evalRayIntersectionSortingOp, &args);
    }, requireLock);

    if (accurateResult) {
        *accurateResult = lockResult; // if user asked to accuracy or result, let them know this is accurate
    }

    return args.entityID;
}

class ParabolaArgs {
public:
    // Inputs
    glm::vec3 origin;
    glm::vec3 velocity;
    glm::vec3 acceleration;
    const QVector<EntityItemID>& entityIdsToInclude;
    const QVector<EntityItemID>& entityIdsToDiscard;
    PickFilter searchFilter;

    // Outputs
    OctreeElementPointer& element;
    float& parabolicDistance;
    BoxFace& face;
    glm::vec3& surfaceNormal;
    QVariantMap& extraInfo;
    EntityItemID entityID;
};

bool evalParabolaIntersectionOp(const OctreeElementPointer& element, void* extraData) {
    ParabolaArgs* args = static_cast<ParabolaArgs*>(extraData);
    bool keepSearching = true;
    EntityTreeElementPointer entityTreeElementPointer = std::static_pointer_cast<EntityTreeElement>(element);
    EntityItemID entityID = entityTreeElementPointer->evalParabolaIntersection(args->origin, args->velocity, args->acceleration,
        args->element, args->parabolicDistance, args->face, args->surfaceNormal, args->entityIdsToInclude,
        args->entityIdsToDiscard, args->searchFilter, args->extraInfo);
    if (!entityID.isNull()) {
        args->entityID = entityID;
        // We recurse OctreeElements in order, so if we hit something, we can stop immediately
        keepSearching = false;
    }
    return keepSearching;
}

float evalParabolaIntersectionSortingOp(const OctreeElementPointer& element, void* extraData) {
    ParabolaArgs* args = static_cast<ParabolaArgs*>(extraData);
    EntityTreeElementPointer entityTreeElementPointer = std::static_pointer_cast<EntityTreeElement>(element);
    float distance = FLT_MAX;
    // If origin is inside the cube, always check this element first
    if (entityTreeElementPointer->getAACube().contains(args->origin)) {
        distance = 0.0f;
    } else {
        float boundDistance = FLT_MAX;
        BoxFace face;
        glm::vec3 surfaceNormal;
        if (entityTreeElementPointer->getAACube().findParabolaIntersection(args->origin, args->velocity, args->acceleration, boundDistance, face, surfaceNormal)) {
            // Don't add this cell if it's already farther than our best distance so far
            if (boundDistance < args->parabolicDistance) {
                distance = boundDistance;
            }
        }
    }
    return distance;
}

EntityItemID EntityTree::evalParabolaIntersection(const PickParabola& parabola,
                                    QVector<EntityItemID> entityIdsToInclude, QVector<EntityItemID> entityIdsToDiscard,
                                    PickFilter searchFilter,
                                    OctreeElementPointer& element, glm::vec3& intersection, float& distance, float& parabolicDistance,
                                    BoxFace& face, glm::vec3& surfaceNormal, QVariantMap& extraInfo,
                                    Octree::lockType lockType, bool* accurateResult) {
    ParabolaArgs args = { parabola.origin, parabola.velocity, parabola.acceleration, entityIdsToInclude, entityIdsToDiscard,
        searchFilter, element, parabolicDistance, face, surfaceNormal, extraInfo, EntityItemID() };
    parabolicDistance = FLT_MAX;
    distance = FLT_MAX;

    bool requireLock = lockType == Octree::Lock;
    bool lockResult = withReadLock([&] {
        recurseTreeWithOperationSorted(evalParabolaIntersectionOp, evalParabolaIntersectionSortingOp, &args);
    }, requireLock);

    if (accurateResult) {
        *accurateResult = lockResult; // if user asked to accuracy or result, let them know this is accurate
    }

    if (!args.entityID.isNull()) {
        intersection = parabola.origin + parabola.velocity * parabolicDistance + 0.5f * parabola.acceleration * parabolicDistance * parabolicDistance;
        distance = glm::distance(intersection, parabola.origin);
    }

    return args.entityID;
}

class FindClosestEntityArgs {
public:
    // Inputs
    glm::vec3 position;
    float targetRadius;
    PickFilter searchFilter;

    // Outputs
    QUuid closestEntity;
    float closestEntityDistance;
};


bool evalClosestEntityOperation(const OctreeElementPointer& element, void* extraData) {
    FindClosestEntityArgs* args = static_cast<FindClosestEntityArgs*>(extraData);
    EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);

    glm::vec3 penetration;
    bool sphereIntersection = entityTreeElement->getAACube().findSpherePenetration(args->position, args->targetRadius, penetration);

    // If this entityTreeElement contains the point, then search it...
    if (sphereIntersection) {
        float closestDistanceSquared = FLT_MAX;
        QUuid thisClosestEntity = entityTreeElement->evalClosetEntity(args->position, args->searchFilter, closestDistanceSquared);

        // we may have gotten NULL back, meaning no entity was available
        if (!thisClosestEntity.isNull()) {
            float distanceFromPointToEntity = glm::sqrt(closestDistanceSquared);

            // If we're within our target radius
            if (distanceFromPointToEntity <= args->targetRadius) {
                // we are closer than anything else we've found
                if (distanceFromPointToEntity < args->closestEntityDistance) {
                    args->closestEntity = thisClosestEntity;
                    args->closestEntityDistance = distanceFromPointToEntity;
                }
            }
        }

        // we should be able to optimize this...
        return true; // keep searching in case children have closer entities
    }

    // if this element doesn't contain the point, then none of its children can contain the point, so stop searching
    return false;
}

// NOTE: assumes caller has handled locking
QUuid EntityTree::evalClosestEntity(const glm::vec3& position, float targetRadius, PickFilter searchFilter) {
    FindClosestEntityArgs args = { position, targetRadius, searchFilter, QUuid(), FLT_MAX };
    recurseTreeWithOperation(evalClosestEntityOperation, &args);
    return args.closestEntity;
}

class FindEntitiesInSphereArgs {
public:
    // Inputs
    glm::vec3 position;
    float targetRadius;
    PickFilter searchFilter;

    // Outputs
    QVector<QUuid> entities;
};

bool evalInSphereOperation(const OctreeElementPointer& element, void* extraData) {
    FindEntitiesInSphereArgs* args = static_cast<FindEntitiesInSphereArgs*>(extraData);
    glm::vec3 penetration;
    bool sphereIntersection = element->getAACube().findSpherePenetration(args->position, args->targetRadius, penetration);

    // If this element contains the point, then search it...
    if (sphereIntersection) {
        EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
        entityTreeElement->evalEntitiesInSphere(args->position, args->targetRadius, args->searchFilter, args->entities);
        return true; // keep searching in case children have closer entities
    }

    // if this element doesn't contain the point, then none of it's children can contain the point, so stop searching
    return false;
}

// NOTE: assumes caller has handled locking
void EntityTree::evalEntitiesInSphere(const glm::vec3& center, float radius, PickFilter searchFilter, QVector<QUuid>& foundEntities) {
    FindEntitiesInSphereArgs args = { center, radius, searchFilter, QVector<QUuid>() };
    recurseTreeWithOperation(evalInSphereOperation, &args);
    foundEntities.swap(args.entities);
}

class FindEntitiesInSphereWithTypeArgs {
public:
    // Inputs
    glm::vec3 position;
    float targetRadius;
    EntityTypes::EntityType type;
    PickFilter searchFilter;

    // Outputs
    QVector<QUuid> entities;
};

bool evalInSphereWithTypeOperation(const OctreeElementPointer& element, void* extraData) {
    FindEntitiesInSphereWithTypeArgs* args = static_cast<FindEntitiesInSphereWithTypeArgs*>(extraData);
    glm::vec3 penetration;
    bool sphereIntersection = element->getAACube().findSpherePenetration(args->position, args->targetRadius, penetration);

    // If this element contains the point, then search it...
    if (sphereIntersection) {
        EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
        entityTreeElement->evalEntitiesInSphereWithType(args->position, args->targetRadius, args->type, args->searchFilter, args->entities);
        return true; // keep searching in case children have closer entities
    }

    // if this element doesn't contain the point, then none of it's children can contain the point, so stop searching
    return false;
}

// NOTE: assumes caller has handled locking
void EntityTree::evalEntitiesInSphereWithType(const glm::vec3& center, float radius, EntityTypes::EntityType type, PickFilter searchFilter, QVector<QUuid>& foundEntities) {
    FindEntitiesInSphereWithTypeArgs args = { center, radius, type, searchFilter, QVector<QUuid>() };
    recurseTreeWithOperation(evalInSphereWithTypeOperation, &args);
    foundEntities.swap(args.entities);
}

class FindEntitiesInSphereWithNameArgs {
public:
    // Inputs
    glm::vec3 position;
    float targetRadius;
    QString name;
    bool caseSensitive;
    PickFilter searchFilter;

    // Outputs
    QVector<QUuid> entities;
};

bool evalInSphereWithNameOperation(const OctreeElementPointer& element, void* extraData) {
    FindEntitiesInSphereWithNameArgs* args = static_cast<FindEntitiesInSphereWithNameArgs*>(extraData);
    glm::vec3 penetration;
    bool sphereIntersection = element->getAACube().findSpherePenetration(args->position, args->targetRadius, penetration);

    // If this element contains the point, then search it...
    if (sphereIntersection) {
        EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
        entityTreeElement->evalEntitiesInSphereWithName(args->position, args->targetRadius, args->name, args->caseSensitive, args->searchFilter, args->entities);
        return true; // keep searching in case children have closer entities
    }

    // if this element doesn't contain the point, then none of it's children can contain the point, so stop searching
    return false;
}

// NOTE: assumes caller has handled locking
void EntityTree::evalEntitiesInSphereWithName(const glm::vec3& center, float radius, const QString& name, bool caseSensitive, PickFilter searchFilter, QVector<QUuid>& foundEntities) {
    FindEntitiesInSphereWithNameArgs args = { center, radius, name, caseSensitive, searchFilter, QVector<QUuid>() };
    recurseTreeWithOperation(evalInSphereWithNameOperation, &args);
    foundEntities.swap(args.entities);
}

class FindEntitiesInCubeArgs {
public:
    // Inputs
    AACube cube;
    PickFilter searchFilter;

    // Outputs
    QVector<QUuid> entities;
};

bool findInCubeOperation(const OctreeElementPointer& element, void* extraData) {
    FindEntitiesInCubeArgs* args = static_cast<FindEntitiesInCubeArgs*>(extraData);
    if (element->getAACube().touches(args->cube)) {
        EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
        entityTreeElement->evalEntitiesInCube(args->cube, args->searchFilter, args->entities);
        return true;
    }
    return false;
}

// NOTE: assumes caller has handled locking
void EntityTree::evalEntitiesInCube(const AACube& cube, PickFilter searchFilter, QVector<QUuid>& foundEntities) {
    FindEntitiesInCubeArgs args { cube, searchFilter, QVector<QUuid>() };
    recurseTreeWithOperation(findInCubeOperation, &args);
    foundEntities.swap(args.entities);
}

class FindEntitiesInBoxArgs {
public:
    // Inputs
    AABox box;
    PickFilter searchFilter;

    // Outputs
    QVector<QUuid> entities;
};

bool findInBoxOperation(const OctreeElementPointer& element, void* extraData) {
    FindEntitiesInBoxArgs* args = static_cast<FindEntitiesInBoxArgs*>(extraData);
    if (element->getAACube().touches(args->box)) {
        EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
        entityTreeElement->evalEntitiesInBox(args->box, args->searchFilter, args->entities);
        return true;
    }
    return false;
}

// NOTE: assumes caller has handled locking
void EntityTree::evalEntitiesInBox(const AABox& box, PickFilter searchFilter, QVector<QUuid>& foundEntities) {
    FindEntitiesInBoxArgs args { box, searchFilter, QVector<QUuid>() };
    // NOTE: This should use recursion, since this is a spatial operation
    recurseTreeWithOperation(findInBoxOperation, &args);
    // swap the two lists of entity pointers instead of copy
    foundEntities.swap(args.entities);
}

class FindEntitiesInFrustumArgs {
public:
    // Inputs
    ViewFrustum frustum;
    PickFilter searchFilter;

    // Outputs
    QVector<QUuid> entities;
};

bool findInFrustumOperation(const OctreeElementPointer& element, void* extraData) {
    FindEntitiesInFrustumArgs* args = static_cast<FindEntitiesInFrustumArgs*>(extraData);
    if (element->isInView(args->frustum)) {
        EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
        entityTreeElement->evalEntitiesInFrustum(args->frustum, args->searchFilter, args->entities);
        return true;
    }
    return false;
}

// NOTE: assumes caller has handled locking
void EntityTree::evalEntitiesInFrustum(const ViewFrustum& frustum, PickFilter searchFilter, QVector<QUuid>& foundEntities) {
    FindEntitiesInFrustumArgs args = { frustum, searchFilter, QVector<QUuid>() };
    // NOTE: This should use recursion, since this is a spatial operation
    recurseTreeWithOperation(findInFrustumOperation, &args);
    // swap the two lists of entity pointers instead of copy
    foundEntities.swap(args.entities);
}

namespace {
// the longest chain of entity parents walked looking for one at its lifetime's end: the engine's own parenting limit
// (SpatiallyNestable.cpp's MAX_PARENTING_CHAIN_SIZE), past which a place can't be worked out anyway
const int MAX_DEAD_ANCESTOR_WALK = 30;
}

// True: `entity` is at its lifetime's end, or an entity among its ancestors is, so it waits to go (or to be set down)
// with that one: it takes no new children (updateEntity, processEditPacketData). The walk goes up the entity parents
// this tree holds; no parent, an avatar or a parent this tree doesn't hold ends it. A chain longer than
// MAX_DEAD_ANCESTOR_WALK counts as at its end (refused). An outliving child of a dead entity is refused too until it
// is set down, a few frames: it isn't told apart. The caller holds the tree's lock.
bool EntityTree::isDeadOrHasDeadAncestor(const EntityItemPointer& entity) const {
    EntityItemPointer at = entity;
    for (int depth = 0; at; depth++) {
        if (at->isDead()) {
            return true;
        }
        const QUuid parentID = at->getParentID();
        if (parentID.isNull()) {
            return false;
        }
        if (depth >= MAX_DEAD_ANCESTOR_WALK) {
            return true;   // longer than the engine's parenting limit, or a loop
        }
        at = findEntityByID(parentID);   // none for an avatar or a parent this tree doesn't hold
    }
    return false;
}

// True: a new parent an edit or add names takes no children. One this tree holds: at its lifetime's end or under one
// (isDeadOrHasDeadAncestor). One it doesn't: only if this server deleted it within the tombstones' time; an avatar, or
// an id it never held, is left to the rules as before. The caller holds the tree's lock.
bool EntityTree::parentTakesNoChildren(const QUuid& parentID) const {
    EntityItemPointer namedParent = findEntityByID(parentID);
    return namedParent ? isDeadOrHasDeadAncestor(namedParent) : hasTombstone(parentID);
}

namespace {

// the most entities the count looks at below the one it counts for; past it, it counts as past the limit
const int MAX_CHAIN_LOOKS = 20000;

// The volume an app's simulation counts as inside a moving frame, in the frame's own terms: the frame's own volume
// when it has one, else its box with 3 m of headroom. The same as EntityMotionState::getFrameVolume (libraries/physics),
// kept in step with it by hand.
void frameVolumeOf(const EntityItemPointer& frame, glm::vec3& minCorner, glm::vec3& maxCorner) {
    if (frame->getFrameVolume(minCorner, maxCorner)) {
        return;
    }
    const glm::vec3 HEADROOM(0.0f, 3.0f, 0.0f);
    glm::vec3 dimensions = frame->getScaledDimensions();
    glm::vec3 registration = frame->getRegistrationPoint();
    minCorner = -registration * dimensions;
    maxCorner = (glm::vec3(1.0f) - registration) * dimensions + HEADROOM;
}

} // namespace

// True: the update is the one an app's simulation sends when the entity it simulates enters a moving frame
// (PhysicalEntitySimulation): the frame named as the parent once, the place already in the frame's terms. Only from
// whoever simulates the entity, or takes it up in this very update; and only with the place inside the frame's volume,
// grown by a margin for the time between the crossing and the update's send at speed. The caller holds the tree's
// lock and has checked the update is a simulation update.
bool EntityTree::isFrameCrossing(const SharedNodePointer& senderNode, const EntityItemPointer& entity,
                                 const EntityItemProperties& properties, const EntityItemPointer& frame) const {
    if (!senderNode || !entity || !frame || !frame->isFrame() || !properties.positionChanged()) {
        return false;
    }
    QUuid sender = senderNode->getUUID();
    QUuid simulator = entity->getSimulatorID();
    bool simulates = simulator == sender || (simulator.isNull() && properties.simulationOwnerChanged() &&
                                             properties.getSimulationOwner().getID() == sender);
    if (!simulates) {
        return false;
    }
    const float CROSSING_MARGIN = 1.0f;   // m, on every side
    glm::vec3 minCorner, maxCorner;
    frameVolumeOf(frame, minCorner, maxCorner);
    glm::vec3 place = properties.getPosition();
    // a place that isn't a number compares false: no crossing
    return glm::all(glm::greaterThanEqual(place, minCorner - glm::vec3(CROSSING_MARGIN))) &&
        glm::all(glm::lessThanEqual(place, maxCorner + glm::vec3(CROSSING_MARGIN)));
}

// The links in the longest chain through the entity `entityID` (`entity`; null for an add) if it hung under
// `parentID`: those above the parent (a lookup in the id map each; a counted walk, so a loop already in the tree ends
// it), the new link, and the deepest chain below the entity. Below, an entity's children are those linked to it and
// those the server holds aside for its id (_childrenOfAvatars: an entity whose parent, or an ancestor of it, the
// server hadn't got when its pass looked), which every app links as soon as it has that parent. On the server each
// pass empties the fix-up list (fixupNeedsParentFixups: every entry is linked or held aside), and a pass runs at every
// add (postAddEntity) and every frame (preUpdate), so only parent changes made since the last of those wait in it; a
// pass runs here first when one does, as an add's would. The count stops once it is over MAX_CHAIN_LINKS, and counts
// as over it past MAX_CHAIN_LOOKS entities below. The caller holds the tree's lock for writing.
int EntityTree::chainLinksUnder(const QUuid& parentID, const EntityItemID& entityID, const EntityItemPointer& entity) {
    int links = 1;
    EntityItemPointer above = findEntityByID(parentID);
    while (above && links <= MAX_CHAIN_LINKS) {
        QUuid next = above->getParentID();
        if (next.isNull()) {
            break;
        }
        links++;
        above = findEntityByID(next);
    }
    if (links > MAX_CHAIN_LINKS) {
        return links;
    }
    if (getIsServer()) {
        bool waiting = false;
        {
            QReadLocker locker(&_needsParentFixupLock);
            waiting = !_needsParentFixup.isEmpty();
        }
        if (waiting) {
            fixupNeedsParentFixups();
        }
    }
    // depth first with an explicit stack; each entity once, and a child past the limit ends the walk. A linked child is
    // the node's own and is taken as it is; an id held aside is looked up. The map held aside is looked in only when it
    // holds anything (its lock taken and let go per node, never held across the rest)
    bool anyHeldAside = false;
    {
        std::lock_guard<std::mutex> lock(_childrenOfAvatarsLock);
        anyHeldAside = !_childrenOfAvatars.isEmpty();
    }
    struct Visit {
        QUuid id;
        SpatiallyNestablePointer node;
        int depth;
    };
    int deepest = 0;
    int looked = 0;
    std::unordered_set<QUuid> seen;
    seen.reserve(64);
    seen.insert(entityID);
    std::vector<Visit> toVisit { { entityID, entity, 0 } };
    std::vector<QUuid> heldAside;
    while (!toVisit.empty()) {
        Visit visiting = toVisit.back();
        toVisit.pop_back();
        deepest = std::max(deepest, visiting.depth);
        int childDepth = visiting.depth + 1;
        bool pastTheLimit = false;
        if (visiting.node) {
            visiting.node->forEachChild([&](const SpatiallyNestablePointer& child) {
                QUuid childID = child->getID();
                if (pastTheLimit || !seen.insert(childID).second) {
                    return;
                }
                if (links + childDepth > MAX_CHAIN_LINKS || ++looked > MAX_CHAIN_LOOKS) {
                    pastTheLimit = true;
                    return;
                }
                toVisit.push_back({ childID, child, childDepth });
            });
        }
        if (pastTheLimit) {
            return MAX_CHAIN_LINKS + 1;
        }
        if (!anyHeldAside) {
            continue;
        }
        heldAside.clear();
        {
            std::lock_guard<std::mutex> lock(_childrenOfAvatarsLock);
            auto found = _childrenOfAvatars.constFind(visiting.id);
            if (found != _childrenOfAvatars.constEnd()) {
                for (const auto& id : found.value()) {
                    heldAside.push_back(id);
                }
            }
        }
        for (const auto& childID : heldAside) {
            // through the id map: an id it doesn't hold (deleted since), or whose entity names another parent now, is
            // no child here and is skipped
            EntityItemPointer child = findEntityByID(childID);
            if (!child || child->getParentID() != visiting.id || !seen.insert(childID).second) {
                continue;
            }
            if (links + childDepth > MAX_CHAIN_LINKS || ++looked > MAX_CHAIN_LOOKS) {
                return MAX_CHAIN_LINKS + 1;
            }
            toVisit.push_back({ childID, child, childDepth });
        }
    }
    return links + deepest;
}

bool EntityTree::hasTombstone(const QUuid& id) const {
    auto found = _tombstones.constFind(id);
    return found != _tombstones.constEnd() && found.value() + TOMBSTONE_USECS > usecTimestampNow();
}

// a delete on the server (processRemovedEntities), the tree write-locked: tombstones past their time, and the oldest
// over the cap, are forgotten first (one past its time but not yet forgotten counts as none: hasTombstone)
void EntityTree::addTombstone(const QUuid& id, quint64 at) {
    while (!_tombstoneOrder.empty() && (_tombstoneOrder.size() >= MAX_TOMBSTONES ||
                                        _tombstoneOrder.front().first + TOMBSTONE_USECS <= at)) {
        const auto& oldest = _tombstoneOrder.front();
        auto found = _tombstones.find(oldest.second);
        if (found != _tombstones.end() && found.value() == oldest.first) {
            _tombstones.erase(found);   // not a newer one for the same id (deleted, added back, deleted again)
        }
        _tombstoneOrder.pop_front();
    }
    _tombstones.insert(id, at);
    _tombstoneOrder.emplace_back(at, id);
}

EntityItemPointer EntityTree::findEntityByID(const QUuid& id) const {
    EntityItemID entityID(id);
    return findEntityByEntityItemID(entityID);
}

EntityItemPointer EntityTree::findEntityByEntityItemID(const EntityItemID& entityID) const {
    EntityItemPointer foundEntity = nullptr;
    {
        QReadLocker locker(&_entityMapLock);
        foundEntity = _entityMap.value(entityID);
    }
    if (foundEntity && !foundEntity->getElement()) {
        // special case to maintain legacy behavior:
        // if the entity is in the map but not in the tree
        // then pretend the entity doesn't exist
        return EntityItemPointer(nullptr);
    } else {
        return foundEntity;
    }
}

void EntityTree::fixupTerseEditLogging(EntityItemProperties& properties, QList<QString>& changedProperties) {
    static quint64 lastTerseLog = 0;
    quint64 now = usecTimestampNow();

    if (now - lastTerseLog > USECS_PER_SECOND) {
        qCDebug(entities) << "-------------------------";
    }
    lastTerseLog = now;

    if (properties.simulationOwnerChanged()) {
        int simIndex = changedProperties.indexOf("simulationOwner");
        if (simIndex >= 0) {
            SimulationOwner simOwner = properties.getSimulationOwner();
            changedProperties[simIndex] = QString("simulationOwner:") + QString::number((int)simOwner.getPriority());
        }
    }

    if (properties.velocityChanged()) {
        int index = changedProperties.indexOf("velocity");
        if (index >= 0) {
            glm::vec3 value = properties.getVelocity();
            changedProperties[index] = QString("velocity:") +
                QString::number((int)value.x) + "," +
                QString::number((int)value.y) + "," +
                QString::number((int)value.z);
        }
    }

    if (properties.gravityChanged()) {
        int index = changedProperties.indexOf("gravity");
        if (index >= 0) {
            glm::vec3 value = properties.getGravity();
            QString changeHint = "0";
            if (value.x + value.y + value.z > 0) {
                changeHint = "+";
            } else if (value.x + value.y + value.z < 0) {
                changeHint = "-";
            }
            changedProperties[index] = QString("gravity:") + changeHint;
        }
    }

    if (properties.actionDataChanged()) {
        int index = changedProperties.indexOf("actionData");
        if (index >= 0) {
            QByteArray value = properties.getActionData();
            QString changeHint = serializedDynamicsToDebugString(value);
            changedProperties[index] = QString("actionData:") + changeHint;
        }
    }

    if (properties.collisionlessChanged()) {
        int index = changedProperties.indexOf("collisionless");
        if (index >= 0) {
            bool value = properties.getCollisionless();
            QString changeHint = "0";
            if (value) {
                changeHint = "1";
            }
            changedProperties[index] = QString("collisionless:") + changeHint;
        }
    }

    if (properties.dynamicChanged()) {
        int index = changedProperties.indexOf("dynamic");
        if (index >= 0) {
            bool value = properties.getDynamic();
            QString changeHint = "0";
            if (value) {
                changeHint = "1";
            }
            changedProperties[index] = QString("dynamic:") + changeHint;
        }
    }

    if (properties.lockedChanged()) {
        int index = changedProperties.indexOf("locked");
        if (index >= 0) {
            bool value = properties.getLocked();
            QString changeHint = "0";
            if (value) {
                changeHint = "1";
            }
            changedProperties[index] = QString("locked:") + changeHint;
        }
    }

    if (properties.userDataChanged()) {
        int index = changedProperties.indexOf("userData");
        if (index >= 0) {
            QString changeHint = properties.getUserData();
            changedProperties[index] = QString("userData:") + changeHint;
        }
    }

    if (properties.privateUserDataChanged()) {
        int index = changedProperties.indexOf("privateUserData");
        if (index >= 0) {
            QString changeHint = properties.getPrivateUserData();
            changedProperties[index] = QString("privateUserData:") + changeHint;
        }
    }

    if (properties.parentJointIndexChanged()) {
        int index = changedProperties.indexOf("parentJointIndex");
        if (index >= 0) {
            quint16 value = properties.getParentJointIndex();
            changedProperties[index] = QString("parentJointIndex:") + QString::number((int)value);
        }
    }
    if (properties.parentIDChanged()) {
        int index = changedProperties.indexOf("parentID");
        if (index >= 0) {
            QUuid value = properties.getParentID();
            changedProperties[index] = QString("parentID:") + value.toString();
        }
    }

    if (properties.jointRotationsSetChanged()) {
        int index = changedProperties.indexOf("jointRotationsSet");
        if (index >= 0) {
            auto value = properties.getJointRotationsSet().size();
            changedProperties[index] = QString("jointRotationsSet:") + QString::number((int)value);
        }
    }
    if (properties.jointRotationsChanged()) {
        int index = changedProperties.indexOf("jointRotations");
        if (index >= 0) {
            auto value = properties.getJointRotations().size();
            changedProperties[index] = QString("jointRotations:") + QString::number((int)value);
        }
    }
    if (properties.jointTranslationsSetChanged()) {
        int index = changedProperties.indexOf("jointTranslationsSet");
        if (index >= 0) {
            auto value = properties.getJointTranslationsSet().size();
            changedProperties[index] = QString("jointTranslationsSet:") + QString::number((int)value);
        }
    }
    if (properties.jointTranslationsChanged()) {
        int index = changedProperties.indexOf("jointTranslations");
        if (index >= 0) {
            auto value = properties.getJointTranslations().size();
            changedProperties[index] = QString("jointTranslations:") + QString::number((int)value);
        }
    }
    if (properties.queryAACubeChanged()) {
        int index = changedProperties.indexOf("queryAACube");
        glm::vec3 center = properties.getQueryAACube().calcCenter();
        changedProperties[index] = QString("queryAACube:") +
            QString::number((int)center.x) + "," +
            QString::number((int)center.y) + "," +
            QString::number((int)center.z) + "/" +
            QString::number(properties.getQueryAACube().getDimensions().x);
    }
    if (properties.positionChanged()) {
        int index = changedProperties.indexOf("position");
        glm::vec3 pos = properties.getPosition();
        changedProperties[index] = QString("position:") +
            QString::number((int)pos.x) + "," +
            QString::number((int)pos.y) + "," +
            QString::number((int)pos.z);
    }
    if (properties.lifetimeChanged()) {
        int index = changedProperties.indexOf("lifetime");
        if (index >= 0) {
            float value = properties.getLifetime();
            changedProperties[index] = QString("lifetime:") + QString::number((int)value);
        }
    }
}


bool EntityTree::filterProperties(const EntityItemPointer& existingEntity, EntityItemProperties& propertiesIn, EntityItemProperties& propertiesOut, bool& wasChanged, FilterType filterType) const {
    bool accepted = true;
    auto entityEditFilters = DependencyManager::get<EntityEditFilters>();
    if (entityEditFilters) {
        auto position = existingEntity ? existingEntity->getWorldPosition() : propertiesIn.getPosition();
        auto entityID = existingEntity ? existingEntity->getEntityItemID() : EntityItemID();
        accepted = entityEditFilters->filter(position, propertiesIn, propertiesOut, wasChanged, filterType, entityID, existingEntity);
    }

    return accepted;
}

void EntityTree::bumpTimestamp(EntityItemProperties& properties) { //fixme put class/header
    const quint64 LAST_EDITED_SERVERSIDE_BUMP = 1; // usec
    // also bump up the lastEdited time of the properties so that the interface that created this edit
    // will accept our adjustment to lifetime back into its own entity-tree.
    if (properties.getLastEdited() == UNKNOWN_CREATED_TIME) {
        properties.setLastEdited(usecTimestampNow());
    }
    properties.setLastEdited(properties.getLastEdited() + LAST_EDITED_SERVERSIDE_BUMP);
}

bool EntityTree::isScriptInWhitelist(const QString& scriptProperty) {

    // grab a URL representation of the entity script so we can check the host for this script
    auto entityScriptURL = QUrl::fromUserInput(scriptProperty);

    for (const auto& whiteListedPrefix : _entityScriptSourceWhitelist) {
        auto whiteListURL = QUrl::fromUserInput(whiteListedPrefix);

        // check if this script URL matches the whitelist domain and, optionally, is beneath the path
        if (entityScriptURL.host().compare(whiteListURL.host(), Qt::CaseInsensitive) == 0 &&
            entityScriptURL.path().startsWith(whiteListURL.path(), Qt::CaseInsensitive)) {
            return true;
        }
    }

    return false;
}

// NOTE: Caller must lock the tree before calling this.
int EntityTree::processEditPacketData(ReceivedMessage& message, const unsigned char* editData, int maxLength,
                                     const SharedNodePointer& senderNode) {
    if (!getIsServer()) {
        qCWarning(entities) << "EntityTree::processEditPacketData() should only be called on a server tree.";
        return 0;
    }

    int processedBytes = 0;
    bool isAdd = false;
    bool isClone = false;
    // we handle these types of "edit" packets
    switch (message.getType()) {
        case PacketType::EntityErase: {
            QByteArray dataByteArray = QByteArray::fromRawData(reinterpret_cast<const char*>(editData), maxLength);
            processedBytes = processEraseMessageDetails(dataByteArray, senderNode);
            break;
        }

        case PacketType::EntityClone:
            isClone = true; // fall through to next case
            // FALLTHRU
        case PacketType::EntityAdd:
            isAdd = true;  // fall through to next case
            // FALLTHRU
        case PacketType::EntityPhysics:
        case PacketType::EntityEdit: {
            quint64 startDecode = 0, endDecode = 0;
            quint64 startLookup = 0, endLookup = 0;
            quint64 startUpdate = 0, endUpdate = 0;
            quint64 startCreate = 0, endCreate = 0;
            quint64 startFilter = 0, endFilter = 0;
            quint64 startLogging = 0, endLogging = 0;

            bool suppressDisallowedClientScript = false;
            bool suppressDisallowedServerScript = false;
            bool suppressDisallowedPrivateUserData = false;
            bool suppressWebAddress = false;
            bool suppressScriptAddress = false;
            bool isPhysics = message.getType() == PacketType::EntityPhysics;

            _totalEditMessages++;

            EntityItemID entityItemID;
            EntityItemProperties properties;
            startDecode = usecTimestampNow();

            bool validEditPacket = false;
            EntityItemID entityIDToClone;
            EntityItemPointer entityToClone;
            if (isClone) {
                QByteArray buffer = QByteArray::fromRawData(reinterpret_cast<const char*>(editData), maxLength);
                validEditPacket = EntityItemProperties::decodeCloneEntityMessage(buffer, processedBytes, entityIDToClone, entityItemID);
                if (!validEditPacket) {
                    processedBytes = maxLength;   // as for an edit below: the rest of the packet isn't read
                }
                if (validEditPacket) {
                    entityToClone = findEntityByEntityItemID(entityIDToClone);
                    if (entityToClone) {
                        properties = entityToClone->getProperties();
                    }
                }
            } else {
                validEditPacket = EntityItemProperties::decodeEntityEditPacket(editData, maxLength, processedBytes, entityItemID, properties);
                if (!validEditPacket) {
                    if (EntityItemProperties::lastEditReadWholeButNotFinite()) {
                        // a number that isn't finite: the reader went on to the edit's end and applied nothing of
                        // it, so this edit alone is refused and the next one in the packet is read (processedBytes
                        // is this edit's own length)
                        countRefusedEdit(senderNode, true);
                    } else {
                        // an edit that can't be read ends its packet: where a next edit would begin isn't known (the
                        // reader stopped inside this one), so the bytes after it are never read as an edit of their own
                        processedBytes = maxLength;
                        countRefusedEdit(senderNode, false);
                    }
                }
            }

            endDecode = usecTimestampNow();
            // a time is never ahead of this server's clock: one ahead (a sender's clock-offset error) is taken as
            // now, from every sender
            if (properties.getLastEdited() > endDecode) {
                const uint64_t lead = properties.getLastEdited() - endDecode;
                _editsStampedAhead++;
                uint64_t largest = _largestStampLeadUsec;
                while (lead > largest && !_largestStampLeadUsec.compare_exchange_weak(largest, lead)) {
                }
                properties.setLastEdited(endDecode);
            }

            EntityItemPointer existingEntity;
            if (!isAdd) {
                // search for the entity by EntityItemID
                startLookup = usecTimestampNow();
                existingEntity = findEntityByEntityItemID(entityItemID);
                endLookup = usecTimestampNow();
                if (!existingEntity) {
                    // this is not an add-entity operation, and we don't know about the identified entity.
                    validEditPacket = false;
                }
            }

            // A property too big for one stream packet could never be streamed to anyone else. An add or an edit
            // carrying one is refused; a refused edit is sent back, so the sender's client drops what it tried, as
            // for the refusals below. Only an edit at least streamCheckSize() long can carry one, so nothing shorter
            // (a vehicle's motion, say) is measured.
            // Only for a sender whose add or edit would go through: anyone else's is refused (an add) or kept to
            // simulation properties (an edit) further on, so it needn't cost a stand-in, a warning slot or a send-back.
            // As the add's rights check below, and updateEntity's for an edit.
            auto senderMayWrite = [&] {
                if (!senderNode) {
                    return true;
                }
                if (senderNode->isAllowedEditor()) {
                    return true;
                }
                if (isAdd) {
                    // a certificate counts only for an editor (it is dropped below for anyone else), so this is the
                    // uncertified rule
                    return senderNode->getCanRez() || senderNode->getCanRezTmp();
                }
                // a locked entity takes the right to change locks
                return senderMayChange(senderNode, existingEntity) && !existingEntity->getLocked();
            };
            if (validEditPacket && !isClone && processedBytes >= streamCheckSize() && senderMayWrite()) {
                EntityTypes::EntityType type = isAdd ? properties.getType() : existingEntity->getType();
                // a stand-in of the same type, with a new id: the stream's own encoder measures it, and nothing else sees it
                EntityItemPointer probe = EntityTypes::constructEntityItem(type, QUuid::createUuid(), properties);
                _streamChecksRun++;
                EntityPropertyFlags tooBig;
                if (probe) {
                    tooBig = probe->propertiesTooBigToStream(properties.getChangedProperties(), STREAM_HEADER_GROWTH, true);
                }
                if (!tooBig.isEmpty()) {
                    warnTooBigToStream(*probe, tooBig, entityItemID, isAdd, senderNode);
                    if (isAdd) {
                        // tell the client that sent it that the entity was not added
                        QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                        _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                    } else if (!isPhysics) {
                        // the sender's copy goes back to the server's even when nothing else near it changes
                        sendBackRefusedTooBigEdit(existingEntity, properties);
                    }
                    validEditPacket = false;
                }
            }

            if (validEditPacket && !_entityScriptSourceWhitelist.isEmpty()) {

                bool wasDeletedBecauseOfClientScript = false;

                // check the client entity script to make sure its URL is in the whitelist
                if (!properties.getScript().isEmpty()) {
                    bool clientScriptPassedWhitelist = isScriptInWhitelist(properties.getScript());

                    if (!clientScriptPassedWhitelist) {
                        if (wantEditLogging()) {
                            qCDebug(entities) << "User [" << senderNode->getUUID()
                                << "] attempting to set entity script not on whitelist, edit rejected";
                        }

                        // If this was an add, we also want to tell the client that sent this edit that the entity was not added.
                        if (isAdd) {
                            QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                            _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                            validEditPacket = false;
                            wasDeletedBecauseOfClientScript = true;
                        } else {
                            suppressDisallowedClientScript = true;
                        }
                    }
                }

                // check all server entity scripts to make sure their URLs are in the whitelist
                if (!properties.getServerScripts().isEmpty()) {
                    bool serverScriptPassedWhitelist = isScriptInWhitelist(properties.getServerScripts());

                    if (!serverScriptPassedWhitelist) {
                        if (wantEditLogging()) {
                            qCDebug(entities) << "User [" << senderNode->getUUID()
                                << "] attempting to set server entity script not on whitelist, edit rejected";
                        }

                        // If this was an add, we also want to tell the client that sent this edit that the entity was not added.
                        if (isAdd) {
                            // Make sure we didn't already need to send back a delete because the client script failed
                            // the whitelist check
                            if (!wasDeletedBecauseOfClientScript) {
                                QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                                _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                                validEditPacket = false;
                            }
                        } else {
                            suppressDisallowedServerScript = true;
                        }
                    }
                }
            }

            if (!properties.getPrivateUserData().isEmpty() && validEditPacket && !senderNode->getCanGetAndSetPrivateUserData()) {
                if (wantEditLogging()) {
                    qCDebug(entities) << "User [" << senderNode->getUUID()
                        << "] is attempting to set private user data but user isn't allowed; edit rejected...";
                }

                // If this was an add, we also want to tell the client that sent this edit that the entity was not added.
                if (isAdd) {
                    QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                    _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                    validEditPacket = false;
                } else {
                    suppressDisallowedPrivateUserData = true;
                }
            }

            // a zone's edit filter runs on the entity server: setting or changing it takes the right to change locks (the
            // domain's owners and editors), as the domain's own filter does
            if (properties.filterURLChanged() && validEditPacket && !senderNode->isAllowedEditor()) {
                qCDebug(entities) << "User [" << senderNode->getUUID()
                    << "] can't change locks, so can't set a zone's edit filter; edit rejected";
                if (isAdd) {
                    // tell the client that sent it that the entity was not added
                    QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                    _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                }
                validEditPacket = false;
            }

            // a Web entity shows a web page on everyone's screen, and nothing else: nobody, owners and script servers too,
            // gives one an address that isn't a web page's
            auto setsNonWebPageAddress = [&] {
                EntityTypes::EntityType type = isAdd ? properties.getType() : existingEntity->getType();
                return (isAdd || properties.sourceUrlChanged()) && type == EntityTypes::Web &&
                    !WebEntityItem::isWebPageUrl(properties.getSourceUrl());
            };
            if (validEditPacket && setsNonWebPageAddress()) {
                qCDebug(entities) << "User [" << (senderNode ? senderNode->getUUID() : QUuid())
                    << "] may not give a Web entity an address that isn't a web page's;" << entityItemID
                    << (isAdd ? "not added" : "kept its address") << properties.getSourceUrl().left(200);
                if (isAdd) {
                    // tell the client that sent it that the entity was not added
                    QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                    _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                    validEditPacket = false;
                } else {
                    suppressWebAddress = true;
                }
            }

            // an entity's script and server scripts hold to the same allow-list as the avatar mixer (ScriptAddressCheck), for
            // everyone, owners and script servers too. An add comes in without a refused one; an edit keeps the entity's own.
            auto refusedScripts = [&](QString& refusal) {
                bool script = (isAdd || properties.scriptChanged()) &&
                    !(refusal = script_address::refusalReason(properties.getScript())).isEmpty();
                QString serverRefusal;
                bool serverScripts = (isAdd || properties.serverScriptsChanged()) &&
                    !(serverRefusal = script_address::refusalReason(properties.getServerScripts())).isEmpty();
                if (!script) {
                    refusal = serverRefusal;
                }
                return std::make_pair(script, serverScripts);
            };
            auto keepScriptsOut = [&](const QString& who) {
                QString refusal;
                auto refused = refusedScripts(refusal);
                if (!refused.first && !refused.second) {
                    return;
                }
                qCDebug(entities) << qUtf8Printable(who) << "may not give entity" << entityItemID << "a script that has" << refusal << ";"
                    << (isAdd ? "added without it" : "kept its own")
                    << (refused.first ? properties.getScript() : properties.getServerScripts()).left(200);
                if (isAdd) {
                    if (refused.first) {
                        properties.setScript(ENTITY_ITEM_DEFAULT_SCRIPT);
                    }
                    if (refused.second) {
                        properties.setServerScripts(ENTITY_ITEM_DEFAULT_SERVER_SCRIPTS);
                    }
                    bumpTimestamp(properties);
                } else {
                    suppressScriptAddress = true;
                }
            };
            if (validEditPacket) {
                keepScriptsOut(QString("User [%1]").arg((senderNode ? senderNode->getUUID() : QUuid()).toString()));
            }

            // What reaches everyone else takes the domain's owners and editors, or the right to make permanent entities. Who
            // may only make temporary ones (a visitor) keeps the rest of an edit (a vehicle's seat, a colour). A clone's
            // properties are the original's, copied here.
            bool suppressScriptsOfVisitor = false;
            bool suppressActionData = false;
            bool onlyTemporaryRights = !isClone && senderNode && !senderNode->isAllowedEditor() &&
                !senderNode->getCanRez() && !senderNode->getCanRezCertified();

            // A new parent, whoever sends it: a LOCKED entity takes new children only from whoever may change locks (the
            // people an edit of it needs; a clone keeps its original's parent, as the builder made it cloneable), and no
            // chain may pass the engine's limit. The carve-outs come first, so the updates of something moving under the
            // parent it has cost one compare: the sender's own avatar, the parent the entity already has. A simulator's
            // update carrying an entity into a moving frame (isFrameCrossing) isn't held to the lock, only to the limit.
            if (validEditPacket && (isAdd || existingEntity) && properties.parentIDChanged() &&
                !properties.getParentID().isNull()) {
                QUuid parentID = properties.getParentID();
                bool ownAvatarOrSameParent = parentID == AVATAR_SELF_ID || (senderNode && parentID == senderNode->getUUID()) ||
                    (existingEntity && parentID == existingEntity->getParentID());
                if (!ownAvatarOrSameParent) {
                    EntityItemPointer parent = findEntityByID(parentID);
                    bool lockedParent = parent && parent->getLocked() && !isClone && senderNode &&
                        !senderNode->isAllowedEditor() &&
                        !(isPhysics && !isAdd && isFrameCrossing(senderNode, existingEntity, properties, parent));
                    if (lockedParent ||
                        chainLinksUnder(parentID, entityItemID, isAdd ? EntityItemPointer() : existingEntity) > MAX_CHAIN_LINKS) {
                        QUuid senderID = senderNode ? senderNode->getUUID() : QUuid();
                        if (isAdd) {
                            qCDebug(entities) << "User [" << senderID << "] may not parent" << entityItemID << "to" << parentID
                                << "; added without a parent";
                            properties.setParentID(UNKNOWN_ENTITY_ID);
                            properties.setParentJointIndex(INVALID_JOINT_INDEX);
                            bumpTimestamp(properties);
                        } else {
                            // refused whole, as the visitor rule below: the place and turn are in the named parent's terms
                            countRefusedParent(isPhysics, senderID);
                            if (!isPhysics) {
                                sendBackRefusedEdit(existingEntity, properties, senderNode);
                            }
                            validEditPacket = false;
                        }
                    }
                }
            }

            // a Web entity shows its page (and runs its script) on everyone's screen, and a zone sets the world around
            // them: a visitor neither makes nor changes one
            if (validEditPacket && onlyTemporaryRights) {
                EntityTypes::EntityType type = isAdd ? properties.getType() : existingEntity->getType();
                if (type == EntityTypes::Web || type == EntityTypes::Zone) {
                    qCDebug(entities) << "User [" << senderNode->getUUID() << "] may not make or change a Web entity or a zone;"
                        << entityItemID << (isAdd ? "not added" : "edit rejected");
                    if (isAdd) {
                        // tell the client that sent it that the entity was not added
                        QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                        _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                    } else if (!isPhysics) {
                        sendBackRefusedEdit(existingEntity, properties, senderNode);
                    }
                    validEditPacket = false;
                }
            }

            if (validEditPacket && onlyTemporaryRights) {
                // an entity's script runs on the client of everyone near it, and its server scripts on the entity script
                // server: a visitor's edit keeps the entity's own
                if (properties.scriptChanged() || properties.scriptTimestampChanged() || properties.serverScriptsChanged()) {
                    qCDebug(entities) << "User [" << senderNode->getUUID() << "] may not change the scripts of" << entityItemID
                        << (isAdd ? "; added without them" : "; kept them");
                    if (isAdd) {
                        properties.setScript(ENTITY_ITEM_DEFAULT_SCRIPT);
                        properties.setScriptTimestamp(ENTITY_ITEM_DEFAULT_SCRIPT_TIMESTAMP);
                        properties.setServerScripts(ENTITY_ITEM_DEFAULT_SERVER_SCRIPTS);
                        bumpTimestamp(properties);
                    } else {
                        suppressScriptsOfVisitor = true;
                    }
                }

                // a visitor parents only to themselves (their avatar) or to an entity they may change: never to someone
                // else's avatar or to what isn't theirs to move. An edit that names the parent the entity already has
                // changes no parent and passes (a grabbable child of a table, moved by a visitor).
                if (properties.parentIDChanged() && !properties.getParentID().isNull()) {
                    QUuid parentID = properties.getParentID();
                    if (parentID == AVATAR_SELF_ID) {
                        // the client's stand-in for its own avatar (it sends its session id): kept as the sender's id, so
                        // it means the sender for everyone, not each viewer
                        properties.setParentID(senderNode->getUUID());
                        bumpTimestamp(properties);
                    } else if (parentID != senderNode->getUUID() &&
                               !(existingEntity && parentID == existingEntity->getParentID())) {
                        EntityItemPointer parent = findEntityByID(parentID);
                        // a simulator's update carrying the entity into a moving frame is taken (isFrameCrossing)
                        if (!parent || (!senderMayChange(senderNode, parent) &&
                                        !(isPhysics && !isAdd && isFrameCrossing(senderNode, existingEntity, properties, parent)))) {
                            if (isAdd) {
                                qCDebug(entities) << "User [" << senderNode->getUUID() << "] may not parent" << entityItemID
                                    << "to" << parentID << "; added without a parent";
                                properties.setParentID(UNKNOWN_ENTITY_ID);
                                properties.setParentJointIndex(INVALID_JOINT_INDEX);
                                bumpTimestamp(properties);
                            } else {
                                // the whole edit is refused: its place, turn and speeds are in the named parent's terms,
                                // so taking only the parent away would apply them in the old parent's (or the world's)
                                // and throw the entity. Counted, not a line each; a simulator's update isn't sent back,
                                // as with its other refusals.
                                countRefusedParent(isPhysics, senderNode->getUUID());
                                if (!isPhysics) {
                                    sendBackRefusedEdit(existingEntity, properties, senderNode);
                                }
                                validEditPacket = false;
                            }
                        }
                    }
                }
            }

            if (validEditPacket && isAdd && !properties.getParentID().isNull()) {
                // a parent at its lifetime's end, or under one, or deleted a moment ago, takes no new children
                // (updateEntity): not added, and the sender is told (a clone's properties are its original's here, so a
                // clone of a child of one too)
                if (parentTakesNoChildren(properties.getParentID())) {
                    countRefusedParent(false, senderNode->getUUID());   // a count in the log, not a line each
                    QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                    _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                    validEditPacket = false;
                }
            }

            // An add, an edit or a simulation update carrying action data (an entity's actions and constraints) that
            // isn't sound (ActionDataCheck.h) changes nothing of the entity's actions: an add is made without, an edit
            // keeps the entity's own (and goes back out later than the sender's, so its app drops what it tried); the
            // rest is taken. Only what an edit carries is judged: a world's load, and an edit carrying none, never meet
            // this (an entity loaded with older bytes keeps them, and its other edits are taken).
            if (validEditPacket && properties.actionDataChanged() && !properties.getActionData().isEmpty()) {
                QString why;
                if (!actionDataIsSound(properties.getActionData(), &why)) {
                    HIFI_FCDEBUG(entities(), "User [" << (senderNode ? senderNode->getUUID() : QUuid())
                        << "] sent action data that isn't sound (" << why << ") for" << entityItemID
                        << (isAdd ? "; added without it" : "; kept its own"));
                    if (isAdd) {
                        properties.setActionData(QByteArray());
                        bumpTimestamp(properties);
                    } else {
                        suppressActionData = true;
                    }
                }
            }

            if (!isClone) {
                if ((isAdd || properties.lifetimeChanged()) &&
                    ((!senderNode->getCanRez() && senderNode->getCanRezTmp()) ||
                    (!senderNode->getCanRezCertified() && senderNode->getCanRezTmpCertified()))) {
                    // this node is only allowed to rez temporary entities.  if need be, cap the lifetime.
                    if (properties.getLifetime() == ENTITY_ITEM_IMMORTAL_LIFETIME ||
                        properties.getLifetime() > _maxTmpEntityLifetime) {
                        properties.setLifetime(_maxTmpEntityLifetime);
                        bumpTimestamp(properties);
                    }
                }

                if (isAdd && properties.getLocked() && !senderNode->isAllowedEditor()) {
                    // if a node can't change locks, don't allow it to create an already-locked entity -- automatically
                    // clear the locked property and allow the unlocked entity to be created.
                    properties.setLocked(false);
                    bumpTimestamp(properties);
                }

                if (isAdd && !properties.getCertificateID().isEmpty() && !senderNode->isAllowedEditor()) {
                    // nobody issues certificates any more, so a new entity's certificate is only a claim: it's dropped, and
                    // the rights for an uncertified entity apply (a world's editors keep theirs, for content they bring in)
                    properties.setCertificateID(QString());
                    bumpTimestamp(properties);
                }
            }

            // If we got a valid edit packet, then it could be a new entity or it could be an update to
            // an existing entity... handle appropriately
            if (validEditPacket) {
                startFilter = usecTimestampNow();
                bool wasChanged = false;
                // Having (un)lock rights bypasses the filter, unless it's a physics result.
                FilterType filterType = isPhysics ? FilterType::Physics : (isAdd ? FilterType::Add : FilterType::Edit);
                //senderNode->getCanRez()

                //bool allowed = (!isPhysics && senderNode->isAllowedEditor()) || filterProperties(existingEntity, properties, properties, wasChanged, filterType);

                bool allowed = (
                    (!isPhysics && senderNode->isAllowedEditor()) ||
                    filterProperties(existingEntity, properties, properties, wasChanged, filterType)
                );
                if (!allowed) {
                    // the update failed and we need to convey that fact to the sender
                    // our method is to re-assert the current properties and bump the lastEdited timestamp
                    auto timestamp = properties.getLastEdited();
                    properties = EntityItemProperties();
                    properties.setLastEdited(timestamp);
                }
                if (!allowed || wasChanged) {
                    bumpTimestamp(properties);
                    // For now, free ownership on any modification.
                    properties.clearSimulationOwner();
                }
                endFilter = usecTimestampNow();

                // what a zone's edit filter returned holds to the same rule
                if (allowed && !suppressWebAddress && setsNonWebPageAddress()) {
                    qCDebug(entities) << "An edit filter gave Web entity" << entityItemID
                        << "an address that isn't a web page's;" << (isAdd ? "added without it" : "kept its own");
                    if (isAdd) {
                        properties.setSourceUrl(QString());
                    } else {
                        suppressWebAddress = true;
                    }
                }

                // and so does what it returned for the scripts
                if (allowed && !suppressScriptAddress) {
                    keepScriptsOut("An edit filter");
                }

                if (existingEntity && !isAdd) {

                    if (suppressDisallowedClientScript) {
                        bumpTimestamp(properties);
                        properties.setScript(existingEntity->getScript());
                    }

                    if (suppressDisallowedServerScript) {
                        bumpTimestamp(properties);
                        properties.setServerScripts(existingEntity->getServerScripts());
                    }

                    if (suppressDisallowedPrivateUserData) {
                        bumpTimestamp(properties);
                        properties.setPrivateUserData(existingEntity->getPrivateUserData());
                    }

                    if (suppressWebAddress) {
                        // the entity's own, sent back so the sender's client drops what it tried
                        bumpTimestamp(properties);
                        properties.setSourceUrl(std::static_pointer_cast<WebEntityItem>(existingEntity)->getSourceUrl());
                    }

                    if (suppressScriptAddress) {
                        // the entity's own, sent back so the sender's client drops what it tried
                        bumpTimestamp(properties);
                        properties.setScript(existingEntity->getScript());
                        properties.setScriptTimestamp(existingEntity->getScriptTimestamp());
                        properties.setServerScripts(existingEntity->getServerScripts());
                    }

                    if (suppressScriptsOfVisitor) {
                        // the entity's own, sent back so the sender's client drops what it tried
                        bumpTimestamp(properties);
                        properties.setScript(existingEntity->getScript());
                        properties.setScriptTimestamp(existingEntity->getScriptTimestamp());
                        properties.setServerScripts(existingEntity->getServerScripts());
                    }

                    if (suppressActionData) {
                        // the property left out of the edit: the entity's own actions stay, unread again
                        bumpTimestamp(properties);
                        properties.setActionDataChanged(false);
                    }

                    // if the EntityItem exists, then update it
                    startLogging = usecTimestampNow();
                    if (wantEditLogging()) {
                        qCDebug(entities) << "User [" << senderNode->getUUID() << "] editing entity. ID:" << entityItemID;
                        qCDebug(entities) << "   properties:" << properties;
                    }
                    if (wantTerseEditLogging()) {
                        QList<QString> changedProperties = properties.listChangedProperties();
                        fixupTerseEditLogging(properties, changedProperties);
                        qCDebug(entities) << senderNode->getUUID() << "edit" <<
                            existingEntity->getDebugName() << changedProperties;
                    }
                    endLogging = usecTimestampNow();

                    startUpdate = usecTimestampNow();
                    if (!isPhysics) {
                        properties.setLastEditedBy(senderNode->getUUID());
                    }
                    updateEntity(existingEntity, properties, senderNode, isPhysics);
                    existingEntity->markAsChangedOnServer();
                    endUpdate = usecTimestampNow();
                    _totalUpdates++;
                } else if (isAdd) {
                    bool failedAdd = !allowed;
                    bool isCertified = !properties.getCertificateID().isEmpty();
                    bool isCloneable = properties.getCloneable();
                    int cloneLimit = properties.getCloneLimit();
                    if (!allowed) {
                        qCDebug(entities) << "Filtered entity add. ID:" << entityItemID;
                    } else if (!isClone && !isCertified && !senderNode->getCanRez() && !senderNode->getCanRezTmp()) {
                        failedAdd = true;
                        qCDebug(entities) << "User without 'uncertified rez rights' [" << senderNode->getUUID()
                            << "] attempted to add an uncertified entity with ID:" << entityItemID;
                    } else if (!isClone && isCertified && !senderNode->getCanRezCertified() && !senderNode->getCanRezTmpCertified()) {
                        failedAdd = true;
                        qCDebug(entities) << "User without 'certified rez rights' [" << senderNode->getUUID()
                            << "] attempted to add a certified entity with ID:" << entityItemID;
                    } else if (isClone && isCertified && !properties.getCertificateType().contains(DOMAIN_UNLIMITED)) {
                        failedAdd = true;
                        qCDebug(entities) << "User attempted to clone certified entity from entity ID:" << entityIDToClone;
                    } else if (isClone && !isCloneable) {
                        failedAdd = true;
                        qCDebug(entities) << "User attempted to clone non-cloneable entity from entity ID:" << entityIDToClone;
                    } else if (isClone && entityToClone && entityToClone->getCloneIDs().size() >= cloneLimit && cloneLimit != 0) {
                        failedAdd = true;
                        qCDebug(entities) << "User attempted to clone entity ID:" << entityIDToClone << " which reached it's cloneable limit.";
                    } else {
                        if (isClone) {
                            properties.convertToCloneProperties(entityIDToClone);
                        }

                        // this is a new entity... assign a new entityID
                        properties.setLastEditedBy(senderNode->getUUID());
                        startCreate = usecTimestampNow();
                        EntityItemPointer newEntity = addEntity(entityItemID, properties);
                        endCreate = usecTimestampNow();
                        _totalCreates++;

                        if (newEntity && isClone) {
                            entityToClone->addCloneID(newEntity->getEntityItemID());
                            newEntity->setCloneOriginID(entityIDToClone);
                        }

                        if (newEntity) {
                            newEntity->markAsChangedOnServer();
                            notifyNewlyCreatedEntity(*newEntity, senderNode);
                            
                            startLogging = usecTimestampNow();
                            if (wantEditLogging()) {
                                qCDebug(entities) << "User [" << senderNode->getUUID() << "] added entity. ID:"
                                                  << newEntity->getEntityItemID();
                                qCDebug(entities) << "   properties:" << properties;
                            }
                            if (wantTerseEditLogging()) {
                                QList<QString> changedProperties = properties.listChangedProperties();
                                fixupTerseEditLogging(properties, changedProperties);
                                qCDebug(entities) << senderNode->getUUID() << "add" << entityItemID << changedProperties;
                            }
                            endLogging = usecTimestampNow();

                        } else {
                            failedAdd = true;
                            qCDebug(entities) << "Add entity failed ID:" << entityItemID;
                        }
                    }
                    if (failedAdd) { // Let client know it failed, so that they don't have an entity that no one else sees.
                        QWriteLocker locker(&_recentlyDeletedEntitiesLock);
                        _recentlyDeletedEntityItemIDs.insert(usecTimestampNow(), entityItemID);
                    }
                } else {
                    HIFI_FCDEBUG(entities(), "Edit failed. [" << message.getType() <<"] " <<
                            "entity id:" << entityItemID << 
                            "existingEntity pointer:" << existingEntity.get());
                }
            }


            _totalDecodeTime += endDecode - startDecode;
            _totalLookupTime += endLookup - startLookup;
            _totalUpdateTime += endUpdate - startUpdate;
            _totalCreateTime += endCreate - startCreate;
            _totalLoggingTime += endLogging - startLogging;
            _totalFilterTime += endFilter - startFilter;

            break;
        }

        default:
            processedBytes = 0;
            break;
    }
    return processedBytes;
}


void EntityTree::notifyNewlyCreatedEntity(const EntityItem& newEntity, const SharedNodePointer& senderNode) {
    _newlyCreatedHooksLock.lockForRead();
    for (int i = 0; i < _newlyCreatedHooks.size(); i++) {
        _newlyCreatedHooks[i]->entityCreated(newEntity, senderNode);
    }
    _newlyCreatedHooksLock.unlock();
}

void EntityTree::addNewlyCreatedHook(NewlyCreatedEntityHook* hook) {
    _newlyCreatedHooksLock.lockForWrite();
    _newlyCreatedHooks.push_back(hook);
    _newlyCreatedHooksLock.unlock();
}

void EntityTree::removeNewlyCreatedHook(NewlyCreatedEntityHook* hook) {
    _newlyCreatedHooksLock.lockForWrite();
    for (int i = 0; i < _newlyCreatedHooks.size(); i++) {
        if (_newlyCreatedHooks[i] == hook) {
            _newlyCreatedHooks.erase(_newlyCreatedHooks.begin() + i);
            break;
        }
    }
    _newlyCreatedHooksLock.unlock();
}


void EntityTree::releaseSceneEncodeData(OctreeElementExtraEncodeData* extraEncodeData) const {
    extraEncodeData->clear();
}

void EntityTree::entityChanged(EntityItemPointer entity) {
    if (entity->isSimulated()) {
        _simulation->changeEntity(entity);
    }
}

void EntityTree::fixupNeedsParentFixups() {
    MovingEntitiesOperator moveOperator;
    std::unordered_set<EntityItemPointer> grownAncestors;   // the ancestors of entities found a parent below
    QVector<EntityItemWeakPointer> entitiesToFixup;
    {
        QWriteLocker locker(&_needsParentFixupLock);
        entitiesToFixup = _needsParentFixup;
        _needsParentFixup.clear();
    }

    std::unordered_set<QUuid> seenEntityIds;
    QMutableVectorIterator<EntityItemWeakPointer> iter(entitiesToFixup);
    while (iter.hasNext()) {
        const auto& entityWP = iter.next();
        EntityItemPointer entity = entityWP.lock();
        if (!entity) {
            // entity was deleted before we found its parent
            iter.remove();
            continue;
        }

        const auto id = entity->getID();
        // BUGZ-771 some entities seem to never be removed by the below logic and further seem to accumulate dupes within the _needsParentFixup list
        // This block ensures that duplicates are removed from entitiesToFixup before it's re-appended to _needsParentFixup
        if (0 != seenEntityIds.count(id)) {
            // Entity was duplicated inside entitiesToFixup
            iter.remove();
            continue;
        }

        seenEntityIds.insert(id);

        entity->requiresRecalcBoxes();
        bool queryAACubeSuccess { false };
        bool maxAACubeSuccess { false };
        AACube newCube = entity->getQueryAACube(queryAACubeSuccess);
        if (queryAACubeSuccess) {
            // make sure queryAACube encompasses maxAACube
            AACube maxAACube = entity->getMaximumAACube(maxAACubeSuccess);
            if (maxAACubeSuccess && !newCube.contains(maxAACube)) {
                newCube = maxAACube;
            }
        }

        bool doMove = false;
        if (entity->isParentIDValid() && maxAACubeSuccess) { // maxAACubeSuccess of true means all ancestors are known
            iter.remove(); // this entity is all hooked up; we can remove it from the list
            // this entity's parent was previously not known, and now is.  Update its location in the EntityTree...
            doMove = true;
            // the bounds on the render-item may need to be updated, the rigid body in the physics engine may
            // need to be moved.
            entity->markDirtyFlags(Simulation::DIRTY_MOTION_TYPE |
                                   Simulation::DIRTY_COLLISION_GROUP |
                                   Simulation::DIRTY_TRANSFORM);
            entityChanged(entity);
            entity->locationChanged(true, false);

            entity->forEachDescendant([&](SpatiallyNestablePointer object) {
                if (object->getNestableType() == NestableType::Entity) {
                    EntityItemPointer descendantEntity = std::static_pointer_cast<EntityItem>(object);
                    descendantEntity->markDirtyFlags(Simulation::DIRTY_MOTION_TYPE |
                                                     Simulation::DIRTY_COLLISION_GROUP |
                                                     Simulation::DIRTY_TRANSFORM);
                    entityChanged(descendantEntity);
                }
                object->locationChanged(true, false);
            });

            // Update our parent's bounding box
            bool success = false;
            auto parent = entity->getParentPointer(success);
            if (success && parent) {
                parent->updateQueryAACube();
                // the parent's query cube encloses its children's, so it (and each ancestor's) may have grown out of
                // the element that holds it: those move below
                SpatiallyNestablePointer ancestor = parent;
                const int MAX_ANCESTORS = 30;   // as SpatiallyNestable's MAX_PARENTING_CHAIN_SIZE: a loop ends too
                for (int depth = 0; ancestor && depth < MAX_ANCESTORS; ++depth) {
                    if (ancestor->getNestableType() == NestableType::Entity) {
                        grownAncestors.insert(std::static_pointer_cast<EntityItem>(ancestor));
                    }
                    bool ancestorSuccess = false;
                    ancestor = ancestor->getParentPointer(ancestorSuccess);
                    if (!ancestorSuccess) {
                        break;
                    }
                }
            }

            entity->postParentFixup();
        } else {
            bool needsUpdate = getIsServer();
            if (!needsUpdate) {
                std::lock_guard<std::mutex> lock(_avatarIDsLock);
                needsUpdate = _avatarIDs.contains(entity->getParentID());
            }

            if (needsUpdate) {
                std::lock_guard<std::mutex> lock(_childrenOfAvatarsLock);
                // this is a child of an avatar, which the entity server will never have
                // a SpatiallyNestable object for.  Add it to a list for cleanup when the avatar leaves.
                if (!_childrenOfAvatars.contains(entity->getParentID())) {
                    _childrenOfAvatars[entity->getParentID()] = QSet<EntityItemID>();
                }
                _childrenOfAvatars[entity->getParentID()] += entity->getEntityItemID();
                doMove = true;
                iter.remove(); // and pull it out of the list
            }
        }

        if (queryAACubeSuccess && doMove) {
            moveOperator.addEntityToMoveList(entity, newCube);
        }
    }

    if (moveOperator.hasMovingEntities()) {
        PerformanceTimer perfTimer("recurseTreeWithOperator");
        recurseTreeWithOperator(&moveOperator);
    }

    // An ancestor whose query cube grew around a child found here moves to the element that holds its cube now, as a
    // client's updateEntityQueryAACubeWorker moves it. An entity is reached only through its element, so a parent left
    // in an element sized for itself alone (a group's 1 mm box, filed before its children were found) was judged by
    // that element and sent only to a viewer within a few metres of it, and its children waited on it. After the moves
    // above, which may have placed an ancestor that was itself found a parent here
    if (!grownAncestors.empty()) {
        MovingEntitiesOperator ancestorMoveOperator;
        for (const auto& ancestor : grownAncestors) {
            bool success = false;
            AACube queryCube = ancestor->getQueryAACube(success);
            if (success) {
                ancestorMoveOperator.addEntityToMoveList(ancestor, queryCube);   // only when its element is no best fit
            }
        }
        if (ancestorMoveOperator.hasMovingEntities()) {
            PerformanceTimer perfTimer("recurseTreeWithOperator");
            recurseTreeWithOperator(&ancestorMoveOperator);
        }
    }

    {
        QWriteLocker locker(&_needsParentFixupLock);
        // add back the entities that did not get fixup
        _needsParentFixup.append(entitiesToFixup);
    }
}

void EntityTree::knowAvatarID(const QUuid& avatarID) {
    std::lock_guard<std::mutex> lock(_avatarIDsLock);
    _avatarIDs += avatarID;
}

void EntityTree::forgetAvatarID(const QUuid& avatarID) {
    std::lock_guard<std::mutex> lock(_avatarIDsLock);
    _avatarIDs -= avatarID;
}

namespace {

bool isFinitePlace(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

}  // namespace

// A place for an entity inside the world: each axis clamped so that the entity's largest cube (its furthest extent from
// its registration point, any rotation) stays at least 1 m inside HALF_TREE_SCALE from the world's centre. A place that
// isn't a finite number, or an entity too big for any place, gets the world's centre.
glm::vec3 EntityTree::placeInsideTheWorld(const EntityItemPointer& entity, const glm::vec3& from) {
    glm::vec3 registration = entity->getRegistrationPoint();
    glm::vec3 maxExtents = entity->getScaledDimensions() * glm::max(registration, glm::vec3(1.0f) - registration);
    float edge = 2.0f * glm::length(maxExtents);
    float limit = (float)HALF_TREE_SCALE - edge - 1.0f;
    if (!isFinitePlace(from) || !std::isfinite(limit) || limit <= 0.0f) {
        return glm::vec3(0.0f);
    }
    return glm::clamp(from, glm::vec3(-limit), glm::vec3(limit));
}

void EntityTree::setDownInWorld(const EntityItemPointer& entity, const glm::vec3& place, const glm::quat& rotation,
                                MovingEntitiesOperator& moveOperator) {
    entity->setParentID(QUuid());
    entity->setParentJointIndex(INVALID_JOINT_INDEX);
    entity->setLocalPosition(place);
    entity->setLocalOrientation(rotation);
    entity->setLocalVelocity(Vectors::ZERO);
    entity->setLocalAngularVelocity(Vectors::ZERO);
    entity->setAcceleration(Vectors::ZERO);
    entity->clearSimulationOwnership();
    entity->markDirtyFlags(Simulation::DIRTY_TRANSFORM | Simulation::DIRTY_VELOCITIES | Simulation::DIRTY_SIMULATOR_ID);
    entity->setLastEdited(usecTimestampNow());
    entity->markAsChangedOnServer();

    // Everyone connected gets it with the next send, and the next save takes it, as with an edit: a viewer whose view
    // hasn't moved rescans only elements marked changed, and a set-down that stays in its element is no move at all
    // to the move operator below (addEntityToMoveList's short cut), so its element is marked here (one walk from the
    // root, as sendBackRefusedEdit's); the world is marked changed for the save (OctreePersistThread::persist).
    if (auto element = entity->getElement()) {
        DirtyOctreeElementOperator op(element);
        recurseTreeWithOperator(&op);
    }
    _isDirty = true;

    // the tree files it, and anything parented to it, by the new place
    entity->updateQueryAACube();
    bool newCubeKnown = false;
    AACube newCube = entity->getQueryAACube(newCubeKnown);
    if (newCubeKnown) {
        moveOperator.addEntityToMoveList(entity, newCube);
    }
    entity->forEachDescendant([&](const SpatiallyNestablePointer& descendant) {
        if (descendant && descendant->getNestableType() == NestableType::Entity) {
            EntityItemPointer child = std::static_pointer_cast<EntityItem>(descendant);
            child->updateQueryAACube();
            bool childCubeKnown = false;
            AACube childCube = child->getQueryAACube(childCubeKnown);
            if (childCubeKnown) {
                moveOperator.addEntityToMoveList(child, childCube);
            }
        }
    });
    entityChanged(entity);
}

// The entity server's end of a lifetime, and of a trip out of the world's bounds (EntitySimulation::processDeadEntities,
// the tree write-locked). The dead entities go, and with them their children, except a world entity that has no
// lifetime of its own (and isn't dead itself): it outlives its parent, set down where it is (its world place inside the
// world's bounds, see placeInsideTheWorld, and its world rotation), and its own children stay with it. Where its world
// place can't be worked out (an ancestor the entity server doesn't hold), its query cube's centre gives it, then the
// world's centre.
// A set-down costs about twice a delete, and they would all land in one server frame, so a frame sets down at most
// MAX_SET_DOWNS_PER_FRAME (performance's line: half a millisecond for a frame's set-downs). A dead entity
// with more such children than the frame has room for has the first of them set down now and waits, itself and all
// that goes with it, for the next frame (returned to the caller, which puts the waiting ones first, oldest first, so
// each finishes); once a frame's set-downs are used up, the dead entities after it wait without being walked. A dead
// entity with no such children goes at once while there is room, as before.
// The walk of a dead entity's children stops at the first outliving child past the frame's room: the entity waits
// anyway and nothing more of that walk is used, so a waiting parent costs about its set-downs a frame, however many
// children it has. Children that don't outlive it (timed ones, going with it) and come before the outliving ones in
// the walk are still walked each frame it waits.
std::vector<EntityItemPointer> EntityTree::deleteDeadEntities(const std::vector<EntityItemPointer>& dead) {
    struct Outliving {
        EntityItemPointer entity;
        QUuid parentID;
        glm::vec3 place;
        glm::quat rotation;
        bool usable;
    };
    std::vector<EntityItemPointer> toDelete;
    std::vector<Outliving> toSetDown;
    std::vector<EntityItemPointer> deferred;
    std::unordered_set<EntityItemPointer> seen;          // taken this frame
    toDelete.reserve(dead.size());

    // where an outliving child is set down: worked out before any change, while every ancestor is still in place
    auto outlivingFor = [&](const EntityItemPointer& child, const QUuid& parentID) {
        Outliving outliving { child, parentID, glm::vec3(0.0f), Quaternions::IDENTITY, false };
        bool placeKnown = false;
        glm::vec3 from = child->getWorldPosition(placeKnown);
        outliving.usable = placeKnown && isFinitePlace(from);
        if (outliving.usable) {
            bool rotationKnown = false;
            glm::quat rotation = child->getWorldOrientation(rotationKnown);
            if (rotationKnown && std::isfinite(rotation.w) && isFinitePlace(glm::vec3(rotation.x, rotation.y, rotation.z))
                    && glm::length(rotation) > 0.0f) {
                outliving.rotation = glm::normalize(rotation);
            }
        } else {
            bool cubeKnown = false;
            AACube cube = child->getQueryAACube(cubeKnown);
            from = cube.calcCenter();
            outliving.usable = cubeKnown && isFinitePlace(from) && cube.getScale() > 0.0f;
        }
        outliving.place = placeInsideTheWorld(child, outliving.usable ? from : glm::vec3(0.0f));
        return outliving;
    };

    // one dead entity's part: what goes, and the children that outlive it (with their parents' ids)
    std::vector<EntityItemPointer> rootDelete;
    std::vector<std::pair<EntityItemPointer, QUuid>> rootKept;
    std::unordered_set<EntityItemPointer> rootSeen;
    size_t rootRoom = 0;                                  // the frame's set-downs left for this dead entity
    std::function<void(const EntityItemPointer&)> collectChildren = [&](const EntityItemPointer& parent) {
        for (const SpatiallyNestablePointer& nestable : parent->getChildren()) {
            if (rootKept.size() > rootRoom) {
                return;   // past the room: the entity waits, and the rest of this walk wouldn't be used
            }
            if (!nestable || nestable->getNestableType() != NestableType::Entity) {
                continue;
            }
            EntityItemPointer child = std::static_pointer_cast<EntityItem>(nestable);
            if (seen.count(child) || !rootSeen.insert(child).second) {
                continue;
            }
            if (child->isDomainEntity() && child->isImmortal() && !child->isDead()) {
                rootKept.emplace_back(child, parent->getID());
                continue;   // its children stay with it
            }
            rootDelete.push_back(child);
            collectChildren(child);
        }
    };

    for (const auto& entity : dead) {
        if (seen.count(entity)) {
            continue;   // already taken, under another dead entity
        }
        const size_t room = MAX_SET_DOWNS_PER_FRAME - std::min(MAX_SET_DOWNS_PER_FRAME, toSetDown.size());
        if (room == 0) {
            deferred.push_back(entity);   // this frame's set-downs are used up: not even walked (the walk has a cost)
            continue;
        }
        rootDelete.clear();
        rootKept.clear();
        rootSeen.clear();
        rootSeen.insert(entity);
        rootDelete.push_back(entity);
        rootRoom = room;
        collectChildren(entity);
        if (rootKept.size() <= room) {
            seen.insert(rootSeen.begin(), rootSeen.end());
            toDelete.insert(toDelete.end(), rootDelete.begin(), rootDelete.end());
            for (const auto& kept : rootKept) {
                toSetDown.push_back(outlivingFor(kept.first, kept.second));
            }
        } else {
            // more than the frame has room for: the first of them now; the entity, with the rest and all that goes
            // with it, waits for a later frame
            for (size_t i = 0; i < room; i++) {
                seen.insert(rootKept[i].first);
                toSetDown.push_back(outlivingFor(rootKept[i].first, rootKept[i].second));
            }
            deferred.push_back(entity);
        }
    }

    if (!toSetDown.empty()) {
        MovingEntitiesOperator moveOperator;
        for (const auto& outliving : toSetDown) {
            setDownInWorld(outliving.entity, outliving.place, outliving.rotation, moveOperator);
            if (!outliving.usable) {
                qCDebug(entities) << "an entity" << outliving.entity->getID() << "outlives its parent" << outliving.parentID
                                  << "at the world's centre: its place wasn't usable";
            }
        }
        if (moveOperator.hasMovingEntities()) {
            recurseTreeWithOperator(&moveOperator);
        }
        countOutlivingChildren(toSetDown.size());
    }
    deleteEntitiesByPointer(toDelete);

    // a deferred one taken after all, under a dead entity that came later in the list, isn't returned
    deferred.erase(std::remove_if(deferred.begin(), deferred.end(),
                                  [&](const EntityItemPointer& entity) { return seen.count(entity) > 0; }),
                   deferred.end());
    return deferred;
}

// Counts for the log, each one line at most once a minute when it grew: the children deleteDeadEntities left in place
// (so a world that grows this way shows in its log; a line per child would flood it), and the simulation updates and
// the edits or adds refused for the parent they name (a changed app could send many a second). The entity server's prune timer calls logMinuteCounts each second, so a count waits
// at most a minute for its line.
void EntityTree::countOutlivingChildren(size_t count) {
    {
        std::lock_guard<std::mutex> lock(_logCountsLock);
        _outlivingTotal += count;
        _outlivingUnlogged += count;
    }
    logMinuteCounts();
}

void EntityTree::countRefusedParent(bool simulationUpdate, const QUuid& sender) {
    {
        std::lock_guard<std::mutex> lock(_logCountsLock);
        if (simulationUpdate) {
            _refusedParentUpdatesUnlogged++;
        } else {
            _refusedParentEditsUnlogged++;
            _refusedParentEditLastSender = sender;
        }
    }
    logMinuteCounts();
}

void EntityTree::logMinuteCounts() {
    const quint64 LINE_PERIOD = 60 * USECS_PER_SECOND;
    const quint64 now = usecTimestampNow();
    uint64_t outliving = 0, outlivingTotal = 0, refused = 0, refusedEdits = 0;
    QUuid refusedEditLastSender;
    {
        std::lock_guard<std::mutex> lock(_logCountsLock);
        if (_outlivingUnlogged > 0 && (_outlivingLoggedAt == 0 || now - _outlivingLoggedAt >= LINE_PERIOD)) {
            outliving = _outlivingUnlogged;
            outlivingTotal = _outlivingTotal;
            _outlivingUnlogged = 0;
            _outlivingLoggedAt = now;
        }
        if (_refusedParentUpdatesUnlogged > 0 &&
                (_refusedParentLoggedAt == 0 || now - _refusedParentLoggedAt >= LINE_PERIOD)) {
            refused = _refusedParentUpdatesUnlogged;
            _refusedParentUpdatesUnlogged = 0;
            _refusedParentLoggedAt = now;
        }
        if (_refusedParentEditsUnlogged > 0 &&
                (_refusedParentEditsLoggedAt == 0 || now - _refusedParentEditsLoggedAt >= LINE_PERIOD)) {
            refusedEdits = _refusedParentEditsUnlogged;
            refusedEditLastSender = _refusedParentEditLastSender;
            _refusedParentEditsUnlogged = 0;
            _refusedParentEditsLoggedAt = now;
        }
    }
    if (outliving > 0) {
        qCInfo(entities).noquote() << QString("%1 children left in place after their parent's lifetime ended, %2 so far")
                                          .arg(outliving).arg(outlivingTotal);
    }
    if (refused > 0) {
        qCDebug(entities).noquote() << QString("%1 simulation updates not taken for the parent they name, since the last line")
                                           .arg(refused);
    }
    if (refusedEdits > 0) {
        qCDebug(entities).noquote() << QString("%1 edits or adds not taken for the parent they name, since the last line "
                                               "(the last from %2)").arg(refusedEdits).arg(refusedEditLastSender.toString());
    }
}

uint64_t EntityTree::getOutlivingChildrenCount() const {
    std::lock_guard<std::mutex> lock(_logCountsLock);
    return _outlivingTotal;
}

// When an avatar leaves (EntityServer::nodeKilled), the entities the entity server knew as its children. Avatar
// entities go with the avatar. A world entity parented to it (a grabbed or equipped thing) is set down in the world
// where it last was: the entity server never knows where an avatar is, but the entity's query cube is
// in world terms and is what the tree filed the entity by (it moves with the edits the server takes a cube from; where
// none was taken, it is still where the entity was before it was parented). So: its query cube's centre (inside the
// world, see placeInsideTheWorld; the world's centre if the cube isn't usable), no parent, upright, at rest, no
// simulation owner, handed to the simulation and to everyone watching as a change.
void EntityTree::deleteDescendantsOfAvatar(const QUuid& avatarID) {
    std::vector<EntityItemID> ids;
    {
        std::lock_guard<std::mutex> lock(_childrenOfAvatarsLock);
        auto itr = _childrenOfAvatars.find(avatarID);
        if (itr == _childrenOfAvatars.end()) {
            return;
        }
        ids.reserve(itr.value().size());
        for (const auto& id : itr.value()) {
            ids.push_back(id);
        }
        _childrenOfAvatars.erase(itr);
    }
    // outside _childrenOfAvatarsLock from here: a change of parent calls removeFromChildrenOfAvatars, which takes it

    std::vector<EntityItemID> toDelete;
    withWriteLock([&] {
        MovingEntitiesOperator moveOperator;
        for (const auto& id : ids) {
            EntityItemPointer entity = findEntityByEntityItemID(id);
            if (!entity) {
                continue;
            }
            if (!entity->isDomainEntity()) {
                toDelete.push_back(id);
                continue;
            }
            if (entity->getParentID() != avatarID) {
                continue;   // no longer this avatar's: not ours to move
            }

            bool cubeKnown = false;
            AACube cube = entity->getQueryAACube(cubeKnown);
            glm::vec3 from = cube.calcCenter();
            bool usable = cubeKnown && isFinitePlace(from) && cube.getScale() > 0.0f;
            glm::vec3 place = placeInsideTheWorld(entity, usable ? from : glm::vec3(0.0f));

            setDownInWorld(entity, place, Quaternions::IDENTITY, moveOperator);
            qCInfo(entities) << "an entity" << entity->getID() << "carried by" << avatarID << "stays at" << place
                             << (usable ? " (where it last was)" : " (the world's centre: its last place wasn't usable)");
        }
        if (moveOperator.hasMovingEntities()) {
            recurseTreeWithOperator(&moveOperator);
        }
    });

    if (!toDelete.empty()) {
        bool force = true;
        bool ignoreWarnings = true;
        deleteEntitiesByID(toDelete, force, ignoreWarnings);
    }
}

void EntityTree::removeFromChildrenOfAvatars(EntityItemPointer entity) {
    QUuid avatarID = entity->getParentID();
    std::lock_guard<std::mutex> lock(_childrenOfAvatarsLock);
    auto itr = _childrenOfAvatars.find(avatarID);
    if (itr != _childrenOfAvatars.end()) {
        itr.value().remove(entity->getID());
    }
}

void EntityTree::addToNeedsParentFixupList(EntityItemPointer entity) {
    QWriteLocker locker(&_needsParentFixupLock);
    _needsParentFixup.append(entity);
}

void EntityTree::preUpdate() {
    withWriteLock([&] {
        fixupNeedsParentFixups();
        if (_simulation) {
            _simulation->processChangedEntities();
        }
    });
}

void EntityTree::update(bool simulate) {
    PROFILE_RANGE(simulation_physics, "UpdateTree");
    PerformanceTimer perfTimer("updateTree");
    if (simulate && _simulation) {
        withWriteLock([&] {
            _simulation->updateEntities();
        });
    }
}

quint64 EntityTree::getAdjustedConsiderSince(quint64 sinceTime) {
    return (sinceTime - DELETED_ENTITIES_EXTRA_USECS_TO_CONSIDER);
}


bool EntityTree::hasEntitiesDeletedSince(quint64 sinceTime) {
    quint64 considerEntitiesSince = getAdjustedConsiderSince(sinceTime);

    // we can probably leverage the ordered nature of QMultiMap to do this quickly...
    bool hasSomethingNewer = false;

    QReadLocker locker(&_recentlyDeletedEntitiesLock);
    QMultiMap<quint64, QUuid>::const_iterator iterator = _recentlyDeletedEntityItemIDs.constBegin();
    while (iterator != _recentlyDeletedEntityItemIDs.constEnd()) {
        if (iterator.key() > considerEntitiesSince) {
            hasSomethingNewer = true;
            break; // if we have at least one item, we don't need to keep searching
        }
        ++iterator;
    }

#ifdef EXTRA_ERASE_DEBUGGING
    if (hasSomethingNewer) {
        int elapsed = usecTimestampNow() - considerEntitiesSince;
        int difference = considerEntitiesSince - sinceTime;
        qCDebug(entities) << "EntityTree::hasEntitiesDeletedSince() sinceTime:" << sinceTime 
                    << "considerEntitiesSince:" << considerEntitiesSince << "elapsed:" << elapsed << "difference:" << difference;
    }
#endif

    return hasSomethingNewer;
}

// called by the server when it knows all nodes have been sent deleted packets
void EntityTree::forgetEntitiesDeletedBefore(quint64 sinceTime) {
    quint64 considerSinceTime = sinceTime - DELETED_ENTITIES_EXTRA_USECS_TO_CONSIDER;
    QSet<quint64> keysToRemove;
    QWriteLocker locker(&_recentlyDeletedEntitiesLock);
    QMultiMap<quint64, QUuid>::iterator iterator = _recentlyDeletedEntityItemIDs.begin();

    // First find all the keys in the map that are older and need to be deleted
    while (iterator != _recentlyDeletedEntityItemIDs.end()) {
        if (iterator.key() <= considerSinceTime) {
            keysToRemove << iterator.key();
        }
        ++iterator;
    }

    // Now run through the keysToRemove and remove them
    foreach (quint64 value, keysToRemove) {
        _recentlyDeletedEntityItemIDs.remove(value);
    }
}


bool EntityTree::shouldEraseEntity(EntityItemID entityID, const SharedNodePointer& sourceNode) {
    EntityItemPointer existingEntity;

    auto startLookup = usecTimestampNow();
    existingEntity = findEntityByEntityItemID(entityID);
    auto endLookup = usecTimestampNow();
    _totalLookupTime += endLookup - startLookup;

    auto startFilter = usecTimestampNow();
    FilterType filterType = FilterType::Delete;
    EntityItemProperties dummyProperties;
    bool wasChanged = false;

    bool allowed = (sourceNode->isAllowedEditor()) || filterProperties(existingEntity, dummyProperties, dummyProperties, wasChanged, filterType);
    auto endFilter = usecTimestampNow();

    _totalFilterTime += endFilter - startFilter;

    if (allowed) {
        if (wantEditLogging() || wantTerseEditLogging()) {
            qCDebug(entities) << "User [" << sourceNode->getUUID() << "] deleting entity. ID:" << entityID;
        }
    } else if (wantEditLogging() || wantTerseEditLogging()) {
        qCDebug(entities) << "User [" << sourceNode->getUUID() << "] attempted to deleteentity. ID:" << entityID << " Filter rejected erase.";
    }

    return allowed;
}

int EntityTree::processEraseMessage(ReceivedMessage& message, const SharedNodePointer& sourceNode) {
    // NOTE: this is only called by the interface-client on receipt of deleteEntity message from entity-server.
    // Which means this is a state synchronization message from the the entity-server.  It is saying
    // "The following domain-entities have already been deleted". While need to perform sanity checking
    // (e.g. verify these are domain entities) permissions need NOT checked for the domain-entities.
    assert(!getIsServer());
    // TODO: remove this stuff out of EntityTree:: and into interface-client code.
    #ifdef EXTRA_ERASE_DEBUGGING
        qCDebug(entities) << "EntityTree::processEraseMessage()";
    #endif
    withWriteLock([&] {
        message.seek(sizeof(OCTREE_PACKET_FLAGS) + sizeof(OCTREE_PACKET_SEQUENCE) + sizeof(OCTREE_PACKET_SENT_TIME));

        uint16_t numberOfIDs = 0; // placeholder for now
        message.readPrimitive(&numberOfIDs);

        if (numberOfIDs > 0) {
            QSet<EntityItemID> idsToDelete;

            for (size_t i = 0; i < numberOfIDs; i++) {
                if (NUM_BYTES_RFC4122_UUID > message.getBytesLeftToRead()) {
                    qCDebug(entities) << "EntityTree::processEraseMessage().... bailing because not enough bytes in buffer";
                    break; // bail to prevent buffer overflow
                }

                QUuid entityID = QUuid::fromRfc4122(message.readWithoutCopy(NUM_BYTES_RFC4122_UUID));
                #ifdef EXTRA_ERASE_DEBUGGING
                    qCDebug(entities) << "    ---- EntityTree::processEraseMessage() contained ID:" << entityID;
                #endif

                EntityItemID entityItemID(entityID);
                idsToDelete << entityItemID;
            }

            // domain-entity deletion can trigger deletion of other entities the entity-server doesn't know about
            // so we must recurse down the children and collect consequential deletes however
            // we must first identify all domain-entities in idsToDelete so as to not overstep entity-server's authority
            std::vector<EntityItemPointer> domainEntities;
            domainEntities.reserve(idsToDelete.size());
            for (auto id : idsToDelete) {
                EntityItemPointer entity = _entityMap.value(id);
                if (entity && entity->isDomainEntity()) {
                    domainEntities.push_back(entity);
                }
            }
            // now we recurse domain-entities children and snarf consequential entities
            // which are nomally just local-entities and myAvatar-entities
            auto nodeList = DependencyManager::get<NodeList>();
            QUuid sessionID = nodeList->getSessionUUID();
            // NOTE: normally a null sessionID would be bad, as that would cause the collectDhildrenForDelete() method below
            // to snarf domain-entities for which the interface-client is not authorized to delete without explicit instructions
            // from the entity-server, however it is ok here because that would mean:
            // (a) interface-client is not connected to a domain which means...
            // (b) we should never get here (since this would correspond to a message from the entity-server) but...
            // (c) who cares? When not connected to a domain the interface-client can do whatever it wants.
            std::vector<EntityItemPointer> entitiesToDelete;
            entitiesToDelete.reserve(domainEntities.size());
            for (auto entity : domainEntities) {
                entitiesToDelete.push_back(entity);
                entity->collectChildrenForDelete(entitiesToDelete, sessionID);
            }

            if (!entitiesToDelete.empty()) {
                deleteEntitiesByPointer(entitiesToDelete);
            }
        }
    });
    return message.getPosition();
}

// how near its lifetime's end an entity's erase ends that lifetime now instead of deleting (processEraseMessageDetails):
// more than the clock difference between an app and this server
static const quint64 ERASE_AT_LIFETIME_END_MARGIN = 5 * USECS_PER_SECOND;

// This version skips over the header
// NOTE: Caller must write-lock the tree before calling this.
int EntityTree::processEraseMessageDetails(const QByteArray& dataByteArray, const SharedNodePointer& sourceNode) {
    // NOTE: this is called on entity-server when receiving a delete request from an interface-client or agent
    //TODO: assert(treeIsLocked);
    assert(getIsServer());
    #ifdef EXTRA_ERASE_DEBUGGING
        qCDebug(entities) << "EntityTree::processEraseMessageDetails()";
    #endif
    size_t packetLength = dataByteArray.size();
    size_t processedBytes = 0;

    uint16_t numberOfIds = 0; // placeholder for now
    memcpy(&numberOfIds, dataByteArray.constData(), sizeof(numberOfIds));
    processedBytes += sizeof(numberOfIds);

    if (numberOfIds > 0) {
        std::vector<EntityItemID> ids;
        ids.reserve(numberOfIds);

        // extract ids from packet
        for (size_t i = 0; i < numberOfIds; i++) {
            if (processedBytes + NUM_BYTES_RFC4122_UUID > packetLength) {
                qCDebug(entities) << "EntityTree::processEraseMessageDetails().... bailing because not enough bytes in buffer";
                break; // bail to prevent buffer overflow
            }

            QByteArray encodedID = dataByteArray.mid((int)processedBytes, NUM_BYTES_RFC4122_UUID);
            QUuid id = QUuid::fromRfc4122(encodedID);
            processedBytes += encodedID.size();

            #ifdef EXTRA_ERASE_DEBUGGING
                qCDebug(entities) << "    ---- EntityTree::processEraseMessageDetails() contains id:" << id;
            #endif

            EntityItemID entityID(id);
            ids.push_back(entityID);
        }

        bool force = sourceNode->isAllowedEditor();
        if (!force) {
            // someone who can't change locks deletes only what's unlocked and within their rights, children included;
            // the zone's edit filter still has its say on what is left
            ids.erase(std::remove_if(ids.begin(), ids.end(), [&](const EntityItemID& entityID) {
                EntityItemPointer entity = findEntityByEntityItemID(entityID);
                if (entity && !senderMayDelete(sourceNode, entity)) {
                    qCDebug(entities) << "User [" << sourceNode->getUUID() << "] may not delete entity" << entityID;
                    return true;
                }
                return false;
            }), ids.end());
        }

        // An app's own simulation (and the physics server's, the same class) sends an erase for a world entity whose
        // lifetime it sees ending (PhysicalEntitySimulation::processDeadEntities): a second delete of what this server
        // ends by itself (EntitySimulation::expireMortalEntities), and from a sender who may change locks a forced one,
        // which took every child with it, past this server's set-down of the children that outlive their parent. So
        // an erase (that passed the rights above) of an entity whose lifetime has ended, or ends within
        // ERASE_AT_LIFETIME_END_MARGIN (the sender judges by its own clock), ends its lifetime NOW by that same path:
        // the entity goes this frame or the next, its outliving children set down. Never without effect: a lifetime
        // kept just ahead by edits doesn't keep the entity from an erase. An erase before that is a delete as ever.
        const quint64 lifetimeEndsBy = usecTimestampNow() + ERASE_AT_LIFETIME_END_MARGIN;
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](const EntityItemID& entityID) {
            EntityItemPointer entity = findEntityByEntityItemID(entityID);
            if (entity && _simulation && entity->isMortal() && entity->getExpiry() <= lifetimeEndsBy) {
                _simulation->endLifetimeNow(entity);
                return true;
            }
            return false;
        }), ids.end());

        bool ignoreWarnings = true;
        deleteEntitiesByID(ids, force, ignoreWarnings);
    }
    return (int)processedBytes;
}

EntityTreeElementPointer EntityTree::getContainingElement(const EntityItemID& entityItemID)  /*const*/ {
    EntityItemPointer entity;
    {
        QReadLocker locker(&_entityMapLock);
        entity = _entityMap.value(entityItemID);
    }
    if (entity) {
        return entity->getElement();
    }
    return EntityTreeElementPointer(nullptr);
}

void EntityTree::addEntityMapEntry(EntityItemPointer entity) {
    EntityItemID id = entity->getEntityItemID();
    QWriteLocker locker(&_entityMapLock);
    EntityItemPointer otherEntity = _entityMap.value(id);
    if (otherEntity) {
        qCWarning(entities) << "EntityTree::addEntityMapEntry() found pre-existing id " << id;
        assert(false);
        return;
    }
    _entityMap.insert(id, entity);
}

void EntityTree::clearEntityMapEntry(const EntityItemID& id) {
    QWriteLocker locker(&_entityMapLock);
    _entityMap.remove(id);
}

void EntityTree::debugDumpMap() {
    // QHash's are implicitly shared, so we make a shared copy and use that instead.
    // This way we might be able to avoid both a lock and a true copy.
    QHash<EntityItemID, EntityItemPointer> localMap(_entityMap);
    qCDebug(entities) << "EntityTree::debugDumpMap() --------------------------";
    QHashIterator<EntityItemID, EntityItemPointer> i(localMap);
    while (i.hasNext()) {
        i.next();
        qCDebug(entities) << i.key() << ": " << i.value()->getElement().get();
    }
    qCDebug(entities) << "-----------------------------------------------------";
}

class ContentsDimensionOperator : public RecurseOctreeOperator {
public:
    virtual bool preRecursion(const OctreeElementPointer& element) override;
    virtual bool postRecursion(const OctreeElementPointer& element) override { return true; }
    glm::vec3 getDimensions() const { return _contentExtents.size(); }
    float getLargestDimension() const { return _contentExtents.largestDimension(); }
private:
    Extents _contentExtents;
};

bool ContentsDimensionOperator::preRecursion(const OctreeElementPointer& element) {
    EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
    entityTreeElement->expandExtentsToContents(_contentExtents);
    return true;
}

glm::vec3 EntityTree::getContentsDimensions() {
    ContentsDimensionOperator theOperator;
    recurseTreeWithOperator(&theOperator);
    return theOperator.getDimensions();
}

float EntityTree::getContentsLargestDimension() {
    ContentsDimensionOperator theOperator;
    recurseTreeWithOperator(&theOperator);
    return theOperator.getLargestDimension();
}

class DebugOperator : public RecurseOctreeOperator {
public:
    virtual bool preRecursion(const OctreeElementPointer& element) override;
    virtual bool postRecursion(const OctreeElementPointer& element) override { return true; }
};

bool DebugOperator::preRecursion(const OctreeElementPointer& element) {
    EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
    qCDebug(entities) << "EntityTreeElement [" << entityTreeElement.get() << "]";
    entityTreeElement->debugDump();
    return true;
}

void EntityTree::dumpTree() {
    DebugOperator theOperator;
    recurseTreeWithOperator(&theOperator);
}

class PruneOperator : public RecurseOctreeOperator {
public:
    virtual bool preRecursion(const OctreeElementPointer& element) override { return true; }
    virtual bool postRecursion(const OctreeElementPointer& element) override;
};

bool PruneOperator::postRecursion(const OctreeElementPointer& element) {
    EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
    entityTreeElement->pruneChildren();
    return true;
}

void EntityTree::pruneTree() {
    PruneOperator theOperator;
    recurseTreeWithOperator(&theOperator);
}


QByteArray EntityTree::remapActionDataIDs(QByteArray actionData, QHash<EntityItemID, EntityItemID>& map) {
    if (actionData.isEmpty()) {
        return actionData;
    }
    if (!actionDataIsSound(actionData)) {
        // a paste or an import doesn't carry action data that isn't sound
        return QByteArray();
    }

    QVector<QByteArray> serializedActions;
    readActionDataEntries(actionData, serializedActions);

    auto actionFactory = DependencyManager::get<EntityDynamicFactoryInterface>();

    QHash<QUuid, EntityDynamicPointer> remappedActions;
    foreach(QByteArray serializedAction, serializedActions) {
        QDataStream serializedActionStream(serializedAction);
        hifi::stream::pin(serializedActionStream);
        EntityDynamicType actionType;
        QUuid oldActionID;
        serializedActionStream >> actionType;
        serializedActionStream >> oldActionID;
        EntityDynamicPointer action = actionFactory->factoryBA(nullptr, serializedAction);
        if (action) {
            action->remapIDs(map);
            remappedActions[action->getID()] = action;
        }
    }

    QVector<QByteArray> remappedSerializedActions;

    QHash<QUuid, EntityDynamicPointer>::const_iterator i = remappedActions.begin();
    while (i != remappedActions.end()) {
        EntityDynamicPointer action = i.value();
        QByteArray bytesForAction = action->serialize();
        remappedSerializedActions << bytesForAction;
        i++;
    }

    QByteArray result;
    QDataStream remappedSerializedActionsStream(&result, QIODevice::WriteOnly);
    hifi::stream::pin(remappedSerializedActionsStream);
    remappedSerializedActionsStream << remappedSerializedActions;
    return result;
}

QVector<EntityItemID> EntityTree::sendEntities(EntityEditPacketSender* packetSender, EntityTreePointer localTree,
                                               const QString& entityHostType, float x, float y, float z) {
    SendEntitiesOperationArgs args;
    args.ourTree = this;
    args.otherTree = localTree;
    args.root = glm::vec3(x, y, z);
    args.entityHostType = entityHostType;
    // If this is called repeatedly (e.g., multiple pastes with the same data), the new elements will clash unless we
    // use new identifiers.  We need to keep a map so that we can map parent identifiers correctly.
    QHash<EntityItemID, EntityItemID> map;

    args.map = &map;
    withReadLock([&] {
        recurseTreeWithOperation(sendEntitiesOperation, &args);
    });

    // The values from map are used as the list of successfully "sent" entities.  If some didn't actually make it,
    // pull them out.  Bogus entries could happen if part of the imported data makes some reference to an entity
    // that isn't in the data being imported.  For those that made it, fix up their queryAACubes and send an
    // add-entity packet to the server.

    // fix the queryAACubes of any children that were read in before their parents, get them into the correct element
    MovingEntitiesOperator moveOperator;
    QHash<EntityItemID, EntityItemID>::iterator i = map.begin();
    while (i != map.end()) {
        EntityItemID newID = i.value();
        EntityItemPointer entity = localTree->findEntityByEntityItemID(newID);
        if (entity) {
            if (!entity->getParentID().isNull()) {
                addToNeedsParentFixupList(entity);
            }
            entity->forceQueryAACubeUpdate();
            entity->updateQueryAACube();
            moveOperator.addEntityToMoveList(entity, entity->getQueryAACube());
            i++;
        } else {
            i = map.erase(i);
        }
    }
    if (moveOperator.hasMovingEntities()) {
        PerformanceTimer perfTimer("recurseTreeWithOperator");
        localTree->recurseTreeWithOperator(&moveOperator);
    }

    if (!_serverlessDomain) {
        // send add-entity packets to the server
        i = map.begin();
        while (i != map.end()) {
            EntityItemID newID = i.value();
            EntityItemPointer entity = localTree->findEntityByEntityItemID(newID);
            if (entity) {
                // queue the packet to send to the server
                entity->updateQueryAACube();
                EntityItemProperties properties = entity->getProperties();
                properties.markAllChanged(); // so the entire property set is considered new, since we're making a new entity
                packetSender->queueEditEntityMessage(PacketType::EntityAdd, localTree, newID, properties);
                i++;
            } else {
                i = map.erase(i);
            }
        }
        packetSender->releaseQueuedMessages();
    }

    return map.values().toVector();
}

bool EntityTree::sendEntitiesOperation(const OctreeElementPointer& element, void* extraData) {
    SendEntitiesOperationArgs* args = static_cast<SendEntitiesOperationArgs*>(extraData);
    EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);

    auto getMapped = [&args](EntityItemID oldID) {
        if (oldID.isNull()) {
            return EntityItemID();
        }

        QHash<EntityItemID, EntityItemID>::iterator iter = args->map->find(oldID);
        if (iter == args->map->end()) {
            EntityItemID newID;
            if (oldID == AVATAR_SELF_ID) {
                auto nodeList = DependencyManager::get<NodeList>();
                newID = EntityItemID(nodeList->getSessionUUID());
            } else {
                newID = QUuid::createUuid();
            }
            args->map->insert(oldID, newID);
            return newID;
        }
        return iter.value();
    };

    entityTreeElement->forEachEntity([&args, &getMapped, &element](EntityItemPointer item) {
        EntityItemID oldID = item->getEntityItemID();
        EntityItemID newID = getMapped(oldID);
        EntityItemProperties properties = item->getProperties();

        properties.setEntityHostTypeFromString(args->entityHostType);
        if (properties.getEntityHostType() == entity::HostType::AVATAR) {
            properties.setOwningAvatarID(AVATAR_SELF_ID);
        }

        EntityItemID oldParentID = properties.getParentID();
        if (oldParentID.isInvalidID()) {  // no parent
            properties.setPosition(properties.getPosition() + args->root);
        } else {
            EntityItemPointer parentEntity = args->ourTree->findEntityByEntityItemID(oldParentID);
            if (parentEntity || oldParentID == AVATAR_SELF_ID) { // map the parent
                properties.setParentID(getMapped(oldParentID));
                // But do not add root offset in this case.
            } else { // Should not happen, but let's try to be helpful...
                item->globalizeProperties(properties, "Cannot find %3 parent of %2 %1", args->root);
            }
        }
        // the other entity references (a car's Track): to the target's copy when it is copied too, whichever of the two
        // comes first here; a target outside the copy is kept
        EntityReferences::remapCopied(properties, [&args, &getMapped](const QUuid& target) {
            return args->ourTree->findEntityByEntityItemID(EntityItemID(target)) ? QUuid(getMapped(EntityItemID(target)))
                                                                                 : QUuid();
        });

        QByteArray actionData = properties.getActionData();
        properties.setActionData(remapActionDataIDs(actionData, *args->map));

        // set creation time to "now" for imported entities
        properties.setCreated(usecTimestampNow());

        EntityTreeElementPointer entityTreeElement = std::static_pointer_cast<EntityTreeElement>(element);
        EntityTreePointer tree = entityTreeElement->getTree();

        // also update the local tree instantly (note: this is not our tree, but an alternate tree)
        if (args->otherTree) {
            args->otherTree->withWriteLock([&] {
                EntityItemPointer entity = args->otherTree->addEntity(newID, properties);
                if (entity) {
                    entity->deserializeActions();
                }
                // else: there was an error adding this entity
            });
        }
        return newID;
    });

    return true;
}

bool EntityTree::writeToMap(QVariantMap& entityDescription, OctreeElementPointer element, bool skipDefaultValues,
                            bool skipThoseWithBadParents) {
    if (! entityDescription.contains("Entities")) {
        entityDescription["Entities"] = QVariantList();
    }
    entityDescription["DataVersion"] = _persistDataVersion;
    entityDescription["Id"] = _persistID;
    RecurseOctreeToMapOperator theOperator(entityDescription, element, skipDefaultValues,
                                            skipThoseWithBadParents, _myAvatar);
    withReadLock([&] {
        recurseTreeWithOperator(&theOperator);
    });
    return true;
}

void convertGrabUserDataToProperties(EntityItemProperties& properties) {
    GrabPropertyGroup& grabProperties = properties.getGrab();
    QJsonObject userData = QJsonDocument::fromJson(properties.getUserData().toUtf8()).object();

    QJsonValue grabbableKeyValue = userData["grabbableKey"];
    if (grabbableKeyValue.isObject()) {
        QJsonObject grabbableKey = grabbableKeyValue.toObject();

        QJsonValue wantsTrigger = grabbableKey["wantsTrigger"];
        if (wantsTrigger.isBool()) {
            grabProperties.setTriggerable(wantsTrigger.toBool());
        }
        QJsonValue triggerable = grabbableKey["triggerable"];
        if (triggerable.isBool()) {
            grabProperties.setTriggerable(triggerable.toBool());
        }
        QJsonValue grabbable = grabbableKey["grabbable"];
        if (grabbable.isBool()) {
            grabProperties.setGrabbable(grabbable.toBool());
        }
        QJsonValue ignoreIK = grabbableKey["ignoreIK"];
        if (ignoreIK.isBool()) {
            grabProperties.setGrabFollowsController(ignoreIK.toBool());
        }
        QJsonValue kinematic = grabbableKey["kinematic"];
        if (kinematic.isBool()) {
            grabProperties.setGrabKinematic(kinematic.toBool());
        }
        QJsonValue equippable = grabbableKey["equippable"];
        if (equippable.isBool()) {
            grabProperties.setEquippable(equippable.toBool());
        }

        grabProperties.setGrabDelegateToParent(true);

        if (grabbableKey["spatialKey"].isObject()) {
            QJsonObject spatialKey = grabbableKey["spatialKey"].toObject();
            grabProperties.setEquippable(true);
            if (spatialKey["leftRelativePosition"].isObject()) {
                grabProperties.setEquippableLeftPosition(qMapToVec3(spatialKey["leftRelativePosition"].toVariant()));
            }
            if (spatialKey["rightRelativePosition"].isObject()) {
                grabProperties.setEquippableRightPosition(qMapToVec3(spatialKey["rightRelativePosition"].toVariant()));
            }
            if (spatialKey["relativeRotation"].isObject()) {
                grabProperties.setEquippableLeftRotation(qMapToQuat(spatialKey["relativeRotation"].toVariant()));
                grabProperties.setEquippableRightRotation(qMapToQuat(spatialKey["relativeRotation"].toVariant()));
            }
        }
    }

    QJsonValue wearableValue = userData["wearable"];
    if (wearableValue.isObject()) {
        QJsonObject wearable = wearableValue.toObject();
        QJsonObject joints = wearable["joints"].toObject();
        if (joints["LeftHand"].isArray()) {
            QJsonArray leftHand = joints["LeftHand"].toArray();
            if (leftHand.size() == 2) {
                grabProperties.setEquippable(true);
                grabProperties.setEquippableLeftPosition(qMapToVec3(leftHand[0].toVariant()));
                grabProperties.setEquippableLeftRotation(qMapToQuat(leftHand[1].toVariant()));
            }
        }
        if (joints["RightHand"].isArray()) {
            QJsonArray rightHand = joints["RightHand"].toArray();
            if (rightHand.size() == 2) {
                grabProperties.setEquippable(true);
                grabProperties.setEquippableRightPosition(qMapToVec3(rightHand[0].toVariant()));
                grabProperties.setEquippableRightRotation(qMapToQuat(rightHand[1].toVariant()));
            }
        }
    }

    QJsonValue equipHotspotsValue = userData["equipHotspots"];
    if (equipHotspotsValue.isArray()) {
        QJsonArray equipHotspots = equipHotspotsValue.toArray();
        if (equipHotspots.size() > 0) {
            // just take the first one
            QJsonObject firstHotSpot = equipHotspots[0].toObject();
            QJsonObject joints = firstHotSpot["joints"].toObject();
            if (joints["LeftHand"].isArray()) {
                QJsonArray leftHand = joints["LeftHand"].toArray();
                if (leftHand.size() == 2) {
                    grabProperties.setEquippableLeftPosition(qMapToVec3(leftHand[0].toVariant()));
                    grabProperties.setEquippableLeftRotation(qMapToQuat(leftHand[1].toVariant()));
                }
            }
            if (joints["RightHand"].isArray()) {
                QJsonArray rightHand = joints["RightHand"].toArray();
                if (rightHand.size() == 2) {
                    grabProperties.setEquippable(true);
                    grabProperties.setEquippableRightPosition(qMapToVec3(rightHand[0].toVariant()));
                    grabProperties.setEquippableRightRotation(qMapToQuat(rightHand[1].toVariant()));
                }
            }
            QJsonValue indicatorURL = firstHotSpot["modelURL"];
            if (indicatorURL.isString()) {
                grabProperties.setEquippableIndicatorURL(indicatorURL.toString());
            }
            QJsonValue indicatorScale = firstHotSpot["modelScale"];
            if (indicatorScale.isDouble()) {
                grabProperties.setEquippableIndicatorScale(glm::vec3((float)indicatorScale.toDouble()));
            } else if (indicatorScale.isObject()) {
                grabProperties.setEquippableIndicatorScale(qMapToVec3(indicatorScale.toVariant()));
            }
            QJsonValue indicatorOffset = firstHotSpot["position"];
            if (indicatorOffset.isObject()) {
                grabProperties.setEquippableIndicatorOffset(qMapToVec3(indicatorOffset.toVariant()));
            }
        }
    }
}


// The entities of a saved world in an order where each comes after its parent (when its parent is among them), the
// file's order otherwise. A child added before its parent cannot place itself: its position is relative to a parent
// the tree does not hold yet, and the entity server takes a parent it does not hold for an avatar's and stops looking
// for it (fixupNeedsParentFixups). Tivoli Town's cottage fire, a particle effect whose query cube is worked out again
// as it is made, came 2,000 entities before its cottage, was filed by an empty cube in a 0.24 mm element at the
// origin and was never sent.
static QVariantList parentsBeforeChildren(const QVariantList& entities) {
    const int count = entities.size();
    QHash<QUuid, int> indexByID;
    indexByID.reserve(count);
    QVector<QUuid> parentIDs(count);
    for (int i = 0; i < count; ++i) {
        QVariantMap entity = entities[i].toMap();
        indexByID.insert(QUuid(entity.value("id").toString()), i);
        parentIDs[i] = QUuid(entity.value("parentID").toString());
    }
    const char UNPLACED = 0, ON_THE_WAY_UP = 1, PLACED = 2;
    QVector<char> state(count, UNPLACED);
    QVariantList ordered;
    ordered.reserve(count);
    std::vector<int> chain;
    for (int i = 0; i < count; ++i) {
        // up to the first ancestor already placed (or not in the file), then down again, the eldest first; a parenting
        // loop stops where it comes back to itself
        chain.clear();
        for (int j = i; j >= 0 && state[j] == UNPLACED; j = parentIDs[j].isNull() ? -1 : indexByID.value(parentIDs[j], -1)) {
            state[j] = ON_THE_WAY_UP;
            chain.push_back(j);
        }
        for (auto j = chain.rbegin(); j != chain.rend(); ++j) {
            ordered.push_back(entities[*j]);
            state[*j] = PLACED;
        }
    }
    return ordered;
}

bool EntityTree::readFromMap(QVariantMap& map, const bool isImport) {
    // These are needed to deal with older content (before adding inheritance modes)
    int contentVersion = map["Version"].toInt();

    if (map.contains("Id")) {
        _persistID = map["Id"].toUuid();
    }

    if (map.contains("DataVersion")) {
        _persistDataVersion = map["DataVersion"].toInt();
    }

    _namedPaths.clear();
    if (map.contains("Paths")) {
        QVariantMap namedPathsMap = map["Paths"].toMap();
        for(QVariantMap::const_iterator iter = namedPathsMap.begin(); iter != namedPathsMap.end(); ++iter) {
            QString namedPathName = iter.key();
            QString namedPathViewPoint = iter.value().toString();
            _namedPaths[namedPathName] = namedPathViewPoint;
        }
    }

    // map will have a top-level list keyed as "Entities".  This will be extracted
    // and iterated over.  Each member of this list is converted to a QVariantMap, then
    // to a PlainScriptValue, and then to EntityItemProperties.  These properties are used
    // to add the new entity to the EntityTree.
    QVariantList entitiesQList = parentsBeforeChildren(map["Entities"].toList());

    if (entitiesQList.length() == 0) {
        // Empty map or invalidly formed file.
        return false;
    }

    QMap<QUuid, QVector<QUuid>> cloneIDs;

    bool success = true;
    foreach (QVariant entityVariant, entitiesQList) {
        // QVariantMap --> PlainScriptValue --> EntityItemProperties --> Entity
        QVariantMap entityMap = entityVariant.toMap();

        // handle parentJointName for wearables
        if (_myAvatar && entityMap.contains("parentJointName") && entityMap.contains("parentID") &&
            QUuid(entityMap["parentID"].toString()) == AVATAR_SELF_ID) {

            entityMap["parentJointIndex"] = _myAvatar->getJointIndex(entityMap["parentJointName"].toString());

            qCDebug(entities) << "Found parentJointName " << entityMap["parentJointName"].toString() <<
                " mapped it to parentJointIndex " << entityMap["parentJointIndex"].toInt();
        }

        EntityItemProperties properties;
        properties.copyFromScriptValue(PlainScriptValue::fromVariant(entityMap), false);

        // an entity of a type this version does not have (PolyVox, removed 2026-10-23) is left out and the rest of the
        // world loads; it is not a failure of the file
        if (properties.getType() == EntityTypes::Unknown) {
            qCDebug(entities) << "Leaving out an entity of a type this version does not have:" << entityMap["type"].toString()
                              << entityMap["id"].toString();
            continue;
        }

        EntityItemID entityItemID;
        if (entityMap.contains("id")) {
            entityItemID = EntityItemID(QUuid(entityMap["id"].toString()));
        } else {
            entityItemID = EntityItemID(QUuid::createUuid());
        }

        // the server never serves a Web entity whose address isn't a web page's: a saved world's comes in without it
        if (getIsServer() && properties.getType() == EntityTypes::Web &&
            !WebEntityItem::isWebPageUrl(properties.getSourceUrl())) {
            qCDebug(entities) << "Web entity" << entityItemID << "loaded without its address, which isn't a web page's:"
                              << properties.getSourceUrl().left(200);
            properties.setSourceUrl(QString());
        }

        // nor a script or server scripts off ScriptAddressCheck's allow-list: a saved world's entity comes in without them
        if (getIsServer()) {
            QString refusal = script_address::refusalReason(properties.getScript());
            if (!refusal.isEmpty()) {
                qCDebug(entities) << "Entity" << entityItemID << "loaded without its script, which has" << refusal << ":"
                                  << properties.getScript().left(200);
                properties.setScript(ENTITY_ITEM_DEFAULT_SCRIPT);
            }
            refusal = script_address::refusalReason(properties.getServerScripts());
            if (!refusal.isEmpty()) {
                qCDebug(entities) << "Entity" << entityItemID << "loaded without its server scripts, which have" << refusal
                                  << ":" << properties.getServerScripts().left(200);
                properties.setServerScripts(ENTITY_ITEM_DEFAULT_SERVER_SCRIPTS);
            }
        }

        // Convert old clientOnly bool to new entityHostType enum
        // (must happen before setOwningAvatarID below)
        if (contentVersion < (int)EntityVersion::EntityHostTypes) {
            if (entityMap.contains("clientOnly")) {
                properties.setEntityHostType(entityMap["clientOnly"].toBool() ? entity::HostType::AVATAR : entity::HostType::DOMAIN);
            }
        }

        if (properties.getEntityHostType() == entity::HostType::AVATAR) {
            auto nodeList = DependencyManager::get<NodeList>();
            const QUuid myNodeID = nodeList->getSessionUUID();
            properties.setOwningAvatarID(myNodeID);
        }

        // Fix for older content not containing mode fields in the zones
        if (contentVersion < (int)EntityVersion::ZoneLightInheritModes && (properties.getType() == EntityTypes::EntityType::Zone)) {
            // The legacy version had no keylight mode - this is set to on
            properties.setKeyLightMode(COMPONENT_MODE_ENABLED);

            // The ambient URL has been moved from "keyLight" to "ambientLight"
            if (entityMap.contains("keyLight")) {
                QVariantMap keyLightObject = entityMap["keyLight"].toMap();
                properties.getAmbientLight().setAmbientURL(keyLightObject["ambientURL"].toString());
            }

            // Copy the skybox URL if the ambient URL is empty, as this is the legacy behaviour
            // Use skybox value only if it is not empty, else set ambientMode to inherit (to use default URL)
            properties.setAmbientLightMode(COMPONENT_MODE_ENABLED);
            if (properties.getAmbientLight().getAmbientURL() == "") {
                if (properties.getSkybox().getURL() != "") {
                    properties.getAmbientLight().setAmbientURL(properties.getSkybox().getURL());
                } else {
                    properties.setAmbientLightMode(COMPONENT_MODE_INHERIT);
                }
            }

            // The background should be enabled if the mode is skybox
            // Note that if the values are default then they are not stored in the JSON file
            if (entityMap.contains("backgroundMode") && (entityMap["backgroundMode"].toString() == "skybox")) {
                properties.setSkyboxMode(COMPONENT_MODE_ENABLED);
            } else {
                properties.setSkyboxMode(COMPONENT_MODE_INHERIT);
            }
        }

        // Convert old materials so that they use materialData instead of userData
        if (contentVersion < (int)EntityVersion::MaterialData && properties.getType() == EntityTypes::EntityType::Material) {
            if (properties.getMaterialURL().startsWith("userData")) {
                QString materialURL = properties.getMaterialURL();
                properties.setMaterialURL(materialURL.replace("userData", "materialData"));

                QJsonObject userData = QJsonDocument::fromJson(properties.getUserData().toUtf8()).object();
                QJsonObject materialData;
                QJsonValue materialVersion = userData["materialVersion"];
                if (!materialVersion.isNull()) {
                    materialData.insert("materialVersion", materialVersion);
                    userData.remove("materialVersion");
                }
                QJsonValue materials = userData["materials"];
                if (!materials.isNull()) {
                    materialData.insert("materials", materials);
                    userData.remove("materials");
                }

                properties.setMaterialData(QJsonDocument(materialData).toJson());
                properties.setUserData(QJsonDocument(userData).toJson());
            }
        }

        // Convert old cloneable entities so they use cloneableData instead of userData
        if (contentVersion < (int)EntityVersion::CloneableData) {
            QJsonObject userData = QJsonDocument::fromJson(properties.getUserData().toUtf8()).object();
            QJsonObject grabbableKey = userData["grabbableKey"].toObject();
            QJsonValue cloneable = grabbableKey["cloneable"];
            if (cloneable.isBool() && cloneable.toBool()) {
                QJsonValue cloneLifetime = grabbableKey["cloneLifetime"];
                QJsonValue cloneLimit = grabbableKey["cloneLimit"];
                QJsonValue cloneDynamic = grabbableKey["cloneDynamic"];
                QJsonValue cloneAvatarEntity = grabbableKey["cloneAvatarEntity"];

                // This is cloneable, we need to convert the properties
                properties.setCloneable(true);
                properties.setCloneLifetime(cloneLifetime.toInt());
                properties.setCloneLimit(cloneLimit.toInt());
                properties.setCloneDynamic(cloneDynamic.toBool());
                properties.setCloneAvatarEntity(cloneAvatarEntity.toBool());
            }
        }

        // convert old grab-related userData to new grab properties
        if (contentVersion < (int)EntityVersion::GrabProperties) {
            convertGrabUserDataToProperties(properties);
        }

        // Zero out the spread values that were fixed in version ParticleEntityFix so they behave the same as before
        if (contentVersion < (int)EntityVersion::ParticleEntityFix) {
            properties.setRadiusSpread(0.0f);
            properties.setAlphaSpread(0.0f);
            properties.setColorSpread({0, 0, 0});
        }

        if (contentVersion < (int)EntityVersion::FixPropertiesFromCleanup) {
            if (entityMap.contains("created")) {
                quint64 created = QDateTime::fromString(entityMap["created"].toString().trimmed(), Qt::ISODate).toMSecsSinceEpoch() * 1000;
                properties.setCreated(created);
            }
        }

        // a world file from a link, or an import into a world that isn't local: an address naming a file on this
        // computer is emptied as it would be from the wire
        if (_refusesContentFromThisComputer.load()) {
            warnRefusedAddresses(entityItemID, EntityContentAddresses::clearThisComputer(properties));
        }

        EntityItemPointer entity = addEntity(entityItemID, properties, isImport);
        if (!entity) {
            qCDebug(entities) << "adding Entity failed:" << entityItemID << properties.getType();
            success = false;
        }

        if (entity) {
            const QUuid& cloneOriginID = entity->getCloneOriginID();
            if (!cloneOriginID.isNull()) {
                cloneIDs[cloneOriginID].push_back(entity->getEntityItemID());
            }
        }
    }

    for (const auto& entityID : cloneIDs.keys()) {
        auto entity = findEntityByID(entityID);
        if (entity) {
            entity->setCloneIDs(cloneIDs.value(entityID));
        }
    }

    return success;
}

bool EntityTree::writeToJSON(QString& jsonString, const OctreeElementPointer& element) {
    RecurseOctreeToJSONOperator theOperator(element, jsonString);
    withReadLock([&] {
        recurseTreeWithOperator(&theOperator);
    });

    jsonString = theOperator.getJson();
    return true;
}

void EntityTree::resetClientEditStats() {
    _treeResetTime = usecTimestampNow();
    _maxEditDelta = 0;
    _totalEditDeltas = 0;
    _totalTrackedEdits = 0;
}



void EntityTree::trackIncomingEntityLastEdited(quint64 lastEditedTime, int bytesRead) {
    // we don't want to track all edit deltas, just those edits that have happend
    // since we connected to this domain. This will filter out all previously created
    // content and only track new edits
    if (lastEditedTime > _treeResetTime) {
        quint64 now = usecTimestampNow();
        quint64 sinceEdit = now - lastEditedTime;

        _totalEditDeltas += sinceEdit;
        _totalEditBytes += bytesRead;
        _totalTrackedEdits++;
        if (sinceEdit > _maxEditDelta) {
            _maxEditDelta = sinceEdit;
        }
    }
}

int EntityTree::getJointIndex(const QUuid& entityID, const QString& name) const {
    EntityTree* nonConstThis = const_cast<EntityTree*>(this);
    EntityItemPointer entity = nonConstThis->findEntityByEntityItemID(entityID);
    if (!entity) {
        return -1;
    }
    return entity->getJointIndex(name);
}

QStringList EntityTree::getJointNames(const QUuid& entityID) const {
    EntityTree* nonConstThis = const_cast<EntityTree*>(this);
    EntityItemPointer entity = nonConstThis->findEntityByEntityItemID(entityID);
    if (!entity) {
        return QStringList();
    }
    return entity->getJointNames();
}

QVariantMap EntityTree::getModelExtras(const QUuid& entityID) const {
    EntityTree* nonConstThis = const_cast<EntityTree*>(this);
    EntityItemPointer entity = nonConstThis->findEntityByEntityItemID(entityID);
    if (!entity) {
        return QVariantMap();
    }
    return entity->getModelExtras();
}

std::function<QObject*(const QUuid&)> EntityTree::_getEntityObjectOperator = nullptr;
std::function<QSizeF(const QUuid&, const QString&)> EntityTree::_textSizeOperator = nullptr;
std::function<bool()> EntityTree::_areEntityClicksCapturedOperator = nullptr;
std::function<void(const QUuid&, const QVariant&)> EntityTree::_emitScriptEventOperator = nullptr;
std::function<void(const QUuid&, const QVariant&)> EntityTree::_sendToQmlOperator = nullptr;
std::function<glm::vec3(const QUuid&)> EntityTree::_getUnscaledDimensionsForIDOperator = nullptr;

QObject* EntityTree::getEntityObject(const QUuid& id) {
    if (_getEntityObjectOperator) {
        return _getEntityObjectOperator(id);
    }
    return nullptr;
}

QSizeF EntityTree::textSize(const QUuid& id, const QString& text) {
    if (_textSizeOperator) {
        return _textSizeOperator(id, text);
    }
    return QSizeF(0.0f, 0.0f);
}

bool EntityTree::areEntityClicksCaptured() {
    if (_areEntityClicksCapturedOperator) {
        return _areEntityClicksCapturedOperator();
    }
    return false;
}

void EntityTree::emitScriptEvent(const QUuid& id, const QVariant& message) {
    if (_emitScriptEventOperator) {
        _emitScriptEventOperator(id, message);
    }
}

void EntityTree::sendToQml(const QUuid& id, const QVariant& message) {
    if (_sendToQmlOperator) {
        _sendToQmlOperator(id, message);
    }
}

glm::vec3 EntityTree::getUnscaledDimensionsForID(const QUuid& id) {
    if (_getUnscaledDimensionsForIDOperator) {
        return _getUnscaledDimensionsForIDOperator(id);
    }
    return glm::vec3(1.0f);
}

AACube EntityTree::updateEntityQueryAACubeWorker(SpatiallyNestablePointer object, EntityEditPacketSender* packetSender,
                                               MovingEntitiesOperator& moveOperator, bool force, bool tellServer) {
    glm::vec3 min(FLT_MAX);
    glm::vec3 max(-FLT_MAX);

    // if the queryBox has changed, tell the entity-server
    EntityItemPointer entity = std::dynamic_pointer_cast<EntityItem>(object);
    if (entity) {
        bool queryAACubeChanged = false;
        if (!entity->hasChildren()) {
            queryAACubeChanged = entity->updateQueryAACube(false);
            AACube entityAACube = entity->getQueryAACube();
            min = glm::min(min, entityAACube.getMinimumPoint());
            max = glm::max(max, entityAACube.getMaximumPoint());
        } else {
            object->forEachChild([&](SpatiallyNestablePointer descendant) {
                AACube entityAACube = updateEntityQueryAACubeWorker(descendant, packetSender, moveOperator, force, tellServer);
                min = glm::min(min, entityAACube.getMinimumPoint());
                max = glm::max(max, entityAACube.getMaximumPoint());
            });
            queryAACubeChanged = entity->updateQueryAACubeWithDescendantAACube(AACube(Extents(min, max)), false);
            AACube newCube = entity->getQueryAACube();
            min = glm::min(min, newCube.getMinimumPoint());
            max = glm::max(max, newCube.getMaximumPoint());
        }

        if (queryAACubeChanged || force) {
            bool success;
            AACube newCube = entity->getQueryAACube(success);
            if (success) {
                moveOperator.addEntityToMoveList(entity, newCube);
            }
            // send an edit packet to update the entity-server about the queryAABox.  We only do this for domain-hosted
            // entities, as we don't want to flood the update pipeline with AvatarEntity updates, so we assume
            // others have all info required to properly update queryAACube of AvatarEntities on their end
            if (tellServer && packetSender && entity->isDomainEntity()) {
                quint64 now = usecTimestampNow();
                EntityItemProperties properties = entity->getProperties();
                properties.setQueryAACubeDirty();
                // the location too, unless another simulates it: this peer's view of it lags its owner's, the entity
                // server squashes a non-owner's location, and one the physics server holds would take it as an
                // explicit edit, a teleport (PHYSICS.md round 7); a crew walking a deck moves the deck's queryAACube
                QUuid simulatorID = entity->getSimulatorID();
                if (simulatorID.isNull() || simulatorID == DependencyManager::get<NodeList>()->getSessionUUID()) {
                    properties.setLocationDirty();
                }
                properties.setLastEdited(now);

                packetSender->queueEditEntityMessage(PacketType::EntityEdit, getThisPointer(), entity->getID(), properties);
                entity->setLastEdited(now); // so we ignore the echo from the server
                entity->setLastBroadcast(now); // for debug/physics status icons
            }

            entity->markDirtyFlags(Simulation::DIRTY_POSITION);
            entityChanged(entity);
        }
    } else {
        // if we're called on a non-entity, we might still have entity descendants
        object->forEachChild([&](SpatiallyNestablePointer descendant) {
            AACube entityAACube = updateEntityQueryAACubeWorker(descendant, packetSender, moveOperator, force, tellServer);
            min = glm::min(min, entityAACube.getMinimumPoint());
            max = glm::max(max, entityAACube.getMaximumPoint());
        });
    }

    return AACube(Extents(min, max));
}

void EntityTree::updateEntityQueryAACube(SpatiallyNestablePointer object, EntityEditPacketSender* packetSender,
                                         bool force, bool tellServer) {
    // This is used when something other than a script or physics moves an entity.  We need to put it in the
    // correct place in our local octree, update its and its children's queryAACubes, and send an edit
    // packet to the entity-server.
    MovingEntitiesOperator moveOperator;

    updateEntityQueryAACubeWorker(object, packetSender, moveOperator, force, tellServer);

    if (moveOperator.hasMovingEntities()) {
        PerformanceTimer perfTimer("recurseTreeWithOperator");
        recurseTreeWithOperator(&moveOperator);
    }
}
