//
//  EntitySimulation.cpp
//  libraries/entities/src
//
//  Created by Andrew Meadows on 2014.11.24
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "EntitySimulation.h"

#include <AACube.h>
#include <Profile.h>

#include "EntitiesLogging.h"
#include "MovingEntitiesOperator.h"

void EntitySimulation::setEntityTree(EntityTreePointer tree) {
    if (_entityTree && _entityTree != tree) {
        _entitiesToSort.clear();
        _simpleKinematicEntities.clear();
        _changedEntities.clear();
        _entitiesToUpdate.clear();
        _mortalEntities.clear();
        _nextExpiry = std::numeric_limits<uint64_t>::max();
    }
    _entityTree = tree;
}

void EntitySimulation::updateEntities() {
    PerformanceTimer perfTimer("EntitySimulation::updateEntities");
    QMutexLocker lock(&_mutex);
    uint64_t now = usecTimestampNow();

    // these methods may accumulate entries in _entitiesToBeDeleted
    expireMortalEntities(now);
    callUpdateOnEntitiesThatNeedIt(now);
    moveSimpleKinematics(now);
    sortEntitiesThatMoved();
    processDeadEntities();
}

void EntitySimulation::removeEntityFromInternalLists(EntityItemPointer entity) {
    // protected: _mutex lock is guaranteed
    // remove from all internal lists except _deadEntitiesToRemoveFromTree
    _entitiesToSort.remove(entity);
    _simpleKinematicEntities.remove(entity);
    _allEntities.remove(entity);
    _entitiesToUpdate.remove(entity);
    _mortalEntities.remove(entity);
    entity->setSimulated(false);
}

void EntitySimulation::prepareEntityForDelete(EntityItemPointer entity) {
    assert(entity);
    assert(entity->isDead());
    if (entity->isSimulated()) {
        QMutexLocker lock(&_mutex);
        removeEntityFromInternalLists(entity);
        if (entity->getElement()) {
            _deadEntitiesToRemoveFromTree.insert(entity);
            _entityTree->cleanupCloneIDs(entity->getEntityItemID());
        }
    }
}

// protected
void EntitySimulation::expireMortalEntities(uint64_t now) {
    if (now > _nextExpiry) {
        PROFILE_RANGE_EX(simulation_physics, "ExpireMortals", 0xffff00ff, (uint64_t)_mortalEntities.size());
        // only search for expired entities if we expect to find one
        _nextExpiry = std::numeric_limits<uint64_t>::max();
        QMutexLocker lock(&_mutex);
        SetOfEntities::iterator itemItr = _mortalEntities.begin();
        while (itemItr != _mortalEntities.end()) {
            EntityItemPointer entity = *itemItr;
            uint64_t expiry = entity->getExpiry();
            if (expiry < now) {
                itemItr = _mortalEntities.erase(itemItr);
                entity->die();
                prepareEntityForDelete(entity);
            } else {
                if (expiry < _nextExpiry) {
                    // remember the smallest _nextExpiry so we know when to start the next search
                    _nextExpiry = expiry;
                }
                ++itemItr;
            }
        }
        if (_mortalEntities.size() < 1) {
            _nextExpiry = -1;
        }
    }
}

void EntitySimulation::endLifetimeNow(const EntityItemPointer& entity) {
    QMutexLocker lock(&_mutex);
    _mortalEntities.remove(entity);
    if (!entity->isDead()) {
        entity->die();
        prepareEntityForDelete(entity);
    }
}

// protected
void EntitySimulation::callUpdateOnEntitiesThatNeedIt(uint64_t now) {
    PerformanceTimer perfTimer("updatingEntities");
    QMutexLocker lock(&_mutex);
    SetOfEntities::iterator itemItr = _entitiesToUpdate.begin();
    while (itemItr != _entitiesToUpdate.end()) {
        EntityItemPointer entity = *itemItr;
        // TODO: catch transition from needing update to not as a "change"
        // so we don't have to scan for it here.
        if (!entity->needsToCallUpdate()) {
            itemItr = _entitiesToUpdate.erase(itemItr);
        } else {
            entity->update(now);
            ++itemItr;
        }
    }
}

