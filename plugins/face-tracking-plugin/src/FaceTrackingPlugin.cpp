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

const int HEAD_TURN_CHANNEL = 0;  // the device's only pose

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
const float MIN_HAND_PRESENCE = 0.6f;
const float HAND_LOST_SECONDS = 0.3f;      // the animation takes the arm back after this long without the hand
const float HAND_DEPTH_EASE_SECONDS = 0.15f;  // nearer and farther is the least sure, so it eases more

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
    _output = output;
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
}

void FaceTrackingPlugin::trackHands(const FaceTracker::Output& output,
                                    const controller::InputCalibrationData& inputCalibrationData) {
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
    // the avatar's eyes in its own frame, from its default pose; the calibration has them at the sensor's scale, and
    // the poses go out at the world's, as a headset's controllers do
    const float scale = extractUniformScale(inputCalibrationData.sensorToWorldMat);
    const glm::vec3 eyes = scale * extractTranslation(inputCalibrationData.defaultCenterEyeMat);

    for (const HandLandmarker::Hand& hand : output.hands.hands) {
        if (hand.presence < MIN_HAND_PRESENCE) {
            continue;
        }
        const int side = hand.right ? 1 : 0;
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
        // left's the other
        const glm::vec3 palmOut = glm::normalize(hand.right ? glm::cross(acrossIndex, acrossPinky)
                                                            : glm::cross(acrossPinky, acrossIndex));

        HandTarget& target = _handTargets[side];
        target.position = eyes + scale * cameraToAvatar(wrist - face);
        target.rotation = jointFrame(points[HandLandmarker::MIDDLE_FINGER_MCP] - fromWrist, palmOut);
        for (int finger = 0; finger < NUM_FINGERS; finger++) {
            for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
                const int at = FINGER_LANDMARKS[finger][std::min(joint, JOINTS_PER_FINGER - 2)];
                const int next = FINGER_LANDMARKS[finger][std::min(joint, JOINTS_PER_FINGER - 2) + 1];
                target.fingers[finger][joint] = jointFrame(points[next] - points[at], palmOut);
            }
        }
        if (!_handShown[side]) {
            _handPoses[side] = target;
            _handShown[side] = true;
        }
        _sinceHand[side] = 0.0f;
    }
}

void FaceTrackingPlugin::updateHands(float deltaTime) {
    const float ease = 1.0f - std::exp(-deltaTime / EASE_SECONDS);
    const float depthEase = 1.0f - std::exp(-deltaTime / HAND_DEPTH_EASE_SECONDS);
    for (int side = 0; side < 2; side++) {
        _sinceHand[side] = std::min(_sinceHand[side] + deltaTime, 2.0f * HAND_LOST_SECONDS);
        if (!_handShown[side]) {
            continue;
        }
        if (_sinceHand[side] > HAND_LOST_SECONDS) {
            releaseHand(side);
            continue;
        }
        HandTarget& pose = _handPoses[side];
        const HandTarget& target = _handTargets[side];
        // the avatar's forward and back is z
        pose.position.x += (target.position.x - pose.position.x) * ease;
        pose.position.y += (target.position.y - pose.position.y) * ease;
        pose.position.z += (target.position.z - pose.position.z) * depthEase;
        pose.rotation = glm::slerp(pose.rotation, target.rotation, ease);
        _inputDevice->_poseStateMap[HAND_CHANNELS[side]] = controller::Pose(pose.position, pose.rotation);
        for (int finger = 0; finger < NUM_FINGERS; finger++) {
            for (int joint = 0; joint < JOINTS_PER_FINGER; joint++) {
                glm::quat& rotation = pose.fingers[finger][joint];
                rotation = glm::slerp(rotation, target.fingers[finger][joint], ease);
                const controller::StandardPoseChannel channel = FINGER_CHANNELS[side][finger][joint];
                _inputDevice->_poseStateMap[channel] = controller::Pose(pose.position, rotation);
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

    FaceTracker::Output output;
    bool fresh;
    {
        std::lock_guard<std::mutex> lock(_outputMutex);
        output = _output;
        fresh = _outputFresh;
        _outputFresh = false;
    }

    if (_hands && wanted && fresh) {
        trackHands(output, inputCalibrationData);
    }
    if (_hands && wanted) {
        updateHands(deltaTime);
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
    return QJsonObject {
        { SETTING_ENABLED, on },
        { SETTING_CAMERA, _camera },
        { SETTING_MOUTH_STRENGTH, _mouthStrength },
        { SETTING_HANDS, _hands },
        { "cameras", _cameras },
        { "status", paused ? QString("pausedInVR") : statusName(status) },
        { "statusText", paused ? QString("Paused in VR.") : statusText(status) },
        { "detail", status == FaceTracker::Status::Off || paused ? QString() : output.detail },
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
        _hands = configurationSettings[SETTING_HANDS].toBool();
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
