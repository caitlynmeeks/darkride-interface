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
#include <limits>

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QLoggingCategory>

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

Q_DECLARE_LOGGING_CATEGORY(faceTracking)  // FaceTracker.cpp's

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

// the head's and the chest's turns and where the elbows point: pose channels whose standard joints (the hips, the right
// thigh, leg and foot) this device doesn't send; its hands' and fingers' channels are their own joints'
const int HEAD_TURN_CHANNEL = 0;
const int CHEST_TURN_CHANNEL = 1;
const int POLE_CHANNELS[2] = { 2, 3 };  // left, right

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

// how far away the face and a hand are comes from how big they look and the camera's field of view, which the system
// doesn't say (macOS has no such thing for a webcam): a guess, used only where the body model doesn't see the arm
const float WEBCAM_FIELD_OF_VIEW = 65.0f;  // degrees across; most laptop and desk webcams are 50 to 78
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

// The arms come from the body model's own 3D points (its world landmarks, in metres; their depth is the model's guess,
// the same with any camera): the directions of the upper arm and the forearm, put on the avatar's own arm from its
// shoulder (retargeting by bone direction). The hand lands where the person's arm shape puts it on this avatar, whatever
// the avatar's size, and the elbow points where theirs does. An arm is used only where the body model sees it and its
// wrist is the hand the hand model follows; otherwise the hand is placed from the face, and the elbow hangs.
const float ARM_SHOULDER_VISIBILITY = 0.5f;
// the elbow and the wrist: the model places an arm held up well even with its elbow a little below the frame's edge
// (test-kit, the business-person photo cut above the elbows: 0.89-0.92 and the same shape), not one hidden by the other
const float ARM_VISIBILITY = 0.3f;
const float ARM_WRIST_MATCH = 1.5f;   // the body model's wrist within this many palm lengths of the hand model's
const quint64 ARM_HOLD_FRAMES = 6;    // camera frames an arm seen is used for: the body model looks every other frame
// which hand is which: the body model sees the whole person, and its left and right don't swap as the hand model's can
// (a hand alone in the frame, its back to the camera). Where one arm ends at a hand, or of two the clearly nearer, the
// hand is that arm's; against the hand model's word only an arm from the body model's latest look says so, and a hand
// already shown changes side only when the body model says so a few frames in a row
const quint64 ARM_SIDE_FRAMES = 3;    // the latest look: every other frame, and one frame late at most
const float ARM_NEARER = 0.5f;        // where both arms end at a hand, the nearer wrist says, at most this share as far
// against the hand model's word, the arm's wrist this near (palm lengths) and this well seen: a well-seen arm's wrist sits
// within 0.2 of the hand's in test photos, and a misplaced one 1.15 away was the wrong word on test footage
// a shown wrist is kept this near its shoulder, of the arm's length (Body::place)
const float REACH_SHARE = 0.98f;
// where the elbow points, from the body model's arm: its depth (ahead or behind) counts this much against what the
// picture shows across and up, and it's fully believed once seen this far off the line from the shoulder to the hand
// across the picture (the sine of the upper arm's angle off that line: 0.35 is about 20 degrees)
const float ELBOW_DEPTH_TRUST = 0.3f;
const float ELBOW_ACROSS_SURE = 0.35f;
// and while the body model's arm briefly doesn't end at the hand (a frame or a few, on stills too), its last say on
// the elbow is kept this many camera frames (half a second) instead of the elbow snapping to hang and back (11-17)
const quint64 ARM_POLE_HOLD_FRAMES = 15;
// an elbow doesn't swing round its arm faster than this (radians a second): a faster change is the camera's
const float POLE_MAX_TURN = glm::radians(300.0f);
const float ARM_SIDE_MATCH = 0.75f;
const float ARM_SIDE_VISIBILITY = 0.5f;
const int ARM_SIDE_VOTES = 3;         // hand frames in a row the body model says a hand followed is the other (0.1 s)
// and a hand can't be the side whose arm the body model sees well ending this far from it (palm lengths): a right hand
// seen from its back reads as a left palm, and a second look at one hand, taken for the other, rose the other arm to it
// for a moment (Caity's hand test, 11-16). A well-seen arm's wrist sits within 0.2 of its hand in test photos
const float ARM_ELSEWHERE = 3.0f;
// where no arm's wrist is at a hand (a hand behind the head: its wrist hidden, and the hand model, seeing its back or a
// few fingers, can call it the other), the elbows say: the hand is the arm's whose elbow is up beside it, well seen
// (a raised elbow can be just past the frame's side), while the other elbow is far from it (an arm hanging at the
// side). In the arm's reach (ElbowSeen):
// a forearm is about three quarters of the shoulders' width. Clear cases only: in ordinary poses both elbows can be
// near a hand (test photos and footage: one within 1, the other 0.7 to 2.7 away)
const float ELBOW_BESIDE = 1.0f;
const float ELBOW_AWAY = 2.0f;
// an elbow outside the frame (a webcam that sees the head and shoulders, a hand at the chin) is the body model's guess:
// on photos of a hand at the chin with the elbow below the frame, its points put the wrist 21-26 cm in front of the
// mouth with the forearm level (4 of 5), as on a tester's own camera (27 cm). The face's place is measured, so there
// the hand is placed from the face and the elbow hangs; the arm takes over across this share of the frame's height
// inside its edge, so a hand doesn't jump as its elbow comes into view
const float ARM_ELBOW_EDGE = 0.1f;
// a hand near the face (at the chin, on a cheek, behind the head) is placed from the face even with the elbow in view:
// the body model's depth puts such a wrist 20-25 cm in front of the face (a tester's camera, her elbow in view: 24 cm),
// while the face and the hand are measured alike there, from how big they look. The arm then gives only where the elbow
// points. Measured from the palm's middle to the point between the eyes, in the face's widths: a hand at the chin is
// 0.8-0.95 away (test photos), hands at the chest about twice that; the arm takes over between the two
const float FACE_NEAR = 1.2f;
const float FACE_FAR = 1.8f;
// a hand the camera sees over the face or the neck is in front of them, or they'd hide it. How near a hand is comes
// from how big it looks against the face, and a person's hand and face sizes each differ from the average's: a hand
// under the chin read 3 to 12 cm farther than the face on test photos, and the avatar's hand went behind its neck
// (11-17). So such a hand's wrist is placed no farther than the face. Where the palm's middle counts as over them, in
// the face's widths from the point between the eyes: the face, an oval tilted with the head, a little inside its
// outline (the cheeks are one face width apart, the chin about 0.9 below the eyes, the hairline more than 0.7 above);
// and the neck below it, upright in the frame, as the head tilts on it
const float OVER_FACE_HALF_WIDTH = 0.45f;
const float OVER_FACE_ABOVE = 0.7f;
const float OVER_FACE_BELOW = 0.95f;
const float OVER_NECK_HALF_WIDTH = 0.35f;
const float OVER_NECK_BELOW = 1.6f;
const float ARM_MIN_SPLIT = 0.45f;    // the upper arm's share of the arm, as measured, kept within a person's
const float ARM_MAX_SPLIT = 0.62f;
const qint64 ARMS_LOG_MS = 10000;     // a line in the log this often while hands are seen: how often the arms placed them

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

