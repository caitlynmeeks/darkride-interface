//
//  HandLandmarker.h
//  plugins/face-tracking-plugin/src
//
//  MediaPipe's hand landmarker (hand_landmarker.task: a palm detector and 21 hand landmarks) on TensorFlow Lite, for up
//  to two hands. The palm detector finds a hand; after that each frame's landmarks place the next frame's crop, moved
//  on by the hand's speed so a waving hand stays in it, until the hand is lost. A followed hand needs less certainty to
//  be kept than a new one to be found, and one missed for a frame or two is looked for again in a wider crop before it
//  counts as lost. Which hand it is (left or right) is voted on over every frame it's followed, so an unsure frame
//  (a fist, a blur) doesn't swap it. While fewer than two hands are followed, the palm detector looks for more every
//  few frames.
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
        int track { 0 };  // the same number for as long as the hand is followed
        float presence { 0.0f };  // how sure the model is that the crop holds a hand, 0 to 1
        // the frame's pixels; z in pixels too, from the wrist's depth, smaller is nearer the camera
        std::array<glm::vec3, NUM_LANDMARKS> landmarks;
        // metres, about the hand's middle, in the camera's frame: x right, y up, z toward the camera
        std::array<glm::vec3, NUM_LANDMARKS> world;
    };

    struct Result {
        std::vector<Hand> hands;  // none, one or two; those followed from the last frame first
        int found { 0 };          // hands newly followed on this frame
        int lost { 0 };           // hands no longer followed after this frame
        bool skipped { false };   // the model skipped this frame: the hands are the last frame's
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

    // in Low Power Mode, every other frame is skipped while the hands move slowly too, not only while they hold still
    void setLowPower(bool on) { _lowPower = on; }

    // a hand is likely coming into view (the body model sees a wrist no followed hand is on): the palm detector looks on
    // the next frame instead of in up to a third of a second, unless it looked in the last few frames; true if it will
    bool searchSoon();

private:
    // a hand followed from frame to frame
    struct Track {
        int number { 0 };
        CropSquare crop;       // around its landmarks on the last frame it was found
        glm::vec2 velocity;    // its crop's middle, pixels a frame, smoothed
        float rightVotes { 0.0f };  // the log-odds that it's a right hand, summed over its frames, held within a bound
        int misses { 0 };      // frames in a row it hasn't been found
        int framesSince { 0 };  // camera frames since it was found, skipped ones included
        std::array<glm::vec2, NUM_LANDMARKS> landmarks;  // where it was found
        int stillRuns { 0 };   // times in a row it was found barely moved
        int slowRuns { 0 };    // times in a row it was found moving slowly
    };

    std::vector<CropSquare> palms(const QImage& frame);
    // false unless the crop holds a hand at least that sure; rightness is the model's probability of a right hand
    bool landmarks(const QImage& frame, const CropSquare& square, float minPresence, Hand& hand, float& rightness);
    CropSquare squareAroundLandmarks(const Hand& hand) const;

    TfliteRunner _detector;
    TfliteRunner _landmarker;
    std::vector<glm::vec4> _anchors;  // the palm detector's: x and y of each anchor's center, then its width and height

    std::vector<Track> _tracks;
    int _nextTrack { 1 };
    int _framesToSearch { 0 };          // until the palm detector looks again
    int _framesSinceSearch { 0 };       // since it last looked
    std::vector<float> _input;
    std::vector<Hand> _lastHands;       // given again on a skipped frame
    bool _skippedLast { false };
    bool _lowPower { false };
};
