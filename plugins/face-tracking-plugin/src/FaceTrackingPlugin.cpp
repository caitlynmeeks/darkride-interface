//
//  FaceTrackingPlugin.cpp
//  plugins/face-tracking-plugin/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "FaceTrackingPlugin.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>

#include <glm/gtc/quaternion.hpp>

#include <controllers/StandardControls.h>
#include <controllers/UserInputMapper.h>
#include <plugins/DisplayPlugin.h>
#include <ui-plugins/PluginContainer.h>
#include <GLMHelpers.h>
#include <NumericalConstants.h>
#include <PathUtils.h>
#include <SettingHandle.h>
#include <SharedUtil.h>

const char* FaceTrackingPlugin::NAME = "Face Tracking";
const char* FaceTrackingPlugin::ID = "FaceTracking";

namespace {

// the tracker's blendshapes (ARKit's names) as the engine's (High Fidelity's Faceshift names: ARKit's set came from
// Faceshift's); mouth: the jaw and lips, which the mouth strength scales
struct Shape {
    const char* arkit;
    controller::StandardAxisChannel channel;
    const char* engine;
    bool mouth;
};

const Shape SHAPES[] = {
    { "eyeBlinkLeft", controller::EYEBLINK_L, "EyeBlink_L", false },
    { "eyeBlinkRight", controller::EYEBLINK_R, "EyeBlink_R", false },
    { "eyeSquintLeft", controller::EYESQUINT_L, "EyeSquint_L", false },
    { "eyeSquintRight", controller::EYESQUINT_R, "EyeSquint_R", false },
    { "eyeLookDownLeft", controller::EYEDOWN_L, "EyeDown_L", false },
    { "eyeLookDownRight", controller::EYEDOWN_R, "EyeDown_R", false },
    { "eyeLookInLeft", controller::EYEIN_L, "EyeIn_L", false },
    { "eyeLookInRight", controller::EYEIN_R, "EyeIn_R", false },
    { "eyeWideLeft", controller::EYEOPEN_L, "EyeOpen_L", false },
    { "eyeWideRight", controller::EYEOPEN_R, "EyeOpen_R", false },
    { "eyeLookOutLeft", controller::EYEOUT_L, "EyeOut_L", false },
    { "eyeLookOutRight", controller::EYEOUT_R, "EyeOut_R", false },
    { "eyeLookUpLeft", controller::EYEUP_L, "EyeUp_L", false },
    { "eyeLookUpRight", controller::EYEUP_R, "EyeUp_R", false },
    { "browDownLeft", controller::BROWSD_L, "BrowsD_L", false },
    { "browDownRight", controller::BROWSD_R, "BrowsD_R", false },
    { "browInnerUp", controller::BROWSU_C, "BrowsU_C", false },
    { "browOuterUpLeft", controller::BROWSU_L, "BrowsU_L", false },
    { "browOuterUpRight", controller::BROWSU_R, "BrowsU_R", false },
    { "jawForward", controller::JAWFWD, "JawFwd", true },
    { "jawLeft", controller::JAWLEFT, "JawLeft", true },
    { "jawOpen", controller::JAWOPEN, "JawOpen", true },
    { "jawRight", controller::JAWRIGHT, "JawRight", true },
    { "mouthLeft", controller::MOUTHLEFT, "MouthLeft", false },
    { "mouthRight", controller::MOUTHRIGHT, "MouthRight", false },
    { "mouthFrownLeft", controller::MOUTHFROWN_L, "MouthFrown_L", false },
    { "mouthFrownRight", controller::MOUTHFROWN_R, "MouthFrown_R", false },
    { "mouthSmileLeft", controller::MOUTHSMILE_L, "MouthSmile_L", false },
    { "mouthSmileRight", controller::MOUTHSMILE_R, "MouthSmile_R", false },
    { "mouthDimpleLeft", controller::MOUTHDIMPLE_L, "MouthDimple_L", false },
    { "mouthDimpleRight", controller::MOUTHDIMPLE_R, "MouthDimple_R", false },
    { "mouthStretchLeft", controller::LIPSSTRETCH_L, "LipsStretch_L", true },
    { "mouthStretchRight", controller::LIPSSTRETCH_R, "LipsStretch_R", true },
    { "mouthRollUpper", controller::LIPSUPPERCLOSE, "LipsUpperClose", true },
    { "mouthRollLower", controller::LIPSLOWERCLOSE, "LipsLowerClose", true },
    { "mouthFunnel", controller::LIPSFUNNEL, "LipsFunnel", true },
    { "mouthPucker", controller::LIPSPUCKER, "LipsPucker", true },
    { "cheekPuff", controller::PUFF, "Puff", false },
    { "cheekSquintLeft", controller::CHEEKSQUINT_L, "CheekSquint_L", false },
    { "cheekSquintRight", controller::CHEEKSQUINT_R, "CheekSquint_R", false },
    { "mouthClose", controller::MOUTHCLOSE, "MouthClose", false },
    { "mouthUpperUpLeft", controller::MOUTHUPPERUP_L, "MouthUpperUp_L", false },
    { "mouthUpperUpRight", controller::MOUTHUPPERUP_R, "MouthUpperUp_R", false },
    { "mouthLowerDownLeft", controller::MOUTHLOWERDOWN_L, "MouthLowerDown_L", false },
    { "mouthLowerDownRight", controller::MOUTHLOWERDOWN_R, "MouthLowerDown_R", false },
    { "mouthPressLeft", controller::MOUTHPRESS_L, "MouthPress_L", false },
    { "mouthPressRight", controller::MOUTHPRESS_R, "MouthPress_R", false },
    { "mouthShrugLower", controller::MOUTHSHRUGLOWER, "MouthShrugLower", false },
    { "mouthShrugUpper", controller::MOUTHSHRUGUPPER, "MouthShrugUpper", false },
    { "noseSneerLeft", controller::NOSESNEER_L, "NoseSneer_L", false },
    { "noseSneerRight", controller::NOSESNEER_R, "NoseSneer_R", false },
};
const int NUM_SHAPES = sizeof(SHAPES) / sizeof(SHAPES[0]);  // MediaPipe has no tongue: 51 of the engine's 52

// each shape's place in the model's output, found by name
const std::array<int, NUM_SHAPES>& modelIndices() {
    static const std::array<int, NUM_SHAPES> indices = [] {
        std::array<int, NUM_SHAPES> found {};
        for (int s = 0; s < NUM_SHAPES; s++) {
            for (int m = 0; m < FaceLandmarker::NUM_BLENDSHAPES; m++) {
                if (strcmp(FaceLandmarker::BLENDSHAPE_NAMES[m], SHAPES[s].arkit) == 0) {
                    found[s] = m;
                }
            }
        }
        return found;
    }();
    return indices;
}

// the head's and the chest's turns: pose channels whose standard joints (the hips, the right thigh) this device doesn't
// send; its hands' and fingers' channels are their own joints'
const int HEAD_TURN_CHANNEL = 0;
const int CHEST_TURN_CHANNEL = 1;

// the face eases toward each frame's weights (the camera's 30 a second, drawn at the display's rate): about MediaPipe's
// prototype's half-way-each-frame at 30 a second
const float EASE_SECONDS = 0.05f;
const float FACE_LOST_SECONDS = 0.3f;  // the procedural face comes back after this long without one
const int STRAIGHT_AHEAD_FRAMES = 30;
const glm::vec3 HEAD_LIMITS(40.0f, 60.0f, 40.0f);  // degrees of pitch, yaw and roll the head may turn
const float MIN_MOUTH_STRENGTH = 0.5f;
const float MAX_MOUTH_STRENGTH = 3.0f;

const char* SETTING_ENABLED = "enabled";
const char* SETTING_CAMERA = "camera";
const char* SETTING_MOUTH_STRENGTH = "mouthStrength";
const char* SETTING_HANDS = "hands";

// the hands as the avatar's joints, OpenXrInputPlugin's: the wrist, then each finger's four from its base
const int NUM_FINGERS = 5;
const int JOINTS_PER_FINGER = 4;
const controller::StandardPoseChannel HAND_CHANNELS[2] = { controller::LEFT_HAND, controller::RIGHT_HAND };
const controller::StandardPoseChannel FINGER_CHANNELS[2][NUM_FINGERS][JOINTS_PER_FINGER] = {
    {
        { controller::LEFT_HAND_THUMB1, controller::LEFT_HAND_THUMB2,
          controller::LEFT_HAND_THUMB3, controller::LEFT_HAND_THUMB4 },
        { controller::LEFT_HAND_INDEX1, controller::LEFT_HAND_INDEX2,
          controller::LEFT_HAND_INDEX3, controller::LEFT_HAND_INDEX4 },
        { controller::LEFT_HAND_MIDDLE1, controller::LEFT_HAND_MIDDLE2,
          controller::LEFT_HAND_MIDDLE3, controller::LEFT_HAND_MIDDLE4 },
        { controller::LEFT_HAND_RING1, controller::LEFT_HAND_RING2,
          controller::LEFT_HAND_RING3, controller::LEFT_HAND_RING4 },
        { controller::LEFT_HAND_PINKY1, controller::LEFT_HAND_PINKY2,
          controller::LEFT_HAND_PINKY3, controller::LEFT_HAND_PINKY4 }
    },
    {
        { controller::RIGHT_HAND_THUMB1, controller::RIGHT_HAND_THUMB2,
          controller::RIGHT_HAND_THUMB3, controller::RIGHT_HAND_THUMB4 },
        { controller::RIGHT_HAND_INDEX1, controller::RIGHT_HAND_INDEX2,
          controller::RIGHT_HAND_INDEX3, controller::RIGHT_HAND_INDEX4 },
        { controller::RIGHT_HAND_MIDDLE1, controller::RIGHT_HAND_MIDDLE2,
          controller::RIGHT_HAND_MIDDLE3, controller::RIGHT_HAND_MIDDLE4 },
        { controller::RIGHT_HAND_RING1, controller::RIGHT_HAND_RING2,
          controller::RIGHT_HAND_RING3, controller::RIGHT_HAND_RING4 },
        { controller::RIGHT_HAND_PINKY1, controller::RIGHT_HAND_PINKY2,
          controller::RIGHT_HAND_PINKY3, controller::RIGHT_HAND_PINKY4 }
    }
};
const char* HAND_NAMES[2] = { "Left", "Right" };
const char* FINGER_NAMES[NUM_FINGERS] = { "Thumb", "Index", "Middle", "Ring", "Pinky" };
// the landmark at each of those joints; the last joint, at the tip, keeps the one before it's direction
const int FINGER_LANDMARKS[NUM_FINGERS][JOINTS_PER_FINGER] = {
    { HandLandmarker::THUMB_CMC, HandLandmarker::THUMB_MCP, HandLandmarker::THUMB_IP, HandLandmarker::THUMB_TIP },
    { HandLandmarker::INDEX_FINGER_MCP, HandLandmarker::INDEX_FINGER_PIP, HandLandmarker::INDEX_FINGER_DIP,
      HandLandmarker::INDEX_FINGER_TIP },
    { HandLandmarker::MIDDLE_FINGER_MCP, HandLandmarker::MIDDLE_FINGER_PIP, HandLandmarker::MIDDLE_FINGER_DIP,
      HandLandmarker::MIDDLE_FINGER_TIP },
    { HandLandmarker::RING_FINGER_MCP, HandLandmarker::RING_FINGER_PIP, HandLandmarker::RING_FINGER_DIP,
      HandLandmarker::RING_FINGER_TIP },
    { HandLandmarker::PINKY_MCP, HandLandmarker::PINKY_PIP, HandLandmarker::PINKY_DIP, HandLandmarker::PINKY_TIP },
};

const float WEBCAM_FIELD_OF_VIEW = 65.0f;  // degrees across; most laptop and desk webcams are 60 to 78
const float FACE_WIDTH = 0.14f;            // meters across the cheekbones, an adult's
const float SURE_HANDEDNESS = 0.65f;     // below it, which hand it is may come from the hands followed instead
// the palm: the wrist and the fingers' bases. A hand whose palm is cut by the frame's edge (typing, at its bottom) is
// left out, as its size, and so its distance, can't be measured
const int PALM_LANDMARKS[] = { HandLandmarker::WRIST, HandLandmarker::INDEX_FINGER_MCP,
                               HandLandmarker::MIDDLE_FINGER_MCP, HandLandmarker::RING_FINGER_MCP,
                               HandLandmarker::PINKY_MCP };
const float HAND_ARRIVE_SECONDS = 0.25f;  // a hand rises from the arm's rest to where it's seen
const float HAND_HOLD_SECONDS = 0.3f;     // a hand lost this long is held where it was (a waving hand blurs)
const float HAND_LEAVE_SECONDS = 0.3f;    // then goes back to the arm's rest, and the animation has the arm again

// the One Euro filter (Casiez, Roussel and Vogel, CHI 2012) on each camera frame: a low-pass filter whose cutoff rises
// with speed, so a hand held still doesn't shake and a moving one doesn't lag. The cutoffs in Hz; the betas per meter
// per second, or per radian per second. Nearer and farther is the least sure, so it's held lower
const float ACROSS_MIN_CUTOFF = 1.5f;
const float ACROSS_BETA = 4.0f;
const float DEPTH_MIN_CUTOFF = 0.7f;
const float DEPTH_BETA = 2.0f;
const float TURN_MIN_CUTOFF = 1.5f;
const float TURN_BETA = 0.5f;
const float FINGER_MIN_CUTOFF = 2.0f;
const float FINGER_BETA = 0.5f;
// the chest's lean, from the shoulder line's tilt: looked at about 15 times a second, and a still body's line wobbles a
// degree or two from frame to frame, so it's held steadier than a hand's turn (per radian per second)
const float CHEST_MIN_CUTOFF = 1.0f;
const float CHEST_BETA = 0.5f;
const float CHEST_LIMIT = 15.0f;  // degrees the chest may lean either way
const int CHEST_REST_FRAMES = 15;  // the body's first frames' tilt (about a second): that posture counts as upright
// what the avatar is given changes only once the lean has moved more than this from it: a still person's line wobbles
// a little even after the filter, and each change moves the spine, neck and head, which go out to everyone who sees the
// avatar. Half a degree is a few millimeters at the shoulders
const float CHEST_HOLD_DEGREES = 0.5f;

// the camera's frame (x right, y up, z toward the camera) as the avatar's: the person faces the camera, the avatar
// faces -z with +x to its right, so a half turn about y
glm::vec3 cameraToAvatar(const glm::vec3& v) {
    return glm::vec3(-v.x, v.y, -v.z);
}

// a hand or finger joint's frame as the avatar takes it (OpenXrInputPlugin.cpp): +Y along the bone towards the
// fingertips, +Z out of the palm, X = Y x Z
glm::quat jointFrame(const glm::vec3& along, const glm::vec3& palmOut) {
    const glm::vec3 y = glm::normalize(along);
    glm::vec3 z = palmOut - glm::dot(palmOut, y) * y;
    if (glm::length(z) < 1.0e-4f) {
        z = glm::cross(y, glm::vec3(1.0f, 0.0f, 0.0f));  // a bone straight out of the palm: any roll
    }
    z = glm::normalize(z);
    return glm::normalize(glm::quat_cast(glm::mat3(glm::cross(y, z), y, z)));
}

// the One Euro filter's weight for a new value that moved distance from the last filtered one; speed is its filtered
// speed, kept between calls
float oneEuroWeight(float& speed, float distance, float deltaTime, float minCutoff, float beta) {
    auto weight = [deltaTime](float cutoff) {
        const float timeConstant = 1.0f / (TWO_PI * cutoff);
        return 1.0f / (1.0f + timeConstant / deltaTime);
    };
    const float SPEED_CUTOFF = 1.0f;
    speed += (distance / deltaTime - speed) * weight(SPEED_CUTOFF);
    return weight(minCutoff + beta * speed);
}

float angleBetween(const glm::quat& a, const glm::quat& b) {
    return 2.0f * std::acos(glm::clamp(std::abs(glm::dot(a, b)), 0.0f, 1.0f));
}

using HandShape = std::array<glm::vec3, HandLandmarker::NUM_LANDMARKS>;  // the landmarks from the wrist, avatar's frame

// how far a hand must move along a direction for all its points to be out of a ball, or of a standing cylinder
// (flat: the offsets from its axis without y, and only the points between bottom and top count; the direction level)
float pushOut(const glm::vec3& wrist, const HandShape& shape, const glm::vec3& center, float radius,
              const glm::vec3& direction, bool flat = false, float bottom = 0.0f, float top = 0.0f) {
    float distance = 0.0f;
    // a point pushed out can bring another in: a second look settles it
    const int PASSES = 3;
    for (int pass = 0; pass < PASSES; pass++) {
        bool pushed = false;
        for (const glm::vec3& offset : shape) {
            glm::vec3 fromCenter = wrist + offset + distance * direction - center;
            if (flat) {
                if (fromCenter.y < bottom || fromCenter.y > top) {
                    continue;
                }
                fromCenter.y = 0.0f;
            }
            const float inside = glm::dot(fromCenter, fromCenter) - radius * radius;
            if (inside < 0.0f) {
                const float along = glm::dot(fromCenter, direction);
                distance += std::sqrt(along * along - inside) - along;
                pushed = true;
            }
        }
        if (!pushed) {
            break;
        }
    }
    return distance;
}

// the avatar's chest lean as the animation's IK puts it in (AnimInverseKinematics::turnChest, with the shares set in
// AnimInverseKinematics::setSkeletonInternal: keep the two in step), for the points the hands are placed from, which
// move with it: the spine bends about the Spine joint (0.3 of the turn), Spine1 (0.3) and Spine2 (0.4), then the neck
// and the head turn back by half each, about themselves, each joint carried by the turns below it. The calibration has
// no Spine, Spine1 or Neck: the hips, the middle of the back and the neck's middle stand in for them
struct ChestLean {
    ChestLean(const controller::InputCalibrationData& calibration, float degrees) {
        if (degrees == 0.0f) {
            return;
        }
        const float scale = extractUniformScale(calibration.sensorToWorldMat);
        auto at = [scale](const glm::mat4& pose) { return scale * extractTranslation(pose); };
        const glm::vec3 hips = at(calibration.defaultHips);
        const glm::vec3 chest = at(calibration.defaultSpine2);
        const glm::vec3 head = at(calibration.defaultHeadMat);
        _pivots = { { hips, 0.5f * (hips + chest), chest, 0.5f * (chest + head), head } };
        // the turn as sent: about the avatar's z, the other way from the camera's roll, as the head's
        _angle = glm::radians(-degrees);
        // the spine's turn and the neck's and head's back add up to none, so the head is only carried: one move for all
        // of it
        const glm::vec3 eyes = at(calibration.defaultCenterEyeMat);
        _headMove = carried(eyes, NUM_STEPS) - eyes;
    }

