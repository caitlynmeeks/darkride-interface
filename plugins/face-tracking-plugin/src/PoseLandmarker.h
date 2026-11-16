//
//  PoseLandmarker.h
//  plugins/face-tracking-plugin/src
//
//  MediaPipe's pose landmarker (pose_landmarker_lite.task: a pose detector and 33 body landmarks) on TensorFlow Lite,
//  for one person: the shoulders, for the avatar's chest. The detector finds the body; after that each frame's crop
//  comes from the last frame's landmarks (the model's two extra points, the hips' middle and a point on the circle
//  around the body), as MediaPipe follows a body, until it is lost. At a desk the hips are below the camera's view; the
//  model still places them, and its shoulders are what is used.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <array>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtGui/QImage>

#include <glm/glm.hpp>

#include "LandmarkerCommon.h"

class PoseLandmarker {
public:
    static const int NUM_LANDMARKS = 33;

    // the landmarks in the model's order (MediaPipe's names), the person's own left and right
    enum Landmark {
        NOSE,
        LEFT_EYE_INNER, LEFT_EYE, LEFT_EYE_OUTER, RIGHT_EYE_INNER, RIGHT_EYE, RIGHT_EYE_OUTER,
        LEFT_EAR, RIGHT_EAR, MOUTH_LEFT, MOUTH_RIGHT,
        LEFT_SHOULDER, RIGHT_SHOULDER, LEFT_ELBOW, RIGHT_ELBOW, LEFT_WRIST, RIGHT_WRIST,
        LEFT_PINKY, RIGHT_PINKY, LEFT_INDEX, RIGHT_INDEX, LEFT_THUMB, RIGHT_THUMB,
        LEFT_HIP, RIGHT_HIP, LEFT_KNEE, RIGHT_KNEE, LEFT_ANKLE, RIGHT_ANKLE,
        LEFT_HEEL, RIGHT_HEEL, LEFT_FOOT_INDEX, RIGHT_FOOT_INDEX,
    };

    struct Result {
        bool found { false };     // a body is followed on this frame
        bool searched { false };  // the detector looked for one on this frame
        float presence { 0.0f };  // how sure the model is that the crop holds a body, 0 to 1
        // the frame's pixels, as the camera sees it (not mirrored); z in pixels too, smaller is nearer the camera
        std::array<glm::vec3, NUM_LANDMARKS> landmarks;
        std::array<float, NUM_LANDMARKS> visibility;  // how likely each point is in the frame and not hidden, 0 to 1
        // the body's own shape in metres, from between the hips: x toward the picture's right, y down, z away from
        // the camera, as the camera sees it (not mirrored). The model's guess of depth, not the camera's: the same
        // whatever the camera's field of view
        std::array<glm::vec3, NUM_LANDMARKS> world;
    };

    PoseLandmarker() = default;
    PoseLandmarker(const PoseLandmarker&) = delete;
    PoseLandmarker& operator=(const PoseLandmarker&) = delete;

    // false, with error saying why, unless the bundle's two models load
    bool load(const QByteArray& task, int threads, QString& error);

    // one camera frame (any QImage format; RGB32 needs no conversion), as the camera sees it: not mirrored
    Result process(const QImage& frame);

    // forget the body: the next frame looks for it again
    void reset();

    // the shoulder line's tilt in degrees, counter-clockwise as the camera sees it (the person's left shoulder, on the
    // picture's right, higher: more), as the face's roll is read; false unless the body is found and both shoulders are
    // likely in view
    static bool shoulderRoll(const Result& result, float& degrees);

private:
    bool detect(const QImage& frame, CropSquare& crop);
    bool landmarks(const QImage& frame, const CropSquare& crop, Result& result, CropSquare& next);

    TfliteRunner _detector;
    TfliteRunner _landmarker;
    std::vector<glm::vec4> _anchors;  // the pose detector's: x and y of each anchor's center, then its width and height

    bool _following { false };
    CropSquare _crop;          // where the body is looked at on the next frame
    int _framesToSearch { 0 };  // until the detector looks again, while no body is followed
    std::vector<float> _input;
    std::vector<float> _fine;  // a crop sampled twice as finely, averaged into _input
};
