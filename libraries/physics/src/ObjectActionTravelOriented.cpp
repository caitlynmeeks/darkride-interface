//
//  ObjectActionTravelOriented.cpp
//  libraries/physics/src
//
//  Created by Seth Alves 2015-6-5
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "ObjectActionTravelOriented.h"

#include <glm/gtc/quaternion.hpp>

#include <EntityItem.h>
#include <PhysicsHelpers.h>
#include <QVariantGLM.h>

#include <ActionDataCheck.h>
#include <ActionDataReader.h>
#include <shared/WireStream.h>
#include "PhysicsLogging.h"

const uint16_t ObjectActionTravelOriented::actionVersion = 1;

// Bullet let a body fall asleep below a per-body speed, which the engine set by motion type; Jolt has one world-wide
// threshold instead. The action keeps Bullet's numbers to decide when the motion it asks for has to wake the body.
const float BULLET_DEFAULT_ANGULAR_SLEEPING_THRESHOLD = 1.0f; // rad/s, what a static body kept

static float angularSleepingThreshold(const JPH::Body* body) {
    if (body->IsDynamic()) {
        return DYNAMIC_ANGULAR_SPEED_THRESHOLD;
    }
    if (body->IsKinematic()) {
        return KINEMATIC_ANGULAR_SPEED_THRESHOLD;
    }
    return BULLET_DEFAULT_ANGULAR_SLEEPING_THRESHOLD;
}


ObjectActionTravelOriented::ObjectActionTravelOriented(const QUuid& id, EntityItemPointer ownerEntity) :
    ObjectAction(DYNAMIC_TYPE_TRAVEL_ORIENTED, id, ownerEntity) {
    #if WANT_DEBUG
    qCDebug(physics) << "ObjectActionTravelOriented::ObjectActionTravelOriented";
    #endif
}

ObjectActionTravelOriented::~ObjectActionTravelOriented() {
    #if WANT_DEBUG
    qCDebug(physics) << "ObjectActionTravelOriented::~ObjectActionTravelOriented";
    #endif
}

void ObjectActionTravelOriented::updateActionWorker(float deltaTimeStep) {
    withReadLock([&] {
        auto ownerEntity = _ownerEntity.lock();
        if (!ownerEntity) {
            return;
        }
        void* physicsInfo = ownerEntity->getPhysicsInfo();
        if (!physicsInfo) {
            return;
        }
        ObjectMotionState* motionState = static_cast<ObjectMotionState*>(physicsInfo);
        JPH::Body* body = motionState->getBody();
        if (!body) {
            qCDebug(physics) << "ObjectActionTravelOriented::updateActionWorker no body";
            return;
        }
        const float MAX_TIMESCALE = 600.0f; // 10 min is a long time
        if (_angularTimeScale > MAX_TIMESCALE) {
            return;
        }

        // find normalized velocity
        glm::vec3 velocity = motionState->getBodyLinearVelocity();
        float speed = glm::length(velocity);
        const float TRAVEL_ORIENTED_TOO_SLOW = 0.001f; // meters / second
        if (speed < TRAVEL_ORIENTED_TOO_SLOW) {
            return;
        }
        glm::vec3 direction = glm::normalize(velocity);

        // find current angle of "forward"
        glm::vec3 bodyPosition;
        glm::quat orientation;
        motionState->getBodyTransform(bodyPosition, orientation);
        glm::vec3 forwardInWorldFrame = glm::normalize(orientation * _forward);

        // find the rotation that would line up direction and forward
        glm::quat neededRotation = glm::rotation(forwardInWorldFrame, direction);
        glm::quat rotationalTarget = neededRotation * orientation;

        glm::vec3 targetAngularVelocity(0.0f);

        float alignmentDot = glm::dot(orientation, rotationalTarget);
        const float ALMOST_ONE = 0.99999f;
        if (glm::abs(alignmentDot) < ALMOST_ONE) {
            glm::quat target = rotationalTarget;
            if (alignmentDot < 0.0f) {
                target = -target;
            }
            // if dQ is the incremental rotation that gets an object from Q0 to Q1 then:
            //
            //      Q1 = dQ * Q0
            //
            // solving for dQ gives:
            //
            //      dQ = Q1 * Q0^
            //
            // (the conjugate is the inverse of a unit quaternion, and glm::angle/axis are Bullet's getAngle/getAxis)
            glm::quat deltaQ = target * glm::conjugate(orientation);
            float angularSpeed = glm::angle(deltaQ) / _angularTimeScale;
            targetAngularVelocity = angularSpeed * glm::axis(deltaQ);
            if (angularSpeed > angularSleepingThreshold(body)) {
                activateBody();
            }
        }
        // this action is aggresively critically damped and defeats the current velocity
        if (finiteForBody(targetAngularVelocity)) {
            motionState->setBodyAngularVelocity(targetAngularVelocity);
        } else {
            bodyLeftAsItIs();
        }
    });
}

