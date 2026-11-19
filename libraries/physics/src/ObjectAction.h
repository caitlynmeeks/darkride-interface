//
//  ObjectAction.h
//  libraries/physcis/src
//
//  Created by Seth Alves 2015-6-2
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_ObjectAction_h
#define hifi_ObjectAction_h

#include <cmath>

#include <QUuid>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ObjectDynamic.h"

// An action pushes on its entity's body every substep; the engine calls updateAction(dt) before stepping.
class ObjectAction : public ObjectDynamic {
public:
    ObjectAction(EntityDynamicType type, const QUuid& id, EntityItemPointer ownerEntity);
    virtual ~ObjectAction() {}

    virtual bool isAction() const override { return true; }

    virtual void updateActionWorker(float deltaTimeStep) = 0;
    void updateAction(float deltaTimeStep);

    /// The last test before an action hands its body a velocity or a place: every number in it is finite. What an
    /// action reads is held to a rule (ActionDataCheck.h), so its arithmetic gives finite values; this is the net
    /// behind that. An action tests what it worked out and, when the test fails, leaves the body as it is for that
    /// step (bodyLeftAsItIs): one value that isn't finite in one body spreads through a simulation from the next
    /// step on.
    static bool finiteForBody(const glm::vec3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }
    static bool finiteForBody(const glm::quat& value) {
        return std::isfinite(value.w) && std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }

protected:
    /// says, once in a while, that this action left its body as it was because a value it worked out wasn't finite
    void bodyLeftAsItIs() const;
};

#endif // hifi_ObjectAction_h