    glm::vec3 chest(const glm::vec3& point) const { return _angle == 0.0f ? point : carried(point, CHEST_STEPS); }
    glm::vec3 head(const glm::vec3& point) const { return point + _headMove; }

private:
    static const int CHEST_STEPS = 3;  // Spine, Spine1, Spine2: the shoulders hang from the last
    static const int NUM_STEPS = 5;    // then the neck and the head

    glm::vec3 carried(glm::vec3 point, int steps) const {
        const float SHARES[NUM_STEPS] = { 0.3f, 0.3f, 0.4f, -0.5f, -0.5f };
        std::array<glm::vec3, NUM_STEPS> pivots = _pivots;
        for (int step = 0; step < steps; step++) {
            const glm::quat turn = glm::angleAxis(SHARES[step] * _angle, glm::vec3(0.0f, 0.0f, 1.0f));
            for (int above = step + 1; above < NUM_STEPS; above++) {
                pivots[above] = pivots[step] + turn * (pivots[above] - pivots[step]);
            }
            point = pivots[step] + turn * (point - pivots[step]);
        }
        return point;
    }

    std::array<glm::vec3, NUM_STEPS> _pivots;
    float _angle { 0.0f };
    glm::vec3 _headMove { 0.0f };
};

// the avatar's head, chest and arms, from its default pose and the chest's lean, as far as a hand needs them: one
// camera is least sure of how near a hand is, and a hand held to the face would otherwise go into it, or past an arm's
// reach
struct Body {
    Body(const controller::InputCalibrationData& calibration, const ChestLean& lean) {
        // the calibration's poses are in the avatar's frame at the sensor's scale
        const float scale = extractUniformScale(calibration.sensorToWorldMat);
        auto at = [scale](const glm::mat4& pose) { return scale * extractTranslation(pose); };
        const glm::vec3 eyes = at(calibration.defaultCenterEyeMat);
        // the head as two balls sized from the eyes' distance to the head joint (at the neck's top, ~6-9 cm): the
        // skull, up to ~12 cm over the eyes and ~2 cm ahead of them, and the face and jaw, down to the chin; +z is
        // behind. The lean carries the head without turning it
        const float headSize = glm::distance(eyes, at(calibration.defaultHeadMat));
        skullCenter = lean.head(eyes + headSize * glm::vec3(0.0f, 0.45f, 1.1f));
        skullRadius = 1.35f * headSize;
        faceCenter = lean.head(eyes + headSize * glm::vec3(0.0f, -0.9f, 0.5f));
        faceRadius = headSize;
        const glm::vec3 restShoulders[2] = { at(calibration.defaultLeftArm), at(calibration.defaultRightArm) };
        shoulders[0] = lean.chest(restShoulders[0]);
        shoulders[1] = lean.chest(restShoulders[1]);
        reach[0] = glm::distance(restShoulders[0], at(calibration.defaultLeftHand));
        reach[1] = glm::distance(restShoulders[1], at(calibration.defaultRightHand));
        // the chest and belly: from the hips up to the shoulders, a little ahead of the spine, which runs at the back;
        // upright (the lean moves its top a few centimeters)
        const float shoulderWidth = glm::distance(shoulders[0], shoulders[1]);
        const glm::vec3 hips = at(calibration.defaultHips);
        chestAxis = glm::vec3(hips.x, 0.0f, hips.z - 0.12f * shoulderWidth);
        chestBottom = hips.y;
        chestTop = 0.5f * (restShoulders[0].y + restShoulders[1].y);
        chestRadius = 0.38f * shoulderWidth;
        // a hand the camera sees is ahead of the body or beside it, never behind its back: no farther back than a
        // little behind the shoulders
        mostBehind = 0.5f * (shoulders[0].z + shoulders[1].z) + 0.25f * shoulderWidth;
    }