// protected
void EntitySimulation::sortEntitiesThatMoved() {
    PROFILE_RANGE_EX(simulation_physics, "SortTree", 0xffff00ff, (uint64_t)_entitiesToSort.size());
    // NOTE: this is only for entities that have been moved by THIS EntitySimulation.
    // External changes to entity position/shape are expected to be sorted outside of the EntitySimulation.
    MovingEntitiesOperator moveOperator;
    AACube domainBounds(glm::vec3((float)-HALF_TREE_SCALE), (float)TREE_SCALE);
    SetOfEntities::iterator itemItr = _entitiesToSort.begin();
    while (itemItr != _entitiesToSort.end()) {
        EntityItemPointer entity = *itemItr;
        // check to see if this movement has sent the entity outside of the domain.
        bool success;
        AACube newCube = entity->getQueryAACube(success);
        if (success && !domainBounds.touches(newCube)) {
            itemItr = _entitiesToSort.erase(itemItr);
            if (staysInWorldAtBounds(entity)) {
                // kept: parked inside the bounds by the simulation that has the last word, and filed at its new
                // place; left as it is, without a word, by every other simulation and when it has a parent
                if (keepEntityAtBounds(entity, domainBounds)) {
                    AACube parkedCube = entity->getQueryAACube(success);
                    if (success) {
                        moveOperator.addEntityToMoveList(entity, parkedCube);
                    }
                }
            } else {
                qCDebug(entities) << "Entity " << entity->getEntityItemID() << " moved out of domain bounds.";
                entity->die();
                prepareEntityForDelete(entity);
            }
        } else {
            moveOperator.addEntityToMoveList(entity, newCube);
            ++itemItr;
        }
    }
    if (moveOperator.hasMovingEntities()) {
        PerformanceTimer perfTimer("recurseTreeWithOperator");
        _entityTree->recurseTreeWithOperator(&moveOperator);
    }

    _entitiesToSort.clear();
}

// static
bool EntitySimulation::parkingLimitFor(const EntityItemPointer& entity, const AACube& domainBounds, float& limit) {
    // its own largest cube, not the query cube: that one grows with the entity's speed
    bool success;
    AACube cube = entity->getMaximumAACube(success);
    if (!success) {
        return false;
    }
    // far enough inside that its whole cube is inside: the cube's own size and a metre more
    const float PARKING_MARGIN = 1.0f;
    limit = glm::max(0.5f * domainBounds.getScale() - cube.getScale() - PARKING_MARGIN, 0.0f);
    return true;
}

// static
bool EntitySimulation::parkedPositionFor(const EntityItemPointer& entity, const AACube& domainBounds, const glm::vec3& from,
                                         glm::vec3& parked) {
    float limit;
    if (!parkingLimitFor(entity, domainBounds, limit)) {
        return false;
    }
    glm::vec3 center = domainBounds.calcCenter();
    parked = center + glm::clamp(from - center, -limit, limit);
    return true;
}

bool EntitySimulation::wouldOnlyParkAgain(const EntityItemPointer& entity, const glm::vec3& incoming) {
    const float BOUND = (float)HALF_TREE_SCALE;
    if (!glm::any(glm::greaterThanEqual(glm::abs(incoming), glm::vec3(BOUND)))) {
        return false;   // a place inside the bounds: an ordinary move, whoever makes it
    }
    if (entity->getDynamic() || !entity->getParentID().isNull() || !entity->getSimulatorID().isNull()
            || entity->hasLocalVelocity() || entity->hasLocalAngularVelocity() || !staysInWorldAtBounds(entity)) {
        return false;
    }
    const AACube domainBounds(glm::vec3(-BOUND), (float)TREE_SCALE);
    glm::vec3 parked;
    if (!parkedPositionFor(entity, domainBounds, incoming, parked)) {
        return false;
    }
    // A place that is not a number on one axis and at or beyond the bounds on another is dropped as well: the
    // compare below is false for it, and it is no place to move anything to.
    const float SAME_PLACE = 0.001f;   // a millimetre
    if (glm::distance2(parked, entity->getWorldPosition()) > SAME_PLACE * SAME_PLACE) {
        return false;   // it would be parked somewhere else along the bounds: a real move
    }
    // Counted, not written here: the caller holds the tree's write lock and not this simulation's, so the count is
    // atomic and its line is written from the simulation's own tick (logRepeatParksDropped).
    _repeatParksDropped.fetch_add(1, std::memory_order_relaxed);
    return true;
}

