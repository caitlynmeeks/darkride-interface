//
//  EntitySimulation.h
//  libraries/entities/src
//
//  Created by Andrew Meadows on 2014.11.24
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_EntitySimulation_h
#define hifi_EntitySimulation_h

#include <atomic>
#include <limits>
#include <unordered_set>
#include <vector>

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QUuid>
#include <QtCore/QVariantMap>
#include <QVector>

#include <PerfStat.h>

#include "EntityItem.h"
#include "EntityTree.h"

using EntitySimulationPointer = std::shared_ptr<EntitySimulation>;
using VectorOfEntities = QVector<EntityItemPointer>;

// the EntitySimulation needs to know when these things change on an entity,
// so it can sort EntityItem or relay its state to the PhysicsEngine.
const int DIRTY_SIMULATION_FLAGS =
        Simulation::DIRTY_POSITION |
        Simulation::DIRTY_ROTATION |
        Simulation::DIRTY_LINEAR_VELOCITY |
        Simulation::DIRTY_ANGULAR_VELOCITY |
        Simulation::DIRTY_MASS |
        Simulation::DIRTY_COLLISION_GROUP |
        Simulation::DIRTY_MOTION_TYPE |
        Simulation::DIRTY_SHAPE |
        Simulation::DIRTY_LIFETIME |
        Simulation::DIRTY_UPDATEABLE |
        Simulation::DIRTY_MATERIAL |
        Simulation::DIRTY_SIMULATOR_ID;

class EntitySimulation : public QObject, public std::enable_shared_from_this<EntitySimulation> {
public:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    EntitySimulation() : _nextExpiry(std::numeric_limits<uint64_t>::max()), _entityTree(nullptr) { }
#else
    EntitySimulation() : _mutex(QMutex::Recursive), _nextExpiry(std::numeric_limits<uint64_t>::max()), _entityTree(nullptr) { }
#endif
    virtual ~EntitySimulation() { setEntityTree(nullptr); }

    inline EntitySimulationPointer getThisPointer() const {
        return std::const_pointer_cast<EntitySimulation>(shared_from_this());
    }

    /// \param tree pointer to EntityTree which is stored internally
    void setEntityTree(EntityTreePointer tree);

    virtual void updateEntities();

    // FIXME: remove these
    virtual void addDynamic(EntityDynamicPointer dynamic) {}
    virtual void removeDynamic(const QUuid dynamicID) {}
    virtual void applyDynamicChanges() {};

    /// \param entity pointer to EntityItem to be added
    /// \sideeffect sets relevant backpointers in entity, but maybe later when appropriate data structures are locked
    void addEntity(EntityItemPointer entity);

    /// \param entity pointer to EntityItem that may have changed in a way that would affect its simulation
    /// call this whenever an entity was changed from some EXTERNAL event (NOT by the EntitySimulation itself)
    void changeEntity(EntityItemPointer entity);

    virtual void clearEntities();
    // the driven vehicles' statistics (PHYSICS.md round 6), for test scripts: empty without a physics simulation
    virtual QVariantMap getVehicleStats() const { return QVariantMap(); }

    void moveSimpleKinematics(uint64_t now);

    EntityTreePointer getEntityTree() { return _entityTree; }

    virtual void prepareEntityForDelete(EntityItemPointer entity);

    void processChangedEntities();
    virtual void queueEraseDomainEntity(const QUuid& id) const { }

    // True when a place `incoming`, given to an entity that is parked at the world's bounds (not dynamic, at rest,
    // nobody simulating it, no parent), would only park it again exactly where it stands. The caller drops such an
    // update; it is counted here, and the simulation's tick writes the count (logRepeatParksDropped). Called under
    // the tree's write lock, without this simulation's _mutex: it reads the entity and adds to an atomic count only.
    bool wouldOnlyParkAgain(const EntityItemPointer& entity, const glm::vec3& incoming);
    quint64 getRepeatParksDropped() const { return _repeatParksDropped.load(std::memory_order_relaxed); }

    // True when the entity is parked at the world's bounds, as parkEntityAtBounds leaves one: not dynamic, at rest,
    // nobody simulating it, no parent, one that stays in the world, standing on its parking limit on an axis. It
    // only reads the entity: called under the tree's write lock, without this simulation's _mutex.
    static bool isParkedAtBounds(const EntityItemPointer& entity);
    // A move of a parked entity to the bounds that was not taken (EntityTree::updateEntity's server branch) is
    // counted here, and the simulation's tick writes the count with the other (logRepeatParksDropped). True when
    // the entity is to be sent to the sender as it is: at most once a second an entity, for at most
    // MAX_PARKED_ANSWER_ENTITIES entities at a time. `now` is the caller's one clock value for the update. Called
    // under the tree's write lock only, which also guards the table of the answers' times.
    bool parkedMoveNotTaken(const QUuid& entityID, quint64 now);
    void parkedMoveAnswered() { _parkedMovesAnswered.fetch_add(1, std::memory_order_relaxed); }
    quint64 getParkedMovesNotTaken() const { return _parkedMovesNotTaken.load(std::memory_order_relaxed); }
    quint64 getParkedMovesAnswered() const { return _parkedMovesAnswered.load(std::memory_order_relaxed); }