    // the arm at rest, as the animation mostly has it: hanging a little out and ahead, fingers down, palm to the leg
    glm::vec3 restPosition(int side) const {
        const float outward = side == 0 ? -1.0f : 1.0f;
        return shoulders[side] + 0.95f * reach[side] * glm::normalize(glm::vec3(0.15f * outward, -1.0f, -0.1f));
    }
    static glm::quat restRotation(int side) {
        return jointFrame(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(side == 0 ? 1.0f : -1.0f, 0.0f, 0.0f));
    }

    // where a hand's wrist is shown: within the arm's reach and not behind the body, then out of the head and the chest
    glm::vec3 place(int side, glm::vec3 wrist, const HandShape& shape) const {
        const float REACH = 0.98f;  // a straight arm's elbow flickers
        wrist.z = std::min(wrist.z, mostBehind);
        const glm::vec3 fromShoulder = wrist - shoulders[side];
        if (reach[side] > 0.0f && glm::length(fromShoulder) > REACH * reach[side]) {
            wrist = shoulders[side] + REACH * reach[side] * glm::normalize(fromShoulder);
        }
        // only nearer: the camera saw where the hand is across and up and down, and is unsure only of how near it is;
        // a hand held to the face is in front of it
        const glm::vec3 AHEAD(0.0f, 0.0f, -1.0f);
        // out of one, a hand may be pushed into another: twice round settles it
        const int ROUNDS = 2;
        for (int round = 0; round < ROUNDS; round++) {
            wrist += pushOut(wrist, shape, faceCenter, faceRadius, AHEAD) * AHEAD;
            wrist += pushOut(wrist, shape, skullCenter, skullRadius, AHEAD) * AHEAD;
            wrist += pushOut(wrist, shape, chestAxis, chestRadius, AHEAD, true, chestBottom, chestTop) * AHEAD;
        }
        return wrist;
    }

