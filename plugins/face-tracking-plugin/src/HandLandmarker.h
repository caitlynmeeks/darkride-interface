//
//  HandLandmarker.h
//  plugins/face-tracking-plugin/src
//
//  MediaPipe's hand landmarker (hand_landmarker.task: a palm detector and 21 hand landmarks) on TensorFlow Lite, for up
//  to two hands. The palm detector finds a hand; after that each frame's landmarks place the next frame's crop, until
//  the hand is lost. While fewer than two hands are followed, the palm detector looks for more every few frames.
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

class HandLandmarker {
public:
    static const int NUM_LANDMARKS = 21;
    static const int MAX_HANDS = 2;

    // the landmarks in the model's order (MediaPipe's names): the wrist, then each finger from its base to its tip
    enum Landmark {
        WRIST,
        THUMB_CMC, THUMB_MCP, THUMB_IP, THUMB_TIP,
        INDEX_FINGER_MCP, INDEX_FINGER_PIP, INDEX_FINGER_DIP, INDEX_FINGER_TIP,
        MIDDLE_FINGER_MCP, MIDDLE_FINGER_PIP, MIDDLE_FINGER_DIP, MIDDLE_FINGER_TIP,
        RING_FINGER_MCP, RING_FINGER_PIP, RING_FINGER_DIP, RING_FINGER_TIP,
        PINKY_MCP, PINKY_PIP, PINKY_DIP, PINKY_TIP,
    };

    struct Hand {
        // the person's right hand (the model says which; the frame as the camera sees it, not mirrored), and how sure it
        // is of that, 0.5 to 1
        bool right { false };
        float handednessScore { 0.0f };
        float presence { 0.0f };  // how sure the model is that the crop holds a hand, 0 to 1
        // the frame's pixels; z in pixels too, from the wrist's depth, smaller is nearer the camera
        std::array<glm::vec3, NUM_LANDMARKS> landmarks;
        // metres, about the hand's middle, in the camera's frame: x right, y up, z toward the camera
        std::array<glm::vec3, NUM_LANDMARKS> world;
    };

    struct Result {
        std::vector<Hand> hands;  // none, one or two; those followed from the last frame first
    };

    HandLandmarker() = default;
    HandLandmarker(const HandLandmarker&) = delete;
    HandLandmarker& operator=(const HandLandmarker&) = delete;

    // false, with error saying why, unless the bundle's two models load
    bool load(const QByteArray& task, int threads, QString& error);

    // one camera frame (any QImage format; RGB32 needs no conversion), as the camera sees it: not mirrored
    Result process(const QImage& frame);

    // forget the hands: the next frame looks for them again
    void reset();

private:
    std::vector<CropSquare> palms(const QImage& frame);
    bool landmarks(const QImage& frame, const CropSquare& square, Hand& hand);
    CropSquare squareAroundLandmarks(const Hand& hand) const;

    TfliteRunner _detector;
    TfliteRunner _landmarker;
    std::vector<glm::vec4> _anchors;  // the palm detector's: x and y of each anchor's center, then its width and height

    std::vector<CropSquare> _followed;  // the next frame's crops, from this frame's hands
    int _framesToSearch { 0 };          // until the palm detector looks again
    std::vector<float> _input;
};
