//
//  FaceTrackingPlugin.h
//  plugins/face-tracking-plugin/src
//
//  Webcam face tracking: your camera moves your avatar's face (ARKit's 52 blendshapes, under the engine's names) and,
//  in desktop mode, turns its head. Off unless switched on; the camera and the models run only while it's on, on a
//  thread of their own. The picture never leaves the computer: only the face's weights and the head's turn go on, as
//  any face tracker's do.
//
//  Settings (InputConfiguration's configurationSettings and setConfigurationSettings, for "Face Tracking"):
//    enabled        whether it's on (saved)
//    camera         the camera's id, "" for the system's default (saved)
//    mouthStrength  how strongly the jaw and lips follow, 1 as tracked; small mouths want 2 to 3 (saved)
//    hands          whether the camera moves your avatar's hands and fingers too, while face tracking is on, and
//                   leans its chest as your shoulders tilt (saved)
//    cameras        (read only) [{ id, name }] the cameras there are
//    status         (read only) off, starting, askingPermission, blocked, noCamera, cameraFailed, modelFailed,
//                   lookingForFace, tracking or pausedInVR (a headset hides the face: the camera is off meanwhile);
//                   statusText says it in words, detail what failed
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <array>
#include <memory>
#include <mutex>
#include <vector>

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QThread>

#include <controllers/InputDevice.h>
#include <plugins/InputPlugin.h>

#include "FaceTracker.h"

class FaceTrackingPlugin : public InputPlugin {
    Q_OBJECT
public:
    static const char* NAME;
    static const char* ID;

    ~FaceTrackingPlugin();

    bool isSupported() const override { return true; }
    const QString getName() const override { return NAME; }
    const QString getID() const override { return ID; }
    bool isRunning() const override { return _active && _enabled; }

    bool activate() override;
    void deactivate() override;

    void pluginFocusOutEvent() override {}
    void pluginUpdate(float deltaTime, const controller::InputCalibrationData& inputCalibrationData) override;

    void saveSettings() const override;
    void loadSettings() override;

    QJsonObject configurationSettings() override;
    void setConfigurationSettings(const QJsonObject configurationSettings) override;

private:
    class InputDevice : public controller::InputDevice {
    public:
        InputDevice() : controller::InputDevice("FaceTracking") {}

        controller::Input::NamedVector getAvailableInputs() const override;
        QString getDefaultMappingConfig() const override;

    private:
        friend class FaceTrackingPlugin;
    };

    void startTracking();
    void stopTracking(bool wait);
    void onOutput(quint64 generation, const FaceTracker::Output& output);
    void releaseFace();
    void trackArms(const FaceTracker::Output& output);
    void trackHands(const FaceTracker::Output& output, const controller::InputCalibrationData& inputCalibrationData);
    void updateHands(float deltaTime, const controller::InputCalibrationData& inputCalibrationData);
    void releaseHand(int side);
    void trackChest(const FaceTracker::Output& output);
    void updateChest(float deltaTime);
    void releaseChest();
    float chestLean() const;  // the chest's lean as the avatar has it now (as sent), degrees

    std::shared_ptr<InputDevice> _inputDevice { std::make_shared<InputDevice>() };

    bool _enabled { false };
    QString _camera;
    float _mouthStrength { 1.0f };
    bool _hands { false };

    bool _stillTest { false };  // DARKRIDE_FACE_TRACKING_STILL
    bool _armsOn { true };      // DARKRIDE_FACE_TRACKING_ARMS=0: no arms from the body model (a measurement's A side)
    bool _swapSidesTest { false };  // DARKRIDE_FACE_TRACKING_SWAP_HANDS=1 with a still: the hand model's left and right
                                    // swapped, as it can get them on a live camera, so a test shows the body model's fix
    // DARKRIDE_FACE_TRACKING_HIDE_WRISTS=1 with a still: the body model's wrists unseen, as a hand behind the head's
    // is, so only the elbows can say which hand is which
    bool _hideWristsTest { false };
    // DARKRIDE_FACE_TRACKING_REACH=<share> with a still: how near its shoulder a hand is kept, of the arm's length (a
    // test; else REACH_SHARE)
    float _reachShare { 1.0f };
    // DARKRIDE_FACE_TRACKING_POLE=0 with a still: hands placed by the arms, no elbow direction sent (a test)
    bool _poleOffTest { false };
    bool _inVR { false };
    QJsonArray _cameras;
    QElapsedTimer _camerasListed;

    QThread* _thread { nullptr };
    FaceTracker* _tracker { nullptr };
    std::mutex _outputMutex;
    quint64 _generation { 0 };  // each start's number, under the mutex: a stopped tracker's late frames are dropped
    FaceTracker::Output _output;  // the tracker's latest
    bool _outputFresh { false };

    // the main thread's: the face as given to the avatar, eased toward the tracker's latest
    bool _faceShown { false };
    float _sinceFace { 0.0f };
    std::array<float, FaceLandmarker::NUM_BLENDSHAPES> _targetWeights {};
    std::array<float, FaceLandmarker::NUM_BLENDSHAPES> _weights {};
    glm::vec3 _targetHead;  // pitch, yaw and roll, degrees, from straight ahead
    glm::vec3 _head;
    glm::vec3 _straightAhead;  // the first second's average: that posture counts as straight ahead
    int _straightAheadFrames { 0 };