// static
bool EntitySimulation::isParkedAtBounds(const EntityItemPointer& entity) {
    if (entity->getDynamic() || !entity->getParentID().isNull() || !entity->getSimulatorID().isNull()
            || entity->hasLocalVelocity() || entity->hasLocalAngularVelocity() || !staysInWorldAtBounds(entity)) {
        return false;
    }
    const AACube domainBounds(glm::vec3((float)-HALF_TREE_SCALE), (float)TREE_SCALE);
    float limit;
    if (!parkingLimitFor(entity, domainBounds, limit)) {
        return false;
    }
    const float SAME_PLACE = 0.001f;   // a millimetre
    glm::vec3 fromCenter = glm::abs(entity->getWorldPosition() - domainBounds.calcCenter());
    return glm::any(glm::lessThanEqual(glm::abs(fromCenter - glm::vec3(limit)), glm::vec3(SAME_PLACE)));
}

bool EntitySimulation::parkedMoveNotTaken(const QUuid& entityID, quint64 now) {
    _parkedMovesNotTaken.fetch_add(1, std::memory_order_relaxed);
    const quint64 ANSWER_INTERVAL = USECS_PER_SECOND;
    const quint64 SWEEP_PERIOD = 60 * USECS_PER_SECOND;
    if (now - _parkedAnswerTableSwept > SWEEP_PERIOD) {
        // an answer older than the interval holds nothing back any more
        for (auto it = _parkedAnswerTimes.begin(); it != _parkedAnswerTimes.end();) {
            if (now > *it + ANSWER_INTERVAL) {
                it = _parkedAnswerTimes.erase(it);
            } else {
                ++it;
            }
        }
        _parkedAnswerTableSwept = now;
    }
    auto answered = _parkedAnswerTimes.find(entityID);
    if (answered == _parkedAnswerTimes.end()) {
        if (_parkedAnswerTimes.size() >= MAX_PARKED_ANSWER_ENTITIES) {
            return false;   // the table is full until its next sweep: not taken all the same, without an answer
        }
        _parkedAnswerTimes.insert(entityID, now);
        return true;
    }
    if (now < *answered + ANSWER_INTERVAL) {
        return false;
    }
    *answered = now;
    return true;
}

// protected: _mutex lock is guaranteed
// Every dropped update is in exactly one line: the first line follows the first drop at the next tick, and what a
// period gathers is written when the period ends, whether or not anything was dropped after it. The moves of a
// parked entity to the bounds that were not taken are in the same line, when there were any.
void EntitySimulation::logRepeatParksDropped(quint64 now, quint64 period) {
    quint64 total = _repeatParksDropped.load(std::memory_order_relaxed);
    quint64 notTaken = _parkedMovesNotTaken.load(std::memory_order_relaxed);
    if ((total == _repeatParksDroppedLogged && notTaken == _parkedMovesNotTakenLogged) || now - _repeatParkLogTime < period) {
        return;
    }
    if (notTaken == _parkedMovesNotTakenLogged) {
        qCInfo(entities) << (total - _repeatParksDroppedLogged)
            << "updates that would only have parked an entity again at the world's bounds were dropped";
    } else {
        quint64 answered = _parkedMovesAnswered.load(std::memory_order_relaxed);
        qCInfo(entities) << (total - _repeatParksDroppedLogged)
            << "updates that would only have parked an entity again at the world's bounds were dropped;"
            << (notTaken - _parkedMovesNotTakenLogged) << "moves of a parked entity to the bounds were not taken,"
            << (answered - _parkedMovesAnsweredLogged) << "of them answered with the entity as it is";
        _parkedMovesNotTakenLogged = notTaken;
        _parkedMovesAnsweredLogged = answered;
    }
    _repeatParksDroppedLogged = total;
    _repeatParkLogTime = now;
}