    glm::vec3 skullCenter;
    float skullRadius;
    glm::vec3 faceCenter;
    float faceRadius;
    glm::vec3 shoulders[2];
    float reach[2];
    glm::vec3 chestAxis;  // a point on it at y 0
    float chestBottom;
    float chestTop;
    float chestRadius;
    float mostBehind;  // the farthest back (+z) a wrist goes
};

// pitch, yaw and roll (degrees) of a rotation taken as pitch · yaw · roll about x, y and z, as MediaPipe's face
// transform is read
glm::vec3 pitchYawRoll(const glm::quat& rotation) {
    const glm::mat3 r = glm::mat3_cast(rotation);  // r[column][row]
    const float pitch = std::atan2(-r[2][1], r[2][2]);
    const float yaw = std::asin(glm::clamp(r[2][0], -1.0f, 1.0f));
    const float roll = std::atan2(-r[1][0], r[0][0]);
    return glm::degrees(glm::vec3(pitch, yaw, roll));
}

QString statusName(FaceTracker::Status status) {
    switch (status) {
        case FaceTracker::Status::Off: return "off";
        case FaceTracker::Status::Starting: return "starting";
        case FaceTracker::Status::AskingPermission: return "askingPermission";
        case FaceTracker::Status::Blocked: return "blocked";
        case FaceTracker::Status::NoCamera: return "noCamera";
        case FaceTracker::Status::CameraFailed: return "cameraFailed";
        case FaceTracker::Status::ModelFailed: return "modelFailed";
        case FaceTracker::Status::LookingForFace: return "lookingForFace";
        case FaceTracker::Status::Tracking: return "tracking";
    }
    return "off";
}

QString statusText(FaceTracker::Status status) {
    switch (status) {
        case FaceTracker::Status::Off: return "Off.";
        case FaceTracker::Status::Starting: return "Starting the camera.";
        case FaceTracker::Status::AskingPermission: return "Waiting for you to let Darkride use the camera.";
        case FaceTracker::Status::Blocked: return "Darkride isn't allowed to use the camera.";
        case FaceTracker::Status::NoCamera: return "No camera found.";
        case FaceTracker::Status::CameraFailed: return "The camera stopped working.";
        case FaceTracker::Status::ModelFailed: return "Face tracking couldn't start.";
        case FaceTracker::Status::LookingForFace: return "Looking for your face.";
        case FaceTracker::Status::Tracking: return "Tracking your face.";
    }
    return QString();
}

}  // namespace

controller::Input::NamedVector FaceTrackingPlugin::InputDevice::getAvailableInputs() const {
    controller::Input::NamedVector inputs;
    for (const Shape& shape : SHAPES) {
        inputs.push_back(makePair(shape.channel, shape.engine));
    }
    inputs.push_back(controller::Input::NamedPair(
        controller::Input(_deviceID, HEAD_TURN_CHANNEL, controller::ChannelType::POSE), "HeadTurn"));
    inputs.push_back(controller::Input::NamedPair(
        controller::Input(_deviceID, CHEST_TURN_CHANNEL, controller::ChannelType::POSE), "ChestTurn"));
    for (int side = 0; side < 2; side++) {
        inputs.push_back(makePair(HAND_CHANNELS[side], QString(HAND_NAMES[side]) + "Hand"));
        for (int finger = 0; finger < NUM_FINGERS; finger++) {
            for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
                inputs.push_back(makePair(FINGER_CHANNELS[side][finger][joint], QString("%1Hand%2%3")
                                          .arg(HAND_NAMES[side]).arg(FINGER_NAMES[finger]).arg(joint + 1)));
            }
        }
    }
    return inputs;
}

QString FaceTrackingPlugin::InputDevice::getDefaultMappingConfig() const {
    static const QString MAPPING_JSON = PathUtils::resourcesPath() + "/controllers/face-tracking.json";
    return MAPPING_JSON;
}