    // an entity's lifetime ended now, by the same path as its end in expireMortalEntities (its outliving children are
    // set down, not deleted with it): for an erase of an entity at or near its lifetime's end (EntityTree)
    void endLifetimeNow(const EntityItemPointer& entity);

protected:
    virtual void addEntityToInternalLists(EntityItemPointer entity);
    virtual void removeEntityFromInternalLists(EntityItemPointer entity);
    virtual void processChangedEntity(const EntityItemPointer& entity);
    virtual void processDeadEntities();

    void expireMortalEntities(uint64_t now);
    void callUpdateOnEntitiesThatNeedIt(uint64_t now);
    virtual void sortEntitiesThatMoved();

    // A permanent entity of the world is never deleted for having left the world's bounds: only an entity with a
    // lifetime, an avatar's or a client-only one is.
    static bool staysInWorldAtBounds(const EntityItemPointer& entity) {
        return entity->isDomainEntity() && !entity->isMortal();
    }
    // Called under _mutex for an entity that stays (above) and is wholly outside the bounds. The simulation that
    // has the last word on the world's entities (the entity server; a client whose world has no server) parks it
    // (parkEntityAtBounds) and returns true; every other simulation leaves it as it is and returns false.
    virtual bool keepEntityAtBounds(const EntityItemPointer& entity, const AACube& domainBounds) { return false; }
    bool parkEntityAtBounds(const EntityItemPointer& entity, const AACube& domainBounds);
    // how far from the bounds' centre a parked entity stands on an axis: inside the bounds by its own size and a metre
    static bool parkingLimitFor(const EntityItemPointer& entity, const AACube& domainBounds, float& limit);
    // the place parkEntityAtBounds gives an entity that stands at `from`: held to its parking limit on every axis
    static bool parkedPositionFor(const EntityItemPointer& entity, const AACube& domainBounds, const glm::vec3& from,
                                  glm::vec3& parked);
    // the parking's log line is limited (parkEntityAtBounds): the entities named in the current period
    quint64 _parkLogPeriodStart { 0 };
    QSet<QUuid> _parkLoggedEntities;
    int _parkLinesHeld { 0 };
    // Updates dropped because they would only have parked an entity again where it stands (wouldOnlyParkAgain). The
    // count is atomic: it is added to under the tree's write lock and read under _mutex. The two values of its line
    // are touched under _mutex only (logRepeatParksDropped, from the tick of the simulation that drops: at most one
    // line in `period`, none while nothing was dropped).
    void logRepeatParksDropped(quint64 now, quint64 period);
    std::atomic<quint64> _repeatParksDropped { 0 };
    quint64 _repeatParksDroppedLogged { 0 };
    quint64 _repeatParkLogTime { 0 };
    // Moves of a parked entity to the bounds that were not taken, and how many of them were answered with the
    // entity as it is (parkedMoveNotTaken): atomic counts as above, written in the same line. The table of when an
    // entity was last sent in answer is touched under the tree's write lock only, on an update that was not taken;
    // it never holds more than MAX_PARKED_ANSWER_ENTITIES entries, and those older than the answers' interval are
    // removed once a minute.
    static const int MAX_PARKED_ANSWER_ENTITIES = 1000;
    std::atomic<quint64> _parkedMovesNotTaken { 0 };
    std::atomic<quint64> _parkedMovesAnswered { 0 };
    quint64 _parkedMovesNotTakenLogged { 0 };
    quint64 _parkedMovesAnsweredLogged { 0 };
    QHash<QUuid, quint64> _parkedAnswerTimes;
    quint64 _parkedAnswerTableSwept { 0 };

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QRecursiveMutex _mutex;   // Qt 6 has no QMutex::Recursive; the same lock
#else
    QMutex _mutex{ QMutex::Recursive };
#endif

    SetOfEntities _entitiesToSort; // entities moved by simulation (and might need resort in EntityTree)
    SetOfEntities _simpleKinematicEntities; // entities undergoing non-colliding kinematic motion
    SetOfEntities _deadEntitiesToRemoveFromTree;
    std::vector<EntityItemPointer> _deadWaiting;   // the entity server's dead entities left for a later frame, oldest first

private:
    void moveSimpleKinematics();

    // We maintain multiple lists, each for its distinct purpose.
    // An entity may be in more than one list.
    std::unordered_set<EntityItemPointer> _changedEntities; // all changes this frame
    SetOfEntities _allEntities; // tracks all entities added the simulation
    SetOfEntities _entitiesToUpdate; // entities that need to call EntityItem::update()
    SetOfEntities _mortalEntities; // entities that have an expiry
    uint64_t _nextExpiry;

    // back pointer to EntityTree structure
    EntityTreePointer _entityTree;
};

#endif // hifi_EntitySimulation_h