// protected: _mutex lock is guaranteed
// Parks an entity that left the world's bounds: once, in one change, it is put inside the bounds, stopped, made
// non-dynamic and given to no simulator, so that no simulation moves it again until someone makes it dynamic.
// An entity with a parent is left alone: it follows its parent.
bool EntitySimulation::parkEntityAtBounds(const EntityItemPointer& entity, const AACube& domainBounds) {
    if (!entity->getParentID().isNull()) {
        return false;
    }
    glm::vec3 position;
    if (!parkedPositionFor(entity, domainBounds, entity->getWorldPosition(), position)) {
        return false;
    }

    entity->setWorldPosition(position);
    entity->setWorldVelocity(Vectors::ZERO);
    entity->setWorldAngularVelocity(Vectors::ZERO);
    entity->setAcceleration(Vectors::ZERO);
    entity->setDynamic(false);
    entity->clearSimulationOwnership();
    // The change carries a new edit time, so that everyone who receives it takes the place and the speeds with the
    // rest (a receiver keeps its own for a state that is no newer than the last it took).
    const quint64 now = usecTimestampNow();
    entity->setLastEdited(std::max(now, entity->getLastEdited() + 1));
    // one decision for the whole family: its entity descendants come with it by their parent, and stop with it
    entity->forEachDescendant([&](const SpatiallyNestablePointer& descendant) {
        if (descendant->getNestableType() == NestableType::Entity) {
            EntityItemPointer child = std::static_pointer_cast<EntityItem>(descendant);
            child->setLocalVelocity(Vectors::ZERO);
            child->setLocalAngularVelocity(Vectors::ZERO);
            child->clearSimulationOwnership();
            child->setLastEdited(std::max(now, child->getLastEdited() + 1));
            child->markAsChangedOnServer();
            changeEntity(child);
        }
    });
    entity->updateQueryAACube();
    entity->markAsChangedOnServer();
    changeEntity(entity);

    // the line is limited: one for an entity in a minute, and for a limited number of entities in a minute
    const quint64 PARK_LOG_PERIOD = 60 * USECS_PER_SECOND;
    const int MAX_PARK_LOG_ENTITIES = 1000;
    if (now - _parkLogPeriodStart > PARK_LOG_PERIOD) {
        if (_parkLinesHeld > 0) {
            qCInfo(entities) << _parkLinesHeld << "more times an entity left the world's bounds and was parked";
        }
        _parkLogPeriodStart = now;
        _parkLoggedEntities.clear();
        _parkLinesHeld = 0;
    }
    if (_parkLoggedEntities.size() < MAX_PARK_LOG_ENTITIES && !_parkLoggedEntities.contains(entity->getID())) {
        _parkLoggedEntities.insert(entity->getID());
        qCInfo(entities) << "Entity" << entity->getEntityItemID() << "left the world's bounds: kept, parked at"
            << position.x << position.y << position.z << "with dynamic off";
    } else {
        ++_parkLinesHeld;
    }
    return true;
}

void EntitySimulation::addEntityToInternalLists(EntityItemPointer entity) {
    // protected: _mutex lock is guaranteed
    if (entity->isMortal()) {
        _mortalEntities.insert(entity);
        uint64_t expiry = entity->getExpiry();
        if (expiry < _nextExpiry) {
            _nextExpiry = expiry;
        }
    }
    if (entity->needsToCallUpdate()) {
        _entitiesToUpdate.insert(entity);
    }
    _allEntities.insert(entity);
    //if (entity->getEntityPriority() != EntityPriority::STATIC) 
    entity->setSimulated(true);
}

void EntitySimulation::addEntity(EntityItemPointer entity) {
    QMutexLocker lock(&_mutex);
    assert(entity);
    addEntityToInternalLists(entity);

    // DirtyFlags are used to signal changes to entities that have already been added,
    // so we can clear them for this entity which has just been added.
    entity->clearDirtyFlags();
}

void EntitySimulation::changeEntity(EntityItemPointer entity) {
    QMutexLocker lock(&_mutex);
    assert(entity);
    _changedEntities.insert(entity);
}

void EntitySimulation::processChangedEntities() {
    QMutexLocker lock(&_mutex);
    PROFILE_RANGE_EX(simulation_physics, "processChangedEntities", 0xffff00ff, (uint64_t)_changedEntities.size());
    for (auto& entity : _changedEntities) {
        if (entity->isSimulated()) {
            processChangedEntity(entity);
        }
    }
    _changedEntities.clear();
}