const float MIN_TIMESCALE = 0.1f;


bool ObjectActionTravelOriented::updateArguments(QVariantMap arguments) {
    glm::vec3 forward;
    float angularTimeScale;

    bool needUpdate = false;
    bool somethingChanged = ObjectDynamic::updateArguments(arguments);
    withReadLock([&]{
        bool ok = true;
        forward = EntityDynamicInterface::extractVec3Argument("travel oriented action", arguments, "forward", ok, true);
        if (!ok) {
            forward = _forward;
        }
        ok = true;
        angularTimeScale =
            EntityDynamicInterface::extractFloatArgument("travel oriented action", arguments, "angularTimeScale", ok, false);
        if (!ok) {
            angularTimeScale = _angularTimeScale;
        }

        if (somethingChanged ||
            forward != _forward ||
            angularTimeScale != _angularTimeScale) {
            // something changed
            needUpdate = true;
        }
    });

    if (needUpdate) {
        withWriteLock([&] {
            _forward = forward;
            _angularTimeScale = glm::max(MIN_TIMESCALE, glm::abs(angularTimeScale));
            _active = (_forward != glm::vec3());

            auto ownerEntity = _ownerEntity.lock();
            if (ownerEntity) {
                ownerEntity->setDynamicDataDirty(true);
                ownerEntity->setDynamicDataNeedsTransmit(true);
            }
        });
        activateBody();
    }

    return true;
}

/**jsdoc
 * The <code>"travel-oriented"</code> {@link Entities.ActionType|ActionType} orients an entity to align with its direction of 
 * travel.
 * It has arguments in addition to the common {@link Entities.ActionArguments|ActionArguments}:
 *
 * @typedef {object} Entities.ActionArguments-TravelOriented
 * @property {Vec3} forward=0,0,0 - The axis of the entity to align with the entity's direction of travel.
 * @property {number} angularTimeScale=0.1 - Controls how long it takes for the entity's orientation to catch up with the 
 *     direction of travel. The value is the time for the action to catch up to 1/e = 0.368 of the target value, where the 
 *     action is applied using an exponential decay.
 */
QVariantMap ObjectActionTravelOriented::getArguments() {
    QVariantMap arguments = ObjectDynamic::getArguments();
    withReadLock([&] {
        arguments["forward"] = vec3ToQMap(_forward);
        arguments["angularTimeScale"] = _angularTimeScale;
    });
    return arguments;
}

QByteArray ObjectActionTravelOriented::serialize() const {
    QByteArray serializedActionArguments;
    QDataStream dataStream(&serializedActionArguments, QIODevice::WriteOnly);
    hifi::stream::pin(dataStream);

    dataStream << DYNAMIC_TYPE_TRAVEL_ORIENTED;
    dataStream << getID();
    dataStream << ObjectActionTravelOriented::actionVersion;

    withReadLock([&] {
        dataStream << _forward;
        dataStream << _angularTimeScale;

        dataStream << localTimeToServerTime(_expires);
        dataStream << _tag;
    });

    return serializedActionArguments;
}

bool ObjectActionTravelOriented::deserialize(QByteArray serializedArguments) {
    if (!actionEntryIsSound(serializedArguments)) {
        return dataNotTaken();
    }

    ActionDataReader reader(serializedArguments);

    EntityDynamicType type;
    reader >> type;

    QUuid id;
    reader >> id;

    if (type != getType() || id != getID()) {
        return true; // another action's bytes: left unread
    }

    uint16_t serializationVersion;
    reader >> serializationVersion;
    if (serializationVersion != ObjectActionTravelOriented::actionVersion) {
        assert(false);
        return true; // bytes this reader doesn't read: left unread, as before
    }

    glm::vec3 forward;
    float angularTimeScale;
    quint64 serverExpires;
    QString tag;
    reader >> forward >> angularTimeScale >> serverExpires >> tag;
    if (!reader.allFinite()) {
        return dataNotTaken();
    }

    withWriteLock([&] {
        _forward = forward;
        _angularTimeScale = angularTimeScale;
        _expires = serverTimeToLocalTime(serverExpires);
        _tag = tag;

        _active = (_forward != glm::vec3());
    });
    return true;
}