FaceTrackingPlugin::~FaceTrackingPlugin() {
    stopTracking(true);
}

bool FaceTrackingPlugin::activate() {
    InputPlugin::activate();
    loadSettings();
    DependencyManager::get<controller::UserInputMapper>()->registerDevice(_inputDevice);
    // a test's picture in place of the camera (FaceTracker.h): on from the start, whatever the setting
    _stillTest = !qEnvironmentVariable("DARKRIDE_FACE_TRACKING_STILL").isEmpty();
    // pluginUpdate starts the tracker
    return true;
}

void FaceTrackingPlugin::deactivate() {
    stopTracking(true);
    releaseFace();
    releaseHand(0);
    releaseHand(1);
    releaseChest();
    DependencyManager::get<controller::UserInputMapper>()->removeDevice(_inputDevice->getDeviceID());
    InputPlugin::deactivate();
}

void FaceTrackingPlugin::startTracking() {
    if (!_thread) {
        _thread = new QThread();
        _thread->setObjectName("Face tracking");
        quint64 generation;
        {
            std::lock_guard<std::mutex> lock(_outputMutex);
            generation = ++_generation;
        }
        _tracker = new FaceTracker([this, generation](const FaceTracker::Output& output) { onOutput(generation, output); });
        _tracker->moveToThread(_thread);
        // below the frame's work: a late face is better than a late frame
        _thread->start(QThread::LowPriority);
    }
    _straightAheadFrames = 0;
    _chestRestFrames = 0;
    QMetaObject::invokeMethod(_tracker, "setHands", Qt::QueuedConnection, Q_ARG(bool, _hands));
    QMetaObject::invokeMethod(_tracker, "start", Qt::QueuedConnection, Q_ARG(QString, _camera));
}

void FaceTrackingPlugin::stopTracking(bool wait) {
    if (!_thread) {
        return;
    }
    // the camera closes and the models are freed on the tracker's own thread; then the thread ends
    {
        std::lock_guard<std::mutex> lock(_outputMutex);
        ++_generation;
        _output = FaceTracker::Output();
        _outputFresh = true;
    }
    FaceTracker* tracker = _tracker;
    QThread* thread = _thread;
    _tracker = nullptr;
    _thread = nullptr;
    QMetaObject::invokeMethod(tracker, [tracker, thread] {
        delete tracker;
        thread->quit();
    }, Qt::QueuedConnection);
    if (wait) {
        thread->wait();
        delete thread;
    } else {
        QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    }
}

void FaceTrackingPlugin::onOutput(quint64 generation, const FaceTracker::Output& output) {
    // the tracker's thread
    std::lock_guard<std::mutex> lock(_outputMutex);
    if (generation != _generation) {
        return;
    }
    // a frame with the body that the main thread hasn't read yet keeps its body over the next frame, which has none
    if (_outputFresh && _output.bodyFresh && !output.bodyFresh) {
        PoseLandmarker::Result body = _output.body;
        _output = output;
        _output.body = body;
        _output.bodyFresh = true;
    } else {
        _output = output;
    }
    _outputFresh = true;
}

void FaceTrackingPlugin::releaseFace() {
    // the procedural face (blinks, the talking mouth) and the animated head come back
    for (const Shape& shape : SHAPES) {
        _inputDevice->_axisStateMap[shape.channel] = controller::AxisValue(0.0f, 0, false);
    }
    _inputDevice->_poseStateMap[HEAD_TURN_CHANNEL] = controller::Pose();
    _faceShown = false;
}

void FaceTrackingPlugin::releaseHand(int side) {
    // the animation takes the arm and fingers back
    _inputDevice->_poseStateMap[HAND_CHANNELS[side]] = controller::Pose();
    for (int finger = 0; finger < NUM_FINGERS; finger++) {
        for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
            _inputDevice->_poseStateMap[FINGER_CHANNELS[side][finger][joint]] = controller::Pose();
        }
    }
    _handShown[side] = false;
    _handIn[side] = 0.0f;
    _handSentValid[side] = false;
}

void FaceTrackingPlugin::releaseChest() {
    // the animation's own chest comes back
    _inputDevice->_poseStateMap[CHEST_TURN_CHANNEL] = controller::Pose();
    _chestShown = false;
    _chestIn = 0.0f;
    _chestSent = 0.0f;
}

float FaceTrackingPlugin::chestLean() const {
    return _chestShown ? _chestSent : 0.0f;
}

void FaceTrackingPlugin::trackChest(const FaceTracker::Output& output) {
    float roll;
    if (!PoseLandmarker::shoulderRoll(output.body, roll)) {
        return;
    }
    // the filter measures over the time since the shoulders were last seen
    const float deltaTime = std::max(_sinceChestFrame, 1.0f / 120.0f);
    _sinceChestFrame = 0.0f;
    // the lean from the first second's posture, as the head's turn is from straight ahead: few sit quite level
    if (_chestRestFrames < CHEST_REST_FRAMES) {
        _chestRest = (_chestRest * (float)_chestRestFrames + roll) / (float)(_chestRestFrames + 1);
        _chestRestFrames++;
    }
    const float measured = glm::clamp(roll - _chestRest, -CHEST_LIMIT, CHEST_LIMIT);
    if (!_chestShown) {
        // a chest coming in starts where it's seen, and leans there from upright
        _chestTarget = measured;
        _chestSpeed = 0.0f;
        _chest = measured;
        _chestShown = true;
    } else {
        const float weight = oneEuroWeight(_chestSpeed, glm::radians(std::abs(measured - _chestTarget)), deltaTime,
                                           CHEST_MIN_CUTOFF, CHEST_BETA);
        _chestTarget += weight * (measured - _chestTarget);
    }
    _sinceChest = 0.0f;
}

void FaceTrackingPlugin::updateChest(float deltaTime) {
    _sinceChestFrame += deltaTime;
    _sinceChest = std::min(_sinceChest + deltaTime, HAND_HOLD_SECONDS + HAND_LEAVE_SECONDS);
    if (!_chestShown) {
        return;
    }
    // as a hand: in while the shoulders are seen, held a moment once they aren't, then back upright
    if (_sinceChest < HAND_HOLD_SECONDS) {
        _chestIn = std::min(_chestIn + deltaTime / HAND_ARRIVE_SECONDS, 1.0f);
    } else {
        _chestIn = std::max(_chestIn - deltaTime / HAND_LEAVE_SECONDS, 0.0f);
        if (_chestIn <= 0.0f) {
            releaseChest();
            return;
        }
    }
    // the filtered tilt comes at the body model's rate: eased toward at the display's
    _chest += (_chestTarget - _chest) * (1.0f - std::exp(-deltaTime / EASE_SECONDS));
    const float shown = glm::smoothstep(0.0f, 1.0f, _chestIn) * _chest;
    if (std::abs(shown - _chestSent) > CHEST_HOLD_DEGREES) {
        _chestSent = shown;
    }
    // in the avatar's frame, which faces the other way from the camera's: the roll changes sign, as the head's does
    const glm::quat turn(glm::radians(glm::vec3(0.0f, 0.0f, -_chestSent)));
    _inputDevice->_poseStateMap[CHEST_TURN_CHANNEL] = controller::Pose(glm::vec3(0.0f), turn);
}