    // the main thread's: each hand (left, right) as given to the avatar, eased toward the tracker's latest; in the
    // avatar's frame, each joint's frame as OpenXrInputPlugin gives it
    struct HandTarget {
        glm::vec3 position;  // the wrist
        glm::quat rotation;
        std::array<std::array<glm::quat, 4>, 5> fingers;  // thumb to little finger, each from its base
        std::array<glm::vec3, HandLandmarker::NUM_LANDMARKS> shape;  // the landmarks from the wrist
        glm::vec3 pole { 0.0f, -1.0f, 0.0f };  // where the elbow points (the IK's pole vector), a direction
    };
    // the One Euro filter's speeds for a hand (FaceTrackingPlugin.cpp): across and up and down, nearer and farther, its
    // turn and each finger joint's
    struct HandSpeeds {
        float across { 0.0f };
        float depth { 0.0f };
        float turn { 0.0f };
        float pole { 0.0f };
        std::array<std::array<float, 4>, 5> fingers {};
    };
    std::array<HandTarget, 2> _handTargets;  // the tracker's, filtered
    std::array<HandTarget, 2> _handPoses;    // eased toward those at the display's rate
    std::array<HandSpeeds, 2> _handSpeeds;
    std::array<HandTarget, 2> _handSent;  // as last given to the avatar, fingers relative to the joint before each
    std::array<bool, 2> _handSentValid { { false, false } };
    // the elbow's direction the body model's arm last gave each side, and the camera frame: held through a brief
    // dropout of the arm (ARM_POLE_HOLD_FRAMES)
    std::array<glm::vec3, 2> _armPole { { glm::vec3(0.0f), glm::vec3(0.0f) } };
    std::array<quint64, 2> _armPoleFrame { { 0, 0 } };
    std::array<bool, 2> _armPoleValid { { false, false } };
    std::array<bool, 2> _handShown { { false, false } };
    std::array<float, 2> _sinceHand { { 0.0f, 0.0f } };
    std::array<float, 2> _handIn { { 0.0f, 0.0f } };  // 0 at the arm's rest, 1 where the camera sees the hand
    float _sinceHandsFrame { 0.0f };  // since the tracker's last frame with the hands, for the filter
    // the main thread's: each arm (left, right) as the body model last saw it, in the avatar's frame
    struct ArmShape {
        glm::vec3 upper;       // from the shoulder toward the elbow, a direction
        glm::vec3 fore;        // from the elbow toward the wrist, a direction
        float split { 0.5f };  // the upper arm's share of the arm's length
        glm::vec2 wristPixel;  // the wrist in the frame's pixels: whether the hand seen is this arm's
        float wristVisibility { 0.0f };  // and how well the body model sees it
        float elbowInView { 0.0f };  // 1 with the elbow well inside the frame, 0 at or past its edge (ARM_ELBOW_EDGE)
        quint64 frame { 0 };   // the camera frame it was seen on
        bool seen { false };
    };
    std::array<ArmShape, 2> _arms;
    // and each elbow as it last saw it, whether or not the rest of the arm was: in the frame's pixels, how well seen,
    // and how far an arm reaches there (the shoulders' width or the upper arm's length, the longer), for which hand is
    // which where no arm's wrist is at a hand
    struct ElbowSeen {
        glm::vec2 pixel;
        float visibility { 0.0f };
        float reach { 0.0f };
        quint64 frame { 0 };
        bool seen { false };
    };
    std::array<ElbowSeen, 2> _elbows;
    // the hands followed on the last hand frame, by the tracker's number: the side each was shown as, whether the body
    // model said it, and the frames in a row the body model has said the other side since
    struct TrackSide {
        int track;
        int side;
        bool byBody;
        int against;
    };
    std::vector<TrackSide> _trackSides;
    std::array<int, 2> _handFrames { { 0, 0 } };     // since the last log line: frames each hand was seen on,
    std::array<int, 2> _armFrames { { 0, 0 } };      // and of those, the ones its arm placed it, or helped to,
    std::array<int, 2> _elbowOutFrames { { 0, 0 } };  // and the ones its arm ended at but the face placed (elbow out)
    std::array<int, 2> _nearFaceFrames { { 0, 0 } };  // and the ones near the face, which the face placed, or helped to
    std::array<int, 3> _bodySides { { 0, 0, 0 } };   // and hands the body model said were the other hand, the same,
                                                     // or couldn't say (both arms end near it)
    int _elbowSides { 0 };  // and hands whose side the elbows said, no arm's wrist at them
    std::array<int, 2> _armsElsewhere { { 0, 0 } };  // and hands their side's arm, well seen, ended far from: given the
                                                     // other side, or left out (ARM_ELSEWHERE)
    std::array<int, 2> _overFaceFrames { { 0, 0 } };  // and hands seen over the face or neck, read as farther, brought
                                                      // in front of them (OVER_FACE_*)
    QElapsedTimer _sinceArmsLogged;
    glm::vec2 _faceCenter;   // the last face seen: the point between the eyes, and its width, in the frame's pixels
    float _faceWidth { 0.0f };
    glm::vec2 _faceUp { 0.0f, -1.0f };  // and which way its top is in the frame (its tilt; the frame's y is down)

    // the main thread's, while hands are on: the chest's lean, the shoulder line's tilt (degrees, as the camera sees
    // it) from the person's resting posture, eased toward the tracker's latest; the avatar's chest turns by it
    bool _chestShown { false };
    float _chestTarget { 0.0f };  // the tracker's, filtered
    float _chestSpeed { 0.0f };   // the One Euro filter's
    float _chest { 0.0f };        // eased toward that at the display's rate
    float _chestIn { 0.0f };      // 0 upright, 1 leaning as seen
    float _chestSent { 0.0f };    // as the avatar has it: changed only once it's moved more than a little
    float _sinceChest { 0.0f };   // since the shoulders were last seen
    float _sinceChestFrame { 0.0f };  // since the shoulders were last measured, for the filter
    float _chestRest { 0.0f };    // the first frames' average: that posture counts as upright
    int _chestRestFrames { 0 };
};