void EntitySimulation::processChangedEntity(const EntityItemPointer& entity) {
    uint32_t dirtyFlags = entity->getDirtyFlags();

    if (dirtyFlags & (Simulation::DIRTY_LIFETIME | Simulation::DIRTY_UPDATEABLE)) {
        if (dirtyFlags & Simulation::DIRTY_LIFETIME) {
            if (entity->isMortal()) {
                _mortalEntities.insert(entity);
                uint64_t expiry = entity->getExpiry();
                if (expiry < _nextExpiry) {
                    _nextExpiry = expiry;
                }
            } else {
                _mortalEntities.remove(entity);
            }
        }
        if (dirtyFlags & Simulation::DIRTY_UPDATEABLE) {
            if (entity->needsToCallUpdate()) {
                _entitiesToUpdate.insert(entity);
            } else {
                _entitiesToUpdate.remove(entity);
            }
        }
        entity->clearDirtyFlags(Simulation::DIRTY_LIFETIME | Simulation::DIRTY_UPDATEABLE);
    }
}

void EntitySimulation::clearEntities() {
    QMutexLocker lock(&_mutex);
    _entitiesToSort.clear();
    _simpleKinematicEntities.clear();
    _changedEntities.clear();
    _allEntities.clear();
    _deadEntitiesToRemoveFromTree.clear();
    _deadWaiting.clear();
    _entitiesToUpdate.clear();
    _mortalEntities.clear();
    _nextExpiry = std::numeric_limits<uint64_t>::max();
}

void EntitySimulation::moveSimpleKinematics(uint64_t now) {
    PROFILE_RANGE_EX(simulation_physics, "MoveSimples", 0xffff00ff, (uint64_t)_simpleKinematicEntities.size());
    SetOfEntities::iterator itemItr = _simpleKinematicEntities.begin();
    while (itemItr != _simpleKinematicEntities.end()) {
        EntityItemPointer entity = *itemItr;

        // The entity-server doesn't know where avatars are, so don't attempt to do simple extrapolation for
        // children of avatars.  See related code in EntityMotionState::remoteSimulationOutOfSync.
        bool ancestryIsKnown;
        entity->getMaximumAACube(ancestryIsKnown);
        bool hasAvatarAncestor = entity->hasAncestorOfType(NestableType::Avatar);

        bool isMoving = entity->isMovingRelativeToParent();
        if (isMoving && !entity->getPhysicsInfo() && ancestryIsKnown && !hasAvatarAncestor) {
            entity->simulate(now);
            if (ancestryIsKnown && !hasAvatarAncestor) {
                entity->updateQueryAACube();
            }
            _entitiesToSort.insert(entity);
            ++itemItr;
        } else {
            if (!isMoving && ancestryIsKnown && !hasAvatarAncestor) {
                // HACK: This catches most cases where the entity's QueryAACube (and spatial sorting in the EntityTree)
                // would otherwise be out of date at conclusion of its "unowned" simpleKinematicMotion.
                entity->updateQueryAACube();
                _entitiesToSort.insert(entity);
            }
            // the entity is no longer non-physical-kinematic
            itemItr = _simpleKinematicEntities.erase(itemItr);
        }
    }
}

void EntitySimulation::processDeadEntities() {
    if (_deadEntitiesToRemoveFromTree.empty() && _deadWaiting.empty()) {
        return;
    }
    if (_entityTree && _entityTree->getIsServer()) {
        // the entity server: a world entity with no lifetime of its own outlives a parent that goes
        // (EntityTree::deleteDeadEntities). A frame sets down a limited number: the dead entities it leaves wait, and
        // go first in the next frame, oldest first, so each one finishes. Everywhere else, as before.
        // (a waiting one is never among the newly dead: it is dead and out of this simulation's lists, so
        // prepareEntityForDelete, which wants it simulated, doesn't add it again)
        std::vector<EntityItemPointer> dead;
        dead.swap(_deadWaiting);
        dead.insert(dead.end(), _deadEntitiesToRemoveFromTree.begin(), _deadEntitiesToRemoveFromTree.end());
        _deadEntitiesToRemoveFromTree.clear();
        _deadWaiting = _entityTree->deleteDeadEntities(dead);
        return;
    }
    std::vector<EntityItemPointer> entitiesToDeleteImmediately;
    entitiesToDeleteImmediately.reserve(_deadEntitiesToRemoveFromTree.size());
    QUuid nullSessionID;
    foreach (auto entity, _deadEntitiesToRemoveFromTree) {
        entitiesToDeleteImmediately.push_back(entity);
        entity->collectChildrenForDelete(entitiesToDeleteImmediately, nullSessionID);
    }
    if (_entityTree) {
        _entityTree->deleteEntitiesByPointer(entitiesToDeleteImmediately);
    }
    _deadEntitiesToRemoveFromTree.clear();
}