void FaceTrackingPlugin::trackHands(const FaceTracker::Output& output,
                                    const controller::InputCalibrationData& inputCalibrationData) {
    // a frame the hand model skipped has nothing new: the next one is measured over both frames' time
    if (output.hands.skipped) {
        return;
    }
    // a hand is gone a frame longer for each camera frame without it: counted by the camera's frames, not the clock, so
    // a tracker that falls behind for a moment doesn't take the hands away (those seen are reset below)
    const float deltaTime = std::max(_sinceHandsFrame, 1.0f / 120.0f);
    _sinceHandsFrame = 0.0f;
    for (int side = 0; side < 2; side++) {
        _sinceHand[side] = std::min(_sinceHand[side] + deltaTime, HAND_HOLD_SECONDS + HAND_LEAVE_SECONDS);
    }

    // the face's place: the hands are placed from it, as the avatar's eyes are where yours are
    if (output.result.face && output.result.width > 0.0f) {
        _faceCenter = output.result.center;
        _faceWidth = output.result.width;
    }
    if (_faceWidth <= 0.0f || output.frameSize.isEmpty()) {
        return;
    }
    // one camera sees no depth: how big the face and each hand look says how far away they are (the hand's world points
    // give its real size), from the camera's focal length in pixels
    const glm::vec2 frameCenter(0.5f * output.frameSize.width(), 0.5f * output.frameSize.height());
    const float focal = frameCenter.x / std::tan(glm::radians(0.5f * WEBCAM_FIELD_OF_VIEW));
    auto inCamera = [&](const glm::vec2& pixel, float depth) {
        return glm::vec3((pixel.x - frameCenter.x) * depth / focal, (frameCenter.y - pixel.y) * depth / focal, -depth);
    };
    const glm::vec3 face = inCamera(_faceCenter, focal * FACE_WIDTH / _faceWidth);
    // the avatar's eyes in its own frame, from its default pose, carried by the chest's lean as yours are by yours; the
    // calibration has them at the sensor's scale, and the poses go out at the world's, as a headset's controllers do
    const float scale = extractUniformScale(inputCalibrationData.sensorToWorldMat);
    const glm::vec3 eyes = ChestLean(inputCalibrationData, chestLean())
                               .head(scale * extractTranslation(inputCalibrationData.defaultCenterEyeMat));

    // the hands to follow, and which is which: the model's word for it, unless two say the same (the less sure is the
    // other), or an unsure one is alone while one hand is followed (it's that one)
    const float width = (float)output.frameSize.width();
    const float height = (float)output.frameSize.height();
    std::vector<std::pair<const HandLandmarker::Hand*, int>> seen;
    // (how sure each hand is, the tracker has judged already)
    for (const HandLandmarker::Hand& hand : output.hands.hands) {
        const bool palmCut = std::any_of(std::begin(PALM_LANDMARKS), std::end(PALM_LANDMARKS), [&](int landmark) {
            const glm::vec3& at = hand.landmarks[landmark];
            return at.x < 0.0f || at.x > width || at.y < 0.0f || at.y > height;
        });
        if (!palmCut) {
            seen.emplace_back(&hand, hand.right ? 1 : 0);
        }
    }
    if (seen.size() == 2 && seen[0].second == seen[1].second) {
        auto& lessSure = seen[0].first->handednessScore < seen[1].first->handednessScore ? seen[0] : seen[1];
        lessSure.second = 1 - lessSure.second;
    } else if (seen.size() == 1 && seen[0].first->handednessScore < SURE_HANDEDNESS &&
               _handShown[0] != _handShown[1]) {
        seen[0].second = _handShown[0] ? 0 : 1;
    }

    for (const auto& [handPointer, side] : seen) {
        const HandLandmarker::Hand& hand = *handPointer;
        // the palm's size, measured both ways; the landmarks' z (pixels from the wrist's depth) keeps a tilted palm the
        // same size
        const int PALM[][2] = { { HandLandmarker::WRIST, HandLandmarker::INDEX_FINGER_MCP },
                                { HandLandmarker::WRIST, HandLandmarker::PINKY_MCP },
                                { HandLandmarker::INDEX_FINGER_MCP, HandLandmarker::PINKY_MCP },
                                { HandLandmarker::WRIST, HandLandmarker::MIDDLE_FINGER_MCP } };
        float meters = 0.0f;
        float pixels = 0.0f;
        for (const auto& bone : PALM) {
            meters += glm::distance(hand.world[bone[0]], hand.world[bone[1]]);
            pixels += glm::distance(hand.landmarks[bone[0]], hand.landmarks[bone[1]]);
        }
        if (pixels <= 0.0f) {
            continue;
        }
        const glm::vec3 wrist = inCamera(glm::vec2(hand.landmarks[HandLandmarker::WRIST]), focal * meters / pixels);

        std::array<glm::vec3, HandLandmarker::NUM_LANDMARKS> points;
        for (int i = 0; i < HandLandmarker::NUM_LANDMARKS; i++) {
            points[i] = cameraToAvatar(hand.world[i]);
        }
        const glm::vec3 fromWrist = points[HandLandmarker::WRIST];
        const glm::vec3 acrossIndex = points[HandLandmarker::INDEX_FINGER_MCP] - fromWrist;
        const glm::vec3 acrossPinky = points[HandLandmarker::PINKY_MCP] - fromWrist;
        // out of the palm: a right hand's index knuckle, wrist and little finger's knuckle go round it one way, a
        // left's the other (the side it's followed as)
        const glm::vec3 palmOut = glm::normalize(side == 1 ? glm::cross(acrossIndex, acrossPinky)
                                                           : glm::cross(acrossPinky, acrossIndex));

        HandTarget measured;
        measured.position = eyes + scale * cameraToAvatar(wrist - face);
        measured.rotation = jointFrame(points[HandLandmarker::MIDDLE_FINGER_MCP] - fromWrist, palmOut);
        for (int i = 0; i < HandLandmarker::NUM_LANDMARKS; i++) {
            measured.shape[i] = scale * (points[i] - fromWrist);
        }
        for (int finger = 0; finger < NUM_FINGERS; finger++) {
            for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
                const int at = FINGER_LANDMARKS[finger][std::min(joint, JOINTS_PER_FINGER - 2)];
                const int next = FINGER_LANDMARKS[finger][std::min(joint, JOINTS_PER_FINGER - 2) + 1];
                measured.fingers[finger][joint] = jointFrame(points[next] - points[at], palmOut);
            }
        }

        HandTarget& target = _handTargets[side];
        HandSpeeds& speeds = _handSpeeds[side];
        if (!_handShown[side]) {
            // a hand coming in starts where it's seen, and rises there from the arm's rest
            target = measured;
            speeds = HandSpeeds();
            _handPoses[side] = target;
            _handShown[side] = true;
        } else {
            const glm::vec2 across(measured.position.x - target.position.x, measured.position.y - target.position.y);
            const float acrossWeight = oneEuroWeight(speeds.across, glm::length(across), deltaTime, ACROSS_MIN_CUTOFF,
                                                     ACROSS_BETA);
            const float depthWeight = oneEuroWeight(speeds.depth, std::abs(measured.position.z - target.position.z),
                                                    deltaTime, DEPTH_MIN_CUTOFF, DEPTH_BETA);
            target.position.x += acrossWeight * across.x;
            target.position.y += acrossWeight * across.y;
            target.position.z += depthWeight * (measured.position.z - target.position.z);
            const float turnWeight = oneEuroWeight(speeds.turn, angleBetween(target.rotation, measured.rotation),
                                                   deltaTime, TURN_MIN_CUTOFF, TURN_BETA);
            target.rotation = glm::slerp(target.rotation, measured.rotation, turnWeight);
            for (int finger = 0; finger < NUM_FINGERS; finger++) {
                for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
                    glm::quat& rotation = target.fingers[finger][joint];
                    const glm::quat& to = measured.fingers[finger][joint];
                    const float weight = oneEuroWeight(speeds.fingers[finger][joint], angleBetween(rotation, to),
                                                       deltaTime, FINGER_MIN_CUTOFF, FINGER_BETA);
                    rotation = glm::slerp(rotation, to, weight);
                }
            }
            target.shape = measured.shape;
        }
        _sinceHand[side] = 0.0f;
    }
}

