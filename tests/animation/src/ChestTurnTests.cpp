//
//  ChestTurnTests.cpp
//  tests/animation/src
//
//  Face tracking's chest turn in the IK node (AnimInverseKinematics::CHEST_TURN_VAR).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ChestTurnTests.h"

#include <glm/gtx/transform.hpp>

#include <AnimInverseKinematics.h>
#include <NumericalConstants.h>

#include <test-utils/GLMTestUtils.h>
#include <test-utils/QTestExtensions.h>

QTEST_MAIN(ChestTurnTests)

namespace {
const glm::vec3 origin(0.0f);
const glm::vec3 xAxis(1.0f, 0.0f, 0.0f);
const glm::vec3 yAxis(0.0f, 1.0f, 0.0f);
const glm::vec3 zAxis(0.0f, 0.0f, 1.0f);
const glm::quat identity = glm::quat();

// the angle between two rotations, in radians, steady near zero (from the relative turn's vector part)
float angleBetween(const glm::quat& a, const glm::quat& b) {
    const glm::quat relative = glm::inverse(a) * b;
    return 2.0f * atan2f(glm::length(glm::vec3(relative.x, relative.y, relative.z)), fabsf(relative.w));
}
}

#define COMPARE_ROTATIONS(actual, expected) \
    QVERIFY2(angleBetween((actual), (expected)) < 1.0e-4f, \
             qPrintable(QString("%1 is %2 radians from %3").arg(#actual).arg(angleBetween((actual), (expected))).arg(#expected)))

// a spine as an avatar's: Hips, Spine, (Spine1,) Spine2, Neck, Head, each one up from its parent, and LeftArm on Spine2
static void makeSpineJoints(HFMModel& hfmModel, bool withSpine1) {
    HFMJoint joint;
    joint.distanceToParent = 1.0f;
    joint.preTransform = glm::mat4();
    joint.preRotation = identity;
    joint.rotation = identity;
    joint.postRotation = identity;
    joint.postTransform = glm::mat4();
    joint.transform = glm::mat4();
    joint.rotationMin = glm::vec3(-PI);
    joint.rotationMax = glm::vec3(PI);
    joint.inverseDefaultRotation = identity;
    joint.inverseBindRotation = identity;
    joint.bindTransform = glm::mat4();
    joint.isSkeletonJoint = true;

    std::vector<QString> names = { "Hips", "Spine" };
    if (withSpine1) {
        names.push_back("Spine1");
    }
    names.push_back("Spine2");
    names.push_back("Neck");
    names.push_back("Head");
    for (int i = 0; i < (int)names.size(); i++) {
        joint.name = names[i];
        joint.parentIndex = i - 1;
        joint.translation = i == 0 ? origin : yAxis;
        hfmModel.joints.push_back(joint);
    }
    joint.name = "LeftArm";
    joint.parentIndex = (int)names.size() - 3;  // Spine2
    joint.translation = xAxis;
    hfmModel.joints.push_back(joint);

    for (int i = 1; i < (int)hfmModel.joints.size(); ++i) {
        HFMJoint& j = hfmModel.joints[i];
        j.transform = hfmModel.joints[j.parentIndex].transform * glm::translate(j.translation) * j.preTransform *
            glm::mat4_cast(j.preRotation * j.rotation * j.postRotation) * j.postTransform;
        j.bindTransform = j.transform;
    }
}

// Face tracking's chest turn (AnimInverseKinematics::CHEST_TURN_VAR, in the rig's frame) goes into the animated poses
// under the IK: the chest and what it carries (the arms) turn by the whole turn on top of the animation, the head keeps
// the animation's direction, the hips don't move; none (unset or the identity) leaves the poses as they are. With and
// without a Spine1, as the joints a skeleton lacks leave their share to the others.
void ChestTurnTests::testChestTurn() {
    // the rig's frame turned half round from the model's and scaled, as an avatar's is
    const glm::quat geometryToRigRotation = glm::angleAxis(PI, yAxis);
    const glm::mat4 geometryToRig = glm::scale(glm::vec3(0.01f)) * glm::mat4_cast(geometryToRigRotation);
    AnimContext context(false, false, false, geometryToRig, glm::mat4(), 0);
    // a roll and a little lean forward, as a person's at a desk
    const glm::quat turn = glm::angleAxis(0.25f, zAxis) * glm::angleAxis(0.1f, xAxis);
    const float dt = 1.0f / 60.0f;

    for (bool withSpine1 : { true, false }) {
        HFMModel hfmModel;
        makeSpineJoints(hfmModel, withSpine1);
        AnimSkeleton::Pointer skeleton = std::make_shared<AnimSkeleton>(hfmModel);
        AnimInverseKinematics ik("chest");
        ik.setSkeleton(skeleton);
        const int numJoints = (int)hfmModel.joints.size();
        const int hips = skeleton->nameToJointIndex("Hips");
        const int spine2 = skeleton->nameToJointIndex("Spine2");
        const int head = skeleton->nameToJointIndex("Head");
        const int leftArm = skeleton->nameToJointIndex("LeftArm");

        // the animation's pose: each joint turned a little from its parent (a walk's sway)
        AnimPoseVec animated;
        const glm::vec3 swayAxis = glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f));
        for (int i = 0; i < numJoints; i++) {
            AnimPose pose;
            pose.scale() = glm::vec3(1.0f);
            pose.rot() = glm::angleAxis(0.05f * (float)(i + 1), swayAxis);
            pose.trans() = hfmModel.joints[i].translation;
            animated.push_back(pose);
        }
        auto rigRotations = [&](const AnimPoseVec& relative) {
            AnimPoseVec absolute = relative;
            skeleton->convertRelativePosesToAbsolute(absolute);
            std::vector<glm::quat> rotations;
            for (const auto& pose : absolute) {
                rotations.push_back(geometryToRigRotation * pose.rot());
            }
            return rotations;
        };
        const std::vector<glm::quat> before = rigRotations(animated);

        AnimVariantMap vars;
        AnimVariantMap triggers;

        // unset: the animation as it is
        AnimPoseVec out = ik.overlay(vars, context, dt, triggers, animated);
        for (int i = 0; i < numJoints; i++) {
            COMPARE_ROTATIONS(out[i].rot(), animated[i].rot());
        }

        // the turn
        vars.set(AnimInverseKinematics::CHEST_TURN_VAR, turn);
        out = ik.overlay(vars, context, dt, triggers, animated);
        std::vector<glm::quat> after = rigRotations(out);
        COMPARE_ROTATIONS(after[hips], before[hips]);
        COMPARE_ROTATIONS(after[spine2], turn * before[spine2]);
        COMPARE_ROTATIONS(after[leftArm], turn * before[leftArm]);
        COMPARE_ROTATIONS(after[head], before[head]);
        // the head is carried sideways by the bend
        AnimPoseVec absoluteBefore = animated;
        AnimPoseVec absoluteAfter = out;
        skeleton->convertRelativePosesToAbsolute(absoluteBefore);
        skeleton->convertRelativePosesToAbsolute(absoluteAfter);
        QVERIFY(glm::distance(absoluteBefore[head].trans(), absoluteAfter[head].trans()) > 0.3f);
        QCOMPARE_WITH_ABS_ERROR(absoluteAfter[hips].trans(), absoluteBefore[hips].trans(), EPSILON);

        // the animation under it is unchanged: the next frame turns it afresh, not on top of the last turn
        out = ik.overlay(vars, context, dt, triggers, animated);
        after = rigRotations(out);
        COMPARE_ROTATIONS(after[spine2], turn * before[spine2]);

        // the identity: the animation as it is
        vars.set(AnimInverseKinematics::CHEST_TURN_VAR, identity);
        out = ik.overlay(vars, context, dt, triggers, animated);
        for (int i = 0; i < numJoints; i++) {
            COMPARE_ROTATIONS(out[i].rot(), animated[i].rot());
        }
    }
}
