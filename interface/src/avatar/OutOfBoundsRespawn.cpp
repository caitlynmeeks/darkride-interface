//
//  OutOfBoundsRespawn.cpp
//  interface/src/avatar
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "OutOfBoundsRespawn.h"

#include <AddressManager.h>
#include <EntityScriptingInterface.h>
#include <EntityTree.h>
#include <GLMHelpers.h>
#include <PickFilter.h>
#include <RegisteredMetaTypes.h>

#include "Application.h"
#include "AvatarManager.h"
#include "DomainSession.h"
#include "InterfaceLogging.h"
#include "MyAvatar.h"
#include "scripting/WindowScriptingInterface.h"

namespace {

const int CHECK_MS = 500;
// falling this long without a break (each check lower than the one before) counts; no speed, so a slow fall in a
// world with low gravity counts the same
const int FALLING_CHECKS = 6;  // 3 s
// and this far below where the person last stood on something (meters)
const float BELOW_STOOD = 100.0f;
// zones the ray passes through on the way down, looked past: a pickable zone is no floor
const int MAX_ZONES_PASSED = 4;

}  // namespace

OutOfBoundsRespawn::OutOfBoundsRespawn() {
    _timer.setInterval(CHECK_MS);
    connect(&_timer, &QTimer::timeout, this, &OutOfBoundsRespawn::check);
    _timer.start();
}

void OutOfBoundsRespawn::restartFall() {
    _fallingChecks = 0;
    _hoverChecks = 0;
    _droppedDeep = false;
    _nextLookHeight = std::numeric_limits<float>::max();
    if (auto myAvatar = DependencyManager::get<AvatarManager>()->getMyAvatar()) {
        _lastHeight = myAvatar->getWorldPosition().y;
    }
}

void OutOfBoundsRespawn::check() {
    auto myAvatar = DependencyManager::get<AvatarManager>()->getMyAvatar();
    if (!myAvatar) {
        return;
    }
    if (!_watchingAvatar) {
        // a teleport (go to, a hop inside the world, the respawn itself) starts the count again
        connect(myAvatar.get(), &MyAvatar::positionGoneTo, this, &OutOfBoundsRespawn::restartFall);
        _watchingAvatar = true;
    }

    const glm::vec3 position = myAvatar->getWorldPosition();
    const bool lower = position.y < _lastHeight;
    _lastHeight = position.y;

    // nothing until the world has finished arriving; each arrival (a new world too) starts afresh where it lands
    if (!qApp->getDomainSession().isPhysicsEnabled()) {
        _arrived = false;
        _fallingChecks = 0;
        return;
    }
    if (!_arrived) {
        _arrived = true;
        _stoodHeight = position.y;
        _respawnedSinceStanding = false;
        _fallingChecks = 0;
        _hoverChecks = 0;
        _droppedDeep = false;
        _nextLookHeight = std::numeric_limits<float>::max();
        return;
    }

    const bool deep = position.y < _stoodHeight - BELOW_STOOD;
    // seated (a vehicle's driver or a seat's: the vehicle is the world's), or passing through floors on purpose
    if (myAvatar->isSeated() || !myAvatar->getCollisionsEnabled()) {
        // a vehicle that carried its rider this deep: when they get out there, it counts as a fall. A vehicle's seat
        // parents the rider to it (collisions off, not a sit); a person passing through floors on purpose has no parent
        if (deep && (myAvatar->isSeated() || !myAvatar->getParentID().isNull())) {
            _droppedDeep = true;
        }
        _fallingChecks = 0;
        _hoverChecks = 0;
        return;
    }
    const auto* controller = myAvatar->getCharacterController();
    if (!controller) {
        return;
    }
    switch (controller->getState()) {
        case CharacterController::State::Ground:
            _stoodHeight = position.y;
            _respawnedSinceStanding = false;
            _fallingChecks = 0;
            _hoverChecks = 0;
            _droppedDeep = false;
            _nextLookHeight = std::numeric_limits<float>::max();
            return;
        case CharacterController::State::InAir:
            _hoverChecks = 0;
            _droppedDeep = _droppedDeep || deep;
            _fallingChecks = lower ? _fallingChecks + 1 : 0;
            if (_fallingChecks < FALLING_CHECKS) {
                return;
            }
            break;
        case CharacterController::State::Hover:
            // the engine hovers an avatar with nothing under it (hover when unsupported): after falling or being carried
            // this deep, hovering there is as lost as falling. Flying down there on purpose never sets _droppedDeep
            _fallingChecks = 0;
            _hoverChecks = (_droppedDeep && deep) ? _hoverChecks + 1 : 0;
            if (_hoverChecks < FALLING_CHECKS) {
                return;
            }
            break;
        default:  // taking off, seated
            _fallingChecks = 0;
            _hoverChecks = 0;
            return;
    }

    if (!deep || _respawnedSinceStanding) {
        return;
    }
    if (position.y > _nextLookHeight) {
        return;
    }
    if (solidBelow(position)) {
        // a long drop onto a floor: look again only another fall's height lower, not every check
        _nextLookHeight = position.y - BELOW_STOOD;
        qCDebug(interfaceapp) << "Out-of-bounds respawn: solid below" << position.y << "; looking again at"
                              << _nextLookHeight;
        return;
    }

    // a world whose arrival point has nothing below it would bring the person back again and again: once, until
    // they stand on something
    _respawnedSinceStanding = true;
    const bool hovering = _hoverChecks > 0;
    _fallingChecks = 0;
    _hoverChecks = 0;
    qCDebug(interfaceapp) << "Out-of-bounds respawn: nothing solid below" << position
                          << (hovering ? "hovering after a fall or a ride" : "after falling")
                          << (_stoodHeight - position.y) << "m below where the avatar last stood; back to the arrival point";
    DependencyManager::get<AddressManager>()->handleLookupString(INDEX_PATH);
    // mary's words (11-17): no one's fault (often a kart), and where the person is now; nothing left to do
    DependencyManager::get<WindowScriptingInterface>()->displayAnnouncement(
        tr("You went over the edge of the world, so you're back where you arrived."));
}

bool OutOfBoundsRespawn::solidBelow(const glm::vec3& position) const {
    auto entities = DependencyManager::get<EntityScriptingInterface>();
    EntityTreePointer tree = entities->getEntityTree();
    if (!tree) {
        return true;  // can't tell: do nothing
    }
    // the world's own solid things, roughly (their bounds, not their triangles): a terrain counts, a zone doesn't
    const PickFilter filter(PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                            PickFilter::getBitMask(PickFilter::FlagBit::COLLIDABLE) |
                            PickFilter::getBitMask(PickFilter::FlagBit::COARSE));
    const PickRay down(position, -Vectors::UNIT_Y);
    QVector<EntityItemID> passed;
    for (int look = 0; look <= MAX_ZONES_PASSED; look++) {
        const RayToEntityIntersectionResult hit =
            entities->evalRayIntersectionVector(down, filter, QVector<EntityItemID>(), passed);
        if (!hit.intersects) {
            return false;
        }
        EntityItemPointer entity = tree->findEntityByID(hit.entityID);
        if (!entity || entity->getType() != EntityTypes::Zone) {
            return true;
        }
        passed.push_back(hit.entityID);
    }
    return true;  // zone after zone: leave it be
}