void FaceTrackingPlugin::updateHands(float deltaTime, const controller::InputCalibrationData& inputCalibrationData) {
    _sinceHandsFrame += deltaTime;
    const Body body(inputCalibrationData, ChestLean(inputCalibrationData, chestLean()));
    const float ease = 1.0f - std::exp(-deltaTime / EASE_SECONDS);
    // no camera frame at all for this long (the camera stopped): the clock counts instead
    const float STALLED_SECONDS = 1.0f;
    const bool stalled = _sinceHandsFrame > STALLED_SECONDS;
    for (int side = 0; side < 2; side++) {
        if (stalled) {
            _sinceHand[side] = std::min(_sinceHand[side] + deltaTime, HAND_HOLD_SECONDS + HAND_LEAVE_SECONDS);
        }
        if (!_handShown[side]) {
            continue;
        }
        // in while it's seen, held a moment once it isn't, then out; the animation takes the arm back at its rest
        if (_sinceHand[side] < HAND_HOLD_SECONDS) {
            _handIn[side] = std::min(_handIn[side] + deltaTime / HAND_ARRIVE_SECONDS, 1.0f);
        } else {
            _handIn[side] = std::max(_handIn[side] - deltaTime / HAND_LEAVE_SECONDS, 0.0f);
            if (_handIn[side] <= 0.0f) {
                releaseHand(side);
                continue;
            }
        }
        const float in = glm::smoothstep(0.0f, 1.0f, _handIn[side]);

        // the filtered target comes at the camera's rate: eased toward at the display's
        HandTarget& pose = _handPoses[side];
        const HandTarget& target = _handTargets[side];
        pose.position += (target.position - pose.position) * ease;
        pose.rotation = glm::slerp(pose.rotation, target.rotation, ease);
        // the eased place is kept as is, and only what's shown is kept out of the body
        const glm::vec3 wrist = glm::mix(body.restPosition(side),
                                         body.place(side, pose.position, target.shape), in);
        const glm::quat rest = Body::restRotation(side);
        HandTarget shown;
        shown.position = wrist;
        shown.rotation = glm::slerp(rest, pose.rotation, in);
        for (int finger = 0; finger < NUM_FINGERS; finger++) {
            for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
                glm::quat& rotation = pose.fingers[finger][joint];
                rotation = glm::slerp(rotation, target.fingers[finger][joint], ease);
                shown.fingers[finger][joint] = glm::slerp(rest, rotation, in);
            }
        }

        // what's shown goes out with the avatar to everyone who sees it, and webcam noise moves every joint a little
        // every frame: a joint that has moved less than this since it last changed is held, so a hand held still sends
        // nothing new and costs its viewers nothing. Fingers are held in their parent's frame, as they're sent
        const float HOLD_RADIANS = glm::radians(1.5f);
        const float HOLD_METERS = 0.003f * extractUniformScale(inputCalibrationData.sensorToWorldMat);
        HandTarget& sent = _handSent[side];  // its fingers relative to the joint before each
        auto changed = [&](const glm::quat& was, const glm::quat& now) {
            return angleBetween(was, now) > HOLD_RADIANS;
        };
        const bool first = !_handSentValid[side];
        _handSentValid[side] = true;
        if (first || glm::distance(sent.position, shown.position) > HOLD_METERS) {
            sent.position = shown.position;
        }
        if (first || changed(sent.rotation, shown.rotation)) {
            sent.rotation = shown.rotation;
        }
        _inputDevice->_poseStateMap[HAND_CHANNELS[side]] = controller::Pose(sent.position, sent.rotation);
        for (int finger = 0; finger < NUM_FINGERS; finger++) {
            glm::quat shownParent = shown.rotation;
            glm::quat sentParent = sent.rotation;
            for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
                const glm::quat local = glm::inverse(shownParent) * shown.fingers[finger][joint];
                if (first || changed(sent.fingers[finger][joint], local)) {
                    sent.fingers[finger][joint] = local;
                }
                shownParent = shown.fingers[finger][joint];
                sentParent = sentParent * sent.fingers[finger][joint];
                const controller::StandardPoseChannel channel = FINGER_CHANNELS[side][finger][joint];
                _inputDevice->_poseStateMap[channel] = controller::Pose(sent.position, sentParent);
            }
        }
    }
}