// the body model's world frame (x toward the picture's right, y down, z away from the camera) as the avatar's
glm::vec3 bodyToAvatar(const glm::vec3& v) {
    return glm::vec3(-v.x, -v.y, v.z);
}

// where an elbow hangs when the camera doesn't say: down, a little out from the body and a little back
glm::vec3 restPole(int side) {
    return glm::normalize(glm::vec3(side == 0 ? -0.3f : 0.3f, -1.0f, 0.25f));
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

float angleBetweenDirections(const glm::vec3& a, const glm::vec3& b) {  // both of length 1
    return std::acos(glm::clamp(glm::dot(a, b), -1.0f, 1.0f));
}

// a direction turned toward another by at most this angle (both of length 1)
glm::vec3 turnToward(const glm::vec3& from, const glm::vec3& to, float maxRadians) {
    const float angle = angleBetweenDirections(from, to);
    if (angle <= maxRadians) {
        return to;
    }
    glm::vec3 axis = glm::cross(from, to);
    if (glm::length(axis) < 1.0e-6f) {  // opposite: about any axis across it
        axis = glm::cross(from, std::abs(from.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f));
    }
    return glm::normalize(glm::angleAxis(maxRadians, glm::normalize(axis)) * from);
}

// a direction part way from one to another (both of length 1)
glm::vec3 mixDirections(const glm::vec3& from, const glm::vec3& to, float weight) {
    const glm::vec3 mixed = glm::mix(from, to, weight);
    const float length = glm::length(mixed);
    return length > 1.0e-4f ? mixed / length : (weight < 0.5f ? from : to);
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

    // where a hand's wrist is shown: not behind the body, out of the head and the chest, and within reachShare of the
    // arm's reach (a straight arm's elbow flickers)
    glm::vec3 place(int side, glm::vec3 wrist, const HandShape& shape, float reachShare) const {
        wrist.z = std::min(wrist.z, mostBehind);
        // only nearer: the camera saw where the hand is across and up and down, and is unsure only of how near it is;
        // a hand held to the face is in front of it
        const glm::vec3 AHEAD(0.0f, 0.0f, -1.0f);
        // out of one, a hand may be pushed into another, and pushed ahead past the arm's reach: twice round, the reach
        // last. A wrist the arm can't reach straightens the elbow, and the IK doesn't settle on it: the wrist hunts
        const int ROUNDS = 2;
        for (int round = 0; round < ROUNDS; round++) {
            wrist += pushOut(wrist, shape, faceCenter, faceRadius, AHEAD) * AHEAD;
            wrist += pushOut(wrist, shape, skullCenter, skullRadius, AHEAD) * AHEAD;
            wrist += pushOut(wrist, shape, chestAxis, chestRadius, AHEAD, true, chestBottom, chestTop) * AHEAD;
            const glm::vec3 fromShoulder = wrist - shoulders[side];
            if (reach[side] > 0.0f && glm::length(fromShoulder) > reachShare * reach[side]) {
                wrist = shoulders[side] + reachShare * reach[side] * glm::normalize(fromShoulder);
            }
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
        inputs.push_back(controller::Input::NamedPair(
            controller::Input(_deviceID, POLE_CHANNELS[side], controller::ChannelType::POSE),
            QString(HAND_NAMES[side]) + "HandPoleVector"));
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
    _armsOn = qEnvironmentVariable("DARKRIDE_FACE_TRACKING_ARMS") != "0";
    if (!_armsOn) {
        qCInfo(faceTracking) << "DARKRIDE_FACE_TRACKING_ARMS=0: hands placed from the face only, the elbows guessed, no"
                             << "palm search brought forward (for a measurement)";
    }
    _swapSidesTest = _stillTest && qEnvironmentVariable("DARKRIDE_FACE_TRACKING_SWAP_HANDS") == "1";
    if (_swapSidesTest) {
        qCInfo(faceTracking) << "DARKRIDE_FACE_TRACKING_SWAP_HANDS=1: the hand model's left and right swapped (a test)";
    }
    const float reachTest = _stillTest ? qEnvironmentVariable("DARKRIDE_FACE_TRACKING_REACH").toFloat() : 0.0f;
    _reachShare = reachTest > 0.0f && reachTest <= 1.0f ? reachTest : REACH_SHARE;
    if (_reachShare != REACH_SHARE) {
        qCInfo(faceTracking) << "DARKRIDE_FACE_TRACKING_REACH: the hands kept within" << _reachShare
                             << "of the arm's reach (a test)";
    }
    _poleOffTest = _stillTest && qEnvironmentVariable("DARKRIDE_FACE_TRACKING_POLE") == "0";
    if (_poleOffTest) {
        qCInfo(faceTracking) << "DARKRIDE_FACE_TRACKING_POLE=0: hands placed by the arms, no elbow direction sent, the"
                             << "IK guesses it (a test)";
    }
    _hideWristsTest = _stillTest && qEnvironmentVariable("DARKRIDE_FACE_TRACKING_HIDE_WRISTS") == "1";
    if (_hideWristsTest) {
        qCInfo(faceTracking) << "DARKRIDE_FACE_TRACKING_HIDE_WRISTS=1: the body model's wrists taken as unseen"
                             << "(a test)";
    }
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
    _inputDevice->_poseStateMap[POLE_CHANNELS[side]] = controller::Pose();
    for (int finger = 0; finger < NUM_FINGERS; finger++) {
        for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
            _inputDevice->_poseStateMap[FINGER_CHANNELS[side][finger][joint]] = controller::Pose();
        }
    }
    _handShown[side] = false;
    _handIn[side] = 0.0f;
    _handSentValid[side] = false;
    _armPoleValid[side] = false;
    // the tracker's numbers start again with it: what was shown on this side is forgotten
    _trackSides.erase(std::remove_if(_trackSides.begin(), _trackSides.end(),
                                     [side](const TrackSide& known) { return known.side == side; }),
                      _trackSides.end());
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

void FaceTrackingPlugin::trackArms(const FaceTracker::Output& output) {
    // an arm not seen on this look keeps the last one seen until it's too old (ARM_HOLD_FRAMES)
    const PoseLandmarker::Result& body = output.body;
    if (!body.found) {
        return;
    }
    const int POINTS[2][3] = {
        { PoseLandmarker::LEFT_SHOULDER, PoseLandmarker::LEFT_ELBOW, PoseLandmarker::LEFT_WRIST },
        { PoseLandmarker::RIGHT_SHOULDER, PoseLandmarker::RIGHT_ELBOW, PoseLandmarker::RIGHT_WRIST },
    };
    // the shoulders' width in the frame's pixels, both well seen: how far an arm reaches, as the camera sees this
    // person
    const bool shouldersSeen = body.visibility[PoseLandmarker::LEFT_SHOULDER] >= ARM_SHOULDER_VISIBILITY &&
                               body.visibility[PoseLandmarker::RIGHT_SHOULDER] >= ARM_SHOULDER_VISIBILITY;
    const float shoulders = shouldersSeen ? glm::distance(glm::vec2(body.landmarks[PoseLandmarker::LEFT_SHOULDER]),
                                                          glm::vec2(body.landmarks[PoseLandmarker::RIGHT_SHOULDER]))
                                          : 0.0f;
    for (int side = 0; side < 2; side++) {
        const int shoulder = POINTS[side][0];
        const int elbow = POINTS[side][1];
        const int wrist = POINTS[side][2];
        if (_stillTest && output.frame % 30 == 1) {
            // a test's log: how the body model sees each arm, about once a second (it looks on every other frame)
            const glm::vec3& at = body.landmarks[elbow];
            const glm::vec3& end = body.landmarks[wrist];
            qCInfo(faceTracking).nospace()
                << "arm seen: frame " << output.frame << (side ? " right" : " left") << " shoulder "
                << body.visibility[shoulder] << ", elbow at " << at.x << "," << at.y << " of "
                << output.frameSize.width() << "x" << output.frameSize.height() << " seen " << body.visibility[elbow]
                << ", wrist at " << end.x << "," << end.y << " seen " << body.visibility[wrist];
        }
        // the elbow, whatever the rest of the arm
        ElbowSeen& elbowSeen = _elbows[side];
        elbowSeen.pixel = glm::vec2(body.landmarks[elbow]);
        elbowSeen.visibility = body.visibility[elbow];
        elbowSeen.reach = std::max(shoulders, glm::distance(glm::vec2(body.landmarks[shoulder]), elbowSeen.pixel));
        elbowSeen.frame = output.frame;
        elbowSeen.seen = shoulders > 0.0f;
        if (_hideWristsTest) {
            continue;
        }
        if (body.visibility[shoulder] < ARM_SHOULDER_VISIBILITY || body.visibility[elbow] < ARM_VISIBILITY ||
            body.visibility[wrist] < ARM_VISIBILITY) {
            continue;
        }
        const glm::vec3 upper = bodyToAvatar(body.world[elbow] - body.world[shoulder]);
        const glm::vec3 fore = bodyToAvatar(body.world[wrist] - body.world[elbow]);
        const float upperLength = glm::length(upper);
        const float foreLength = glm::length(fore);
        const float MIN_BONE = 0.05f;  // meters: shorter is the model unsure, not an arm
        if (upperLength < MIN_BONE || foreLength < MIN_BONE) {
            continue;
        }
        ArmShape& arm = _arms[side];
        arm.upper = upper / upperLength;
        arm.fore = fore / foreLength;
        arm.split = glm::clamp(upperLength / (upperLength + foreLength), ARM_MIN_SPLIT, ARM_MAX_SPLIT);
        arm.wristPixel = glm::vec2(body.landmarks[wrist]);
        arm.wristVisibility = body.visibility[wrist];
        const glm::vec2 elbowPixel(body.landmarks[elbow]);
        const float width = (float)output.frameSize.width();
        const float height = (float)output.frameSize.height();
        const float inside = std::min({ elbowPixel.x, width - elbowPixel.x, elbowPixel.y, height - elbowPixel.y });
        arm.elbowInView = height > 0.0f ? glm::clamp(inside / (ARM_ELBOW_EDGE * height), 0.0f, 1.0f) : 0.0f;
        arm.frame = output.frame;
        arm.seen = true;
    }
}

void FaceTrackingPlugin::trackHands(const FaceTracker::Output& output,
                                    const controller::InputCalibrationData& inputCalibrationData) {
    // the arms first: the body model looks on frames the hand model may skip
    if (output.bodyFresh && _armsOn) {
        trackArms(output);
    }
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
        // the face's up in the camera's frame (y up), as the frame's (y down); a face tipped far forward or back keeps
        // the last
        const glm::vec3 up = output.result.rotation * glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec2 inFrame(up.x, -up.y);
        const float MIN_UP = 0.3f;
        if (glm::length(inFrame) > MIN_UP) {
            _faceUp = glm::normalize(inFrame);
        }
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
    const float faceDepth = focal * FACE_WIDTH / _faceWidth;
    const glm::vec3 face = inCamera(_faceCenter, faceDepth);
    // whether a point in the frame is over the face or the neck (OVER_FACE_*)
    auto isOverFace = [&](const glm::vec2& pixel) {
        const glm::vec2 from = (pixel - _faceCenter) / _faceWidth;
        const glm::vec2 down = -_faceUp;
        const float below = glm::dot(from, down);
        const float across = glm::dot(from, glm::vec2(-down.y, down.x));
        const float height = below > 0.0f ? OVER_FACE_BELOW : OVER_FACE_ABOVE;
        const float inOval = (across * across) / (OVER_FACE_HALF_WIDTH * OVER_FACE_HALF_WIDTH) +
                             (below * below) / (height * height);
        return inOval <= 1.0f ||
               (std::abs(from.x) <= OVER_NECK_HALF_WIDTH && from.y >= 0.0f && from.y <= OVER_NECK_BELOW);
    };
    // the avatar's eyes in its own frame, from its default pose, carried by the chest's lean as yours are by yours; the
    // calibration has them at the sensor's scale, and the poses go out at the world's, as a headset's controllers do
    const float scale = extractUniformScale(inputCalibrationData.sensorToWorldMat);
    const ChestLean lean(inputCalibrationData, chestLean());
    const glm::vec3 eyes = lean.head(scale * extractTranslation(inputCalibrationData.defaultCenterEyeMat));
    // and its shoulders and arms' reach, for the hands the arms place
    const Body body(inputCalibrationData, lean);

    // the hands to follow, and which is which: the arm that ends at it, where the body model sees one (ARM_SIDE_FRAMES);
    // else the hand model's word, unless two say the same (the less sure is the other), or an unsure one is alone while
    // one hand is followed (it's that one)
    const float width = (float)output.frameSize.width();
    const float height = (float)output.frameSize.height();
    struct Seen {
        const HandLandmarker::Hand* hand;
        TrackSide sides;  // its side, and whether the body model said it
        int said;         // the hand model's word, and the arms' gaps (a test's log)
        float ownGap;
        float otherGap;
        float pixels;     // its palm's size
    };
    std::vector<Seen> seen;
    // the palm's size in the frame's pixels and in meters, measured both ways; the landmarks' z (pixels from the wrist's
    // depth) keeps a tilted palm the same size
    auto palmSize = [](const HandLandmarker::Hand& hand, float& pixels, float& meters) {
        const int PALM[][2] = { { HandLandmarker::WRIST, HandLandmarker::INDEX_FINGER_MCP },
                                { HandLandmarker::WRIST, HandLandmarker::PINKY_MCP },
                                { HandLandmarker::INDEX_FINGER_MCP, HandLandmarker::PINKY_MCP },
                                { HandLandmarker::WRIST, HandLandmarker::MIDDLE_FINGER_MCP } };
        pixels = 0.0f;
        meters = 0.0f;
        for (const auto& bone : PALM) {
            meters += glm::distance(hand.world[bone[0]], hand.world[bone[1]]);
            pixels += glm::distance(hand.landmarks[bone[0]], hand.landmarks[bone[1]]);
        }
    };
    // how far the body model's arm on that side ends from this hand's wrist, in the hand's palm lengths (the four
    // measures' average); none where the arm isn't fresh
    auto armGap = [&](int side, const HandLandmarker::Hand& hand, float pixels, quint64 frames = ARM_HOLD_FRAMES) {
        const ArmShape& arm = _arms[side];
        if (!arm.seen || output.frame - arm.frame > frames || pixels <= 0.0f) {
            return std::numeric_limits<float>::max();
        }
        return glm::distance(arm.wristPixel, glm::vec2(hand.landmarks[HandLandmarker::WRIST])) / (0.25f * pixels);
    };
    // whether the body model's arm on that side is fresh and ends at this hand's wrist (its fingers' side of it)
    auto armFor = [&](int side, const HandLandmarker::Hand& hand, float pixels) {
        return armGap(side, hand, pixels) < ARM_WRIST_MATCH;
    };
    // whether the body model's latest look sees that side's wrist well, and far from this hand (ARM_ELSEWHERE): it isn't
    // that arm's hand
    auto armElsewhere = [&](int side, const HandLandmarker::Hand& hand, float pixels) {
        const ArmShape& arm = _arms[side];
        return arm.seen && output.frame - arm.frame <= ARM_SIDE_FRAMES && arm.wristVisibility >= ARM_SIDE_VISIBILITY &&
               armGap(side, hand, pixels, ARM_SIDE_FRAMES) >= ARM_ELSEWHERE;
    };
    // a test's log: a hand the arms turned to the other side or left out
    auto logElsewhere = [&](const HandLandmarker::Hand& hand, int side, const char* what) {
        if (_stillTest) {
            qCInfo(faceTracking).nospace() << "hand side: frame " << output.frame << " hand " << hand.track << " taken as "
                                           << (side ? "right" : "left") << ", its arm well seen elsewhere: " << what;
        }
    };
    auto isPalmCut = [&](const HandLandmarker::Hand& hand) {
        return std::any_of(std::begin(PALM_LANDMARKS), std::end(PALM_LANDMARKS), [&](int landmark) {
            const glm::vec3& at = hand.landmarks[landmark];
            return at.x < 0.0f || at.x > width || at.y < 0.0f || at.y > height;
        });
    };
    // (how sure each hand is, the tracker has judged already)
    for (const HandLandmarker::Hand& hand : output.hands.hands) {
        float pixels;
        float meters;
        palmSize(hand, pixels, meters);
        // a palm cut by the frame's edge (a hand coming up from below it) can't be measured, so the hand model's word
        // places nothing: where an arm ends at it, the arm places it, as that arm's side; where none does, it's left out
        const bool cut = isPalmCut(hand);
        const int said = (hand.right != _swapSidesTest) ? 1 : 0;
        // the arm that ends at it, as the body model sees it: the one arm that does, or of two the clearly nearer (a
        // hidden arm's wrist can be guessed at the other's hand)
        const float ownGap = armGap(said, hand, pixels);
        const float otherGap = armGap(1 - said, hand, pixels);
        const bool otherNearer = otherGap < ownGap;
        const float nearer = otherNearer ? otherGap : ownGap;
        const float farther = otherNearer ? ownGap : otherGap;
        int bodySide = -1;
        if (nearer < ARM_WRIST_MATCH) {
            if (farther >= ARM_WRIST_MATCH || nearer < ARM_NEARER * farther) {
                bodySide = otherNearer ? 1 - said : said;
            } else {
                _bodySides[2]++;
            }
        }
        // against the hand model, only an arm from the body model's latest look (ARM_SIDE_FRAMES) whose wrist is well
        // seen and close (ARM_SIDE_MATCH); or at a cut palm, which the hand model's word can't place
        if (bodySide == 1 - said && !cut &&
            (armGap(bodySide, hand, pixels, ARM_SIDE_FRAMES) >= ARM_SIDE_MATCH ||
             _arms[bodySide].wristVisibility < ARM_SIDE_VISIBILITY)) {
            bodySide = -1;
        }
        // where no arm's wrist is at it, the elbows: the one up beside it, while the other is far away (ELBOW_BESIDE)
        if (bodySide < 0 && !cut) {
            const glm::vec2 at(hand.landmarks[HandLandmarker::WRIST]);
            auto reaches = [&](int side) {  // the elbow's distance from the hand's wrist in its arm's reach, or -1
                const ElbowSeen& elbow = _elbows[side];
                return elbow.seen && output.frame - elbow.frame <= ARM_SIDE_FRAMES && elbow.reach > 0.0f
                           ? glm::distance(elbow.pixel, at) / elbow.reach
                           : -1.0f;
            };
            auto beside = [&](int side) {
                const ElbowSeen& elbow = _elbows[side];
                const float reach = reaches(side);
                return reach >= 0.0f && reach <= ELBOW_BESIDE && elbow.visibility >= ARM_SIDE_VISIBILITY;
            };
            for (int side = 0; side < 2; side++) {
                if (beside(side) && reaches(1 - side) >= ELBOW_AWAY) {
                    bodySide = side;
                    _elbowSides++;
                }
            }
        }
        // a hand followed keeps the side it's shown as: the body model turns it only by saying so ARM_SIDE_VOTES frames
        // in a row (a moment's wrong word doesn't swap the arms), and what the body model said holds while it says
        // nothing (an arm hidden a moment); a hand new in view takes the body model's word at once
        TrackSide sides { hand.track, bodySide >= 0 ? bodySide : said, bodySide >= 0, 0 };
        const auto last = std::find_if(_trackSides.begin(), _trackSides.end(),
                                       [&](const TrackSide& known) { return known.track == hand.track; });
        if (last != _trackSides.end()) {
            if (bodySide < 0 && last->byBody) {
                sides.side = last->side;
                sides.byBody = true;
            } else if (bodySide >= 0 && bodySide != last->side && last->against + 1 < ARM_SIDE_VOTES) {
                sides.side = last->side;
                sides.byBody = last->byBody;
                sides.against = last->against + 1;
            }
        }
        if (!sides.byBody && armElsewhere(sides.side, hand, pixels)) {
            if (armElsewhere(1 - sides.side, hand, pixels)) {
                logElsewhere(hand, sides.side, "left out, the other arm's is too");
                _armsElsewhere[1]++;
                continue;  // neither arm ends at it: it isn't one of the person's hands
            }
            logElsewhere(hand, sides.side, "the other side's");
            sides.side = 1 - sides.side;
            sides.against = 0;
            _armsElsewhere[0]++;
        }
        if (cut && !armFor(sides.side, hand, pixels)) {
            continue;  // a cut palm no arm of its side ends at can't be measured
        }
        if (sides.byBody) {
            _bodySides[sides.side == said ? 1 : 0]++;
        }
        seen.push_back({ &hand, sides, said, ownGap, otherGap, pixels });
    }
    if (seen.size() == 2 && seen[0].sides.side == seen[1].sides.side) {
        // the one the body model didn't say, or else the less sure, is the other hand
        Seen& change = seen[0].sides.byBody != seen[1].sides.byBody
                           ? (seen[0].sides.byBody ? seen[1] : seen[0])
                           : (seen[0].hand->handednessScore < seen[1].hand->handednessScore ? seen[0] : seen[1]);
        if (armElsewhere(1 - change.sides.side, *change.hand, change.pixels)) {
            // the other arm, well seen, ends far from it: a second look at the same hand, not the other one
            logElsewhere(*change.hand, 1 - change.sides.side, "left out, a second look at the other hand");
            _armsElsewhere[1]++;
            seen.erase(seen.begin() + (&change - seen.data()));
        } else {
            change.sides.side = 1 - change.sides.side;
        }
    } else if (seen.size() == 1 && !seen[0].sides.byBody && seen[0].hand->handednessScore < SURE_HANDEDNESS &&
               _handShown[0] != _handShown[1]) {
        seen[0].sides.side = _handShown[0] ? 0 : 1;
    }
    if (_stillTest) {
        // a test's log: each hand shown on another side than on the last frame, or, new in view, than the hand model said
        for (const Seen& each : seen) {
            const auto last = std::find_if(_trackSides.begin(), _trackSides.end(),
                                           [&](const TrackSide& known) { return known.track == each.hand->track; });
            if (each.sides.side != (last != _trackSides.end() ? last->side : each.said)) {
                const glm::vec3& at = each.hand->landmarks[HandLandmarker::WRIST];
                qCInfo(faceTracking).nospace()
                    << "hand side: frame " << output.frame << " hand " << each.hand->track << " said "
                    << (each.said ? "right " : "left ") << each.hand->handednessScore << " -> "
                    << (each.sides.side ? "right" : "left") << (each.sides.byBody ? " by the body" : "")
                    << "; wrist at " << at.x << "," << at.y << "; gaps own " << each.ownGap << " other "
                    << each.otherGap;
            }
        }
    }
    _trackSides.clear();
    for (const Seen& each : seen) {
        _trackSides.push_back(each.sides);
    }

    for (const Seen& each : seen) {
        const HandLandmarker::Hand& hand = *each.hand;
        const int side = each.sides.side;
        float pixels;
        float meters;
        palmSize(hand, pixels, meters);
        if (pixels <= 0.0f) {
            continue;
        }
        glm::vec2 palm(0.0f);
        for (int landmark : PALM_LANDMARKS) {
            palm += glm::vec2(hand.landmarks[landmark]);
        }
        palm /= (float)std::size(PALM_LANDMARKS);
        // its distance from its size; seen over the face or the neck, no farther than the face (OVER_FACE_*), along
        // the line the camera sees it on
        const float wristDepth = focal * meters / pixels;
        const bool cut = isPalmCut(hand);
        const bool overFace = !cut && isOverFace(palm);
        const bool broughtIn = overFace && wristDepth > faceDepth;
        if (broughtIn) {
            _overFaceFrames[side]++;
        }
        const glm::vec3 wrist = inCamera(glm::vec2(hand.landmarks[HandLandmarker::WRIST]),
                                         broughtIn ? faceDepth : wristDepth);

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
        measured.pole = restPole(side);
        // the arm, where the body model sees it and its wrist is this hand's: the hand where the arm's shape puts it on
        // the avatar's own arm, and the elbow where it points; with the elbow at or past the frame's edge, the face
        // places the hand and the elbow hangs (ARM_ELBOW_EDGE), and near the face, the face places the hand and the
        // arm gives the elbow (FACE_NEAR); a cut palm has only its arm
        const ArmShape& arm = _arms[side];
        const glm::vec3 shoulderToWrist = arm.split * arm.upper + (1.0f - arm.split) * arm.fore;
        const float MIN_REACH = 0.1f;  // of the arm's length: a wrist folded onto its shoulder has no direction
        const bool armEndsHere = armFor(side, hand, pixels) && glm::length(shoulderToWrist) > MIN_REACH;
        if (!armEndsHere && cut) {
            continue;  // a cut palm's distance can't be measured (its side may have changed in the handedness vote)
        }
        const float elbowShare = armEndsHere ? (cut ? 1.0f : arm.elbowInView) : 0.0f;
        float faceShare = 0.0f;
        if (!cut) {
            const float apart = glm::distance(palm, _faceCenter) / _faceWidth;
            faceShare = glm::clamp((FACE_FAR - apart) / (FACE_FAR - FACE_NEAR), 0.0f, 1.0f);
            if (_stillTest && output.frame % 30 == 1) {
                // a test's log: how near the face each hand is, about once a second, and whether it's over it
                qCInfo(faceTracking).nospace()
                    << "hand by the face: frame " << output.frame << (side ? " right" : " left") << " palm " << apart
                    << " face widths from the eyes, the face's share " << faceShare << ", the elbow in view "
                    << elbowShare << "; over the face or neck " << overFace << ", the wrist read "
                    << 100.0f * (wristDepth - faceDepth) << " cm farther than the face"
                    << (broughtIn ? ", placed at the face's" : "");
            }
        }
        const float armShare = elbowShare * (1.0f - faceShare);
        _handFrames[side]++;
        if (elbowShare > 0.0f) {
            if (armShare > 0.0f) {
                const glm::vec3 byArm = body.shoulders[side] + body.reach[side] * shoulderToWrist;
                measured.position = glm::mix(measured.position, byArm, armShare);
                _armFrames[side]++;
            }
            if (faceShare > 0.0f) {
                _nearFaceFrames[side]++;
            }
            // the elbow's direction: the upper arm's off the line from the shoulder to where the hand is placed (the
            // arm's own wrist, where the arm places it); a straight arm has none, and hangs
            const glm::vec3 toHand = measured.position - body.shoulders[side];
            const float toHandLength = glm::length(toHand);
            if (toHandLength > 1.0e-4f) {
                const glm::vec3 along = toHand / toHandLength;
                glm::vec3 bend = arm.upper - glm::dot(arm.upper, along) * along;
                // one camera is least sure of how near the elbow is: its ahead-or-behind flipped every few frames on
                // moving arms, and the IK's elbow swung round the arm by up to 142 degrees with it (arms-1113, 11-17).
                // The avatar's x and y are across the picture and up it; z is depth
                bend.z *= ELBOW_DEPTH_TRUST;
                // and an elbow seen barely off the line from the shoulder to the hand, across the picture, points at
                // the camera or away from it, and says little of which way: it gives way to the rest
                const float acrossPicture = glm::length(glm::vec2(bend.x, bend.y));
                const float sure = glm::clamp(acrossPicture / ELBOW_ACROSS_SURE, 0.0f, 1.0f);
                // against a bend's sine: a straight arm's elbow turns smoothly to the rest
                const float REST_SHARE = 0.15f;
                const glm::vec3 pole = bend + REST_SHARE * restPole(side);
                if (glm::length(pole) > 1.0e-4f) {
                    measured.pole = mixDirections(measured.pole, glm::normalize(pole), elbowShare * sure);
                }
            }
            _armPole[side] = measured.pole;
            _armPoleFrame[side] = output.frame;
            _armPoleValid[side] = true;
        } else {
            if (armEndsHere) {
                _elbowOutFrames[side]++;
            }
            if (_armPoleValid[side] && output.frame - _armPoleFrame[side] <= ARM_POLE_HOLD_FRAMES) {
                measured.pole = _armPole[side];
            }
        }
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

        if (_stillTest) {
            // a test's log, every frame: what the filter is given for the hand's turn and the elbow's direction, and the
            // palm's points it's measured from, so a test can try the filter on them afterwards
            auto text = [](const glm::vec3& v) { return QString("%1,%2,%3").arg(v.x, 0, 'f', 5).arg(v.y, 0, 'f', 5)
                                                                           .arg(v.z, 0, 'f', 5); };
            const glm::quat& turn = measured.rotation;
            qCInfo(faceTracking).noquote()
                << "hand raw: frame" << output.frame << (side ? "right" : "left") << "dt"
                << QString::number(deltaTime, 'f', 5) << "turn"
                << QString("%1,%2,%3,%4").arg(turn.w, 0, 'f', 5).arg(turn.x, 0, 'f', 5).arg(turn.y, 0, 'f', 5)
                                          .arg(turn.z, 0, 'f', 5)
                << "pole" << text(measured.pole) << "elbow" << QString::number(elbowShare, 'f', 3) << "palm"
                << text(points[HandLandmarker::WRIST]) << text(points[HandLandmarker::INDEX_FINGER_MCP])
                << text(points[HandLandmarker::MIDDLE_FINGER_MCP]) << text(points[HandLandmarker::RING_FINGER_MCP])
                << text(points[HandLandmarker::PINKY_MCP]);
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
            const float poleWeight = oneEuroWeight(speeds.pole, angleBetweenDirections(target.pole, measured.pole), deltaTime,
                                                   TURN_MIN_CUTOFF, TURN_BETA);
            target.pole = mixDirections(target.pole, measured.pole, poleWeight);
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

    // how often the arms placed the hands, for a test's log and a person's
    if (!_sinceArmsLogged.isValid()) {
        _sinceArmsLogged.start();
    } else if (_sinceArmsLogged.elapsed() >= ARMS_LOG_MS) {
        if (_handFrames[0] > 0 || _handFrames[1] > 0) {
            auto share = [](int part, int whole) { return whole > 0 ? (100 * part + whole / 2) / whole : 0; };
            qCInfo(faceTracking).nospace() << "hands placed by the arms: left " << share(_armFrames[0], _handFrames[0])
                                           << "% of " << _handFrames[0] << " frames, right "
                                           << share(_armFrames[1], _handFrames[1]) << "% of " << _handFrames[1]
                                           << "; by the face, the elbow out of view: left " << _elbowOutFrames[0]
                                           << ", right " << _elbowOutFrames[1] << "; by the face, near it: left "
                                           << _nearFaceFrames[0] << ", right " << _nearFaceFrames[1]
                                           << "; which hand, by the body: the other " << _bodySides[0] << ", the same "
                                           << _bodySides[1] << ", unsure " << _bodySides[2] << "; by the elbows "
                                           << _elbowSides << "; the arm well seen elsewhere: to the other side "
                                           << _armsElsewhere[0] << ", left out " << _armsElsewhere[1]
                                           << "; over the face, read farther, brought in front: left "
                                           << _overFaceFrames[0] << ", right " << _overFaceFrames[1];
        }
        _handFrames = { { 0, 0 } };
        _armFrames = { { 0, 0 } };
        _elbowOutFrames = { { 0, 0 } };
        _nearFaceFrames = { { 0, 0 } };
        _bodySides = { { 0, 0, 0 } };
        _elbowSides = 0;
        _armsElsewhere = { { 0, 0 } };
        _overFaceFrames = { { 0, 0 } };
        _sinceArmsLogged.restart();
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
                                         body.place(side, pose.position, target.shape, _reachShare), in);
        const glm::quat rest = Body::restRotation(side);
        HandTarget shown;
        shown.position = wrist;
        shown.rotation = glm::slerp(rest, pose.rotation, in);
        pose.pole = turnToward(pose.pole, mixDirections(pose.pole, target.pole, ease), POLE_MAX_TURN * deltaTime);
        shown.pole = mixDirections(restPole(side), pose.pole, in);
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
        if (first || angleBetweenDirections(sent.pole, shown.pole) > HOLD_RADIANS) {
            sent.pole = shown.pole;
        }
        _inputDevice->_poseStateMap[HAND_CHANNELS[side]] = controller::Pose(sent.position, sent.rotation);
        // the elbow's direction goes to this computer's IK only: what the others see is the arm it makes (none: the IK
        // guesses it)
        if (_armsOn && !_poleOffTest) {
            _inputDevice->_poseStateMap[POLE_CHANNELS[side]] = controller::Pose(sent.pole, glm::quat());
        }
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