void FaceTrackingPlugin::pluginUpdate(float deltaTime, const controller::InputCalibrationData& inputCalibrationData) {
    // on while it's switched on, except in VR: a headset hides the face, and the camera would run for nothing
    auto display = _container ? _container->getActiveDisplayPlugin() : DisplayPluginPointer();
    _inVR = display && display->isHmd();
    const bool wanted = (_enabled || _stillTest) && !_inVR;
    if (wanted && !_thread) {
        startTracking();
    } else if (!wanted && _thread) {
        stopTracking(false);
    }
    if (!wanted && !_thread) {
        // off: nothing to read, so someone who never switches it on pays nothing a frame; what was shown goes
        for (int side = 0; side < 2; side++) {
            if (_handShown[side]) {
                releaseHand(side);
            }
        }
        if (_chestShown) {
            releaseChest();
        }
        if (_faceShown) {
            releaseFace();
        }
        return;
    }

    FaceTracker::Output output;
    bool fresh;
    {
        std::lock_guard<std::mutex> lock(_outputMutex);
        output = _output;
        fresh = _outputFresh;
        _outputFresh = false;
    }

    // the chest first: the hands are placed from where its lean has the head
    if (_hands && wanted) {
        if (fresh && output.bodyFresh) {
            trackChest(output);
        }
        updateChest(deltaTime);
    } else if (_chestShown) {
        releaseChest();
    }
    if (_hands && wanted && fresh) {
        trackHands(output, inputCalibrationData);
    }
    if (_hands && wanted) {
        updateHands(deltaTime, inputCalibrationData);
    } else {
        for (int side = 0; side < 2; side++) {
            if (_handShown[side]) {
                releaseHand(side);
            }
        }
    }

    _sinceFace = std::min(_sinceFace + deltaTime, 2.0f * FACE_LOST_SECONDS);
    if (fresh && output.status == FaceTracker::Status::Tracking) {
        _sinceFace = 0.0f;
        for (int i = 0; i < FaceLandmarker::NUM_BLENDSHAPES; i++) {
            _targetWeights[i] = output.result.blendshapes[i];
        }
        // the head: the face's turn from the camera's view, from the first second's posture
        const glm::vec3 angles = pitchYawRoll(output.result.rotation);
        if (_straightAheadFrames < STRAIGHT_AHEAD_FRAMES) {
            _straightAhead = (_straightAhead * (float)_straightAheadFrames + angles) / (float)(_straightAheadFrames + 1);
            _straightAheadFrames++;
        }
        _targetHead = glm::clamp(angles - _straightAhead, -HEAD_LIMITS, HEAD_LIMITS);
        if (!_faceShown) {
            _weights = _targetWeights;
            _head = _targetHead;
            _faceShown = true;
        }
    }
    if (!wanted || !_faceShown || _sinceFace > FACE_LOST_SECONDS) {
        if (_faceShown) {
            releaseFace();
        }
        return;
    }

    const float ease = 1.0f - std::exp(-deltaTime / EASE_SECONDS);
    const quint64 now = usecTimestampNow();
    for (int i = 0; i < FaceLandmarker::NUM_BLENDSHAPES; i++) {
        _weights[i] += (_targetWeights[i] - _weights[i]) * ease;
    }
    for (int i = 0; i < NUM_SHAPES; i++) {
        const Shape& shape = SHAPES[i];
        float weight = _weights[modelIndices()[i]];
        if (shape.mouth) {
            weight = std::min(1.0f, weight * _mouthStrength);
        }
        _inputDevice->_axisStateMap[shape.channel] = controller::AxisValue(weight, now);
    }

    // in the avatar's frame, which faces the other way from the camera's: pitch and roll change sign, yaw doesn't
    _head += (_targetHead - _head) * ease;
    const glm::quat turn(glm::radians(glm::vec3(-_head.x, _head.y, -_head.z)));
    _inputDevice->_poseStateMap[HEAD_TURN_CHANNEL] = controller::Pose(glm::vec3(0.0f), turn);
}

void FaceTrackingPlugin::saveSettings() const {
    Settings settings;
    settings.beginGroup(getID());
    settings.setValue(SETTING_ENABLED, _enabled);
    settings.setValue(SETTING_CAMERA, _camera);
    settings.setValue(SETTING_MOUTH_STRENGTH, _mouthStrength);
    settings.setValue(SETTING_HANDS, _hands);
    settings.endGroup();
}

void FaceTrackingPlugin::loadSettings() {
    Settings settings;
    settings.beginGroup(getID());
    _enabled = settings.value(SETTING_ENABLED, false).toBool();
    _camera = settings.value(SETTING_CAMERA, QString()).toString();
    _mouthStrength = glm::clamp(settings.value(SETTING_MOUTH_STRENGTH, 1.0f).toFloat(), MIN_MOUTH_STRENGTH,
                                MAX_MOUTH_STRENGTH);
    _hands = settings.value(SETTING_HANDS, false).toBool();
    settings.endGroup();
}

QJsonObject FaceTrackingPlugin::configurationSettings() {
    FaceTracker::Output output;
    {
        std::lock_guard<std::mutex> lock(_outputMutex);
        output = _output;
    }
    const bool on = _enabled || _stillTest;
    FaceTracker::Status status = on ? output.status : FaceTracker::Status::Off;
    if (on && status == FaceTracker::Status::Off) {
        status = FaceTracker::Status::Starting;  // switched on; the tracker hasn't said anything yet
    }
    // listing the cameras opens none and asks nothing; the list is kept a few seconds, as a settings panel polls
    const int CAMERA_LIST_MS = 5000;
    if (!_camerasListed.isValid() || _camerasListed.elapsed() > CAMERA_LIST_MS) {
        _cameras = QJsonArray();
        for (const auto& camera : FaceTracker::cameras()) {
            _cameras.append(QJsonObject { { "id", camera.first }, { "name", camera.second } });
        }
        _camerasListed.start();
    }
    const bool paused = on && _inVR;
    // the hands the avatar follows now, while hands are on and the camera runs, for a settings panel to show
    const int handsSeen = (_handShown[0] ? 1 : 0) + (_handShown[1] ? 1 : 0);
    const bool handsRunning = on && _hands && !paused && status == FaceTracker::Status::Tracking;
    const char* HANDS_TEXT[] = { "No hands in view.", "One hand in view.", "Both hands in view." };
    return QJsonObject {
        { SETTING_ENABLED, on },
        { SETTING_CAMERA, _camera },
        { SETTING_MOUTH_STRENGTH, _mouthStrength },
        { SETTING_HANDS, _hands },
        { "cameras", _cameras },
        { "status", paused ? QString("pausedInVR") : statusName(status) },
        { "statusText", paused ? QString("Paused in VR.") : statusText(status) },
        { "detail", status == FaceTracker::Status::Off || paused ? QString() : output.detail },
        { "handsSeen", handsRunning ? handsSeen : 0 },
        { "handsText", handsRunning ? QString(HANDS_TEXT[handsSeen]) : QString() },
    };
}

void FaceTrackingPlugin::setConfigurationSettings(const QJsonObject configurationSettings) {
    const bool wasEnabled = _enabled;
    const QString wasCamera = _camera;
    if (configurationSettings.contains(SETTING_ENABLED)) {
        _enabled = configurationSettings[SETTING_ENABLED].toBool();
        _stillTest = false;  // the switch decides from now on, a test's picture or not
    }
    if (configurationSettings.contains(SETTING_CAMERA)) {
        _camera = configurationSettings[SETTING_CAMERA].toString();
    }
    if (configurationSettings.contains(SETTING_MOUTH_STRENGTH)) {
        _mouthStrength = glm::clamp((float)configurationSettings[SETTING_MOUTH_STRENGTH].toDouble(1.0),
                                    MIN_MOUTH_STRENGTH, MAX_MOUTH_STRENGTH);
    }
    if (configurationSettings.contains(SETTING_HANDS)) {
        const bool wereHands = _hands;
        _hands = configurationSettings[SETTING_HANDS].toBool();
        if (_hands && !wereHands) {
            _chestRestFrames = 0;  // the posture from now counts as upright
        }
        if (_tracker) {
            QMetaObject::invokeMethod(_tracker, "setHands", Qt::QueuedConnection, Q_ARG(bool, _hands));
        }
    }
    saveSettings();

    if (!_enabled && !_stillTest && _thread) {
        stopTracking(false);  // at once, so the camera's light goes out with the switch
    } else if (_thread && _camera != wasCamera) {
        startTracking();  // the new camera; pluginUpdate starts the tracker when it's switched on
    }
    if (_enabled != wasEnabled) {
        emit deviceStatusChanged(getName(), isRunning());
    }
}
