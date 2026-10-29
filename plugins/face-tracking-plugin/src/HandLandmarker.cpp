//
//  HandLandmarker.cpp
//  plugins/face-tracking-plugin/src
//
//  The steps and constants are MediaPipe's hand landmarker graph's (mediapipe/tasks/cc/vision/hand_landmarker and
//  hand_detector, Apache-2.0): the palm detector's anchors and decoding, the crop from a palm (turned so the wrist is
//  below the middle finger, 2.6 times the palm, moved half a palm toward the fingers) and from the landmarks
//  (HandLandmarksToRectCalculator on the wrist and the fingers' lower joints, twice their size), and a new palm's
//  crop dropped when it overlaps a hand already followed (HandAssociationCalculator). Checked against MediaPipe's own
//  output on photos (team/avatars/test-kit/hand-check in the Darkride team's notes).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "HandLandmarker.h"

#include <algorithm>
#include <cmath>

#include "TaskBundle.h"

namespace {

const float PI = 3.14159265358979f;

// the palm detector: 192 x 192, values 0 to 1, 2016 anchors, each a box and seven points (the wrist first, the middle
// finger's base third)
const int DETECTOR_SIZE = 192;
const int NUM_ANCHORS = 2016;
const int DETECTOR_COORDINATES = 18;
const float DETECTOR_MIN_SCORE = 0.5f;
const float DETECTOR_MIN_OVERLAP = 0.3f;  // boxes overlapping the best by more are averaged into it
const int PALM_WRIST_POINT = 0;
const int PALM_MIDDLE_FINGER_POINT = 2;
const float PALM_SCALE = 2.6f;
const float PALM_SHIFT = -0.5f;  // of the palm's height, toward the fingers

// the landmarks: 224 x 224, values 0 to 1
const int LANDMARKER_SIZE = 224;
const float MIN_HAND_PRESENCE = 0.5f;
const float DEPTH_SCALE = 0.4f;  // MediaPipe's normalize_z for this model
const float HAND_SCALE = 2.0f;
const float HAND_SHIFT = -0.1f;
const float MIN_SAME_HAND = 0.5f;  // crops overlapping by more (intersection over union) hold the same hand

// MediaPipe looks for palms on every frame while fewer than two hands are followed. Most of the time no hand is in
// view, so here every few frames: about 10 times a second with no hand, 3 with one.
const int SEARCH_EVERY_NO_HAND = 3;
const int SEARCH_EVERY_ONE_HAND = 10;

// the points the crop from the landmarks is taken around, steadier than the fingertips: the wrist, the thumb's lower
// joints and each finger's two lower joints
const int STEADY_LANDMARKS[] = {
    HandLandmarker::WRIST, HandLandmarker::THUMB_CMC, HandLandmarker::THUMB_MCP, HandLandmarker::THUMB_IP,
    HandLandmarker::INDEX_FINGER_MCP, HandLandmarker::INDEX_FINGER_PIP,
    HandLandmarker::MIDDLE_FINGER_MCP, HandLandmarker::MIDDLE_FINGER_PIP,
    HandLandmarker::RING_FINGER_MCP, HandLandmarker::RING_FINGER_PIP,
    HandLandmarker::PINKY_MCP, HandLandmarker::PINKY_PIP,
};

// MediaPipe's RectTransformationCalculator, in pixels: moved along the turned box by shift of its height, then square
// on its longer side and scaled
CropSquare transformed(glm::vec2 center, float width, float height, float rotation, float shift, float scale) {
    CropSquare square;
    square.center = center + glm::vec2(-height * shift * std::sin(rotation), height * shift * std::cos(rotation));
    square.size = std::max(width, height) * scale;
    square.rotation = rotation;
    return square;
}

// the turn that puts the wrist below the given point
float uprightRotation(glm::vec2 wrist, glm::vec2 point) {
    return normalizeRadians(0.5f * PI - std::atan2(-(point.y - wrist.y), point.x - wrist.x));
}

// intersection over union of two crops, unturned, as MediaPipe compares them
float overlap(const CropSquare& a, const CropSquare& b) {
    const glm::vec2 low = glm::max(a.center - 0.5f * a.size, b.center - 0.5f * b.size);
    const glm::vec2 high = glm::min(a.center + 0.5f * a.size, b.center + 0.5f * b.size);
    const glm::vec2 sides = glm::max(high - low, glm::vec2(0.0f));
    const float both = sides.x * sides.y;
    const float either = a.size * a.size + b.size * b.size - both;
    return either > 0.0f ? both / either : 0.0f;
}

bool overlapsAny(const CropSquare& square, const std::vector<CropSquare>& squares) {
    return std::any_of(squares.begin(), squares.end(),
                       [&](const CropSquare& other) { return overlap(square, other) > MIN_SAME_HAND; });
}

}  // namespace

bool HandLandmarker::load(const QByteArray& task, int threads, QString& error) {
    TaskBundle bundle;
    if (!bundle.open(task)) {
        error = "the hand model is damaged: " + bundle.error();
        return false;
    }
    if (!_detector.load(bundle.file("hand_detector.tflite"), threads, error) ||
        !_landmarker.load(bundle.file("hand_landmarks_detector.tflite"), threads, error)) {
        return false;
    }
    // the models are the ones this code was written for: their inputs' and outputs' sizes
    if (_detector.inputFloats(0) != DETECTOR_SIZE * DETECTOR_SIZE * 3 ||
        _detector.outputFloats(0) != NUM_ANCHORS * DETECTOR_COORDINATES || _detector.outputFloats(1) != NUM_ANCHORS ||
        _landmarker.inputFloats(0) != LANDMARKER_SIZE * LANDMARKER_SIZE * 3 ||
        _landmarker.outputFloats(0) != NUM_LANDMARKS * 3 || _landmarker.outputFloats(1) != 1 ||
        _landmarker.outputFloats(2) != 1 || _landmarker.outputFloats(3) != NUM_LANDMARKS * 3) {
        error = "the hand model isn't the expected version";
        return false;
    }
    // the full palm detector's: 24 x 24 cells of 2, then 12 x 12 cells of 6
    _anchors = ssdAnchors(DETECTOR_SIZE, { 8, 16, 16, 16 }, 2);
    reset();
    return true;
}

void HandLandmarker::reset() {
    _followed.clear();
    _framesToSearch = 0;
}

std::vector<CropSquare> HandLandmarker::palms(const QImage& frame) {
    // the whole frame, letterboxed into the detector's square
    const glm::vec2 frameCenter(frame.width() * 0.5f, frame.height() * 0.5f);
    const float frameSize = (float)std::max(frame.width(), frame.height());
    _input.resize(DETECTOR_SIZE * DETECTOR_SIZE * 3);
    sampleSquare(frame, { frameCenter, frameSize, 0.0f }, DETECTOR_SIZE, DETECTOR_SIZE, 0.0f, 1.0f, _input.data());
    std::vector<CropSquare> squares;
    if (!_detector.run(_input)) {
        return squares;
    }
    auto toFrame = [&](float x, float y) {
        return frameCenter + (glm::vec2(x, y) - 0.5f) * frameSize;
    };
    for (const Detection& palm : decodeDetections(_detector.output(0), _detector.output(1), _anchors, DETECTOR_COORDINATES,
                                                  DETECTOR_SIZE, DETECTOR_MIN_SCORE, DETECTOR_MIN_OVERLAP, MAX_HANDS)) {
        const std::vector<float>& values = palm.values;
        const glm::vec2 wrist = toFrame(values[4 + 2 * PALM_WRIST_POINT], values[5 + 2 * PALM_WRIST_POINT]);
        const glm::vec2 middle = toFrame(values[4 + 2 * PALM_MIDDLE_FINGER_POINT], values[5 + 2 * PALM_MIDDLE_FINGER_POINT]);
        squares.push_back(transformed(toFrame(values[0], values[1]), values[2] * frameSize, values[3] * frameSize,
                                      uprightRotation(wrist, middle), PALM_SHIFT, PALM_SCALE));
    }
    return squares;
}

bool HandLandmarker::landmarks(const QImage& frame, const CropSquare& square, Hand& hand) {
    _input.resize(LANDMARKER_SIZE * LANDMARKER_SIZE * 3);
    sampleSquare(frame, square, LANDMARKER_SIZE, LANDMARKER_SIZE, 0.0f, 1.0f, _input.data());
    if (!_landmarker.run(_input)) {
        return false;
    }
    // this model gives its presence and handedness as probabilities already; handedness is the right hand's
    hand.presence = *_landmarker.output(1);
    if (hand.presence < MIN_HAND_PRESENCE) {
        return false;
    }
    const float rightness = *_landmarker.output(2);
    hand.right = rightness > 0.5f;
    hand.handednessScore = hand.right ? rightness : 1.0f - rightness;

    // from the crop's pixels to the frame's; the world points turned back by the crop's turn
    const float* points = _landmarker.output(0);
    const float* world = _landmarker.output(3);
    const float c = std::cos(square.rotation);
    const float s = std::sin(square.rotation);
    for (int i = 0; i < NUM_LANDMARKS; i++) {
        const float x = points[3 * i] / LANDMARKER_SIZE - 0.5f;
        const float y = points[3 * i + 1] / LANDMARKER_SIZE - 0.5f;
        const float z = points[3 * i + 2] / LANDMARKER_SIZE / DEPTH_SCALE;
        hand.landmarks[i] = glm::vec3(square.center.x + (c * x - s * y) * square.size,
                                      square.center.y + (s * x + c * y) * square.size, z * square.size);
        // the model's x right, y down, z away; ours y up, z toward the camera
        const float wx = world[3 * i];
        const float wy = world[3 * i + 1];
        hand.world[i] = glm::vec3(c * wx - s * wy, -(s * wx + c * wy), -world[3 * i + 2]);
    }
    return true;
}

CropSquare HandLandmarker::squareAroundLandmarks(const Hand& hand) const {
    auto at = [&](int landmark) { return glm::vec2(hand.landmarks[landmark]); };
    // turned so the wrist is below the palm's middle: halfway from the index and ring fingers' bases' middle to the
    // middle finger's base
    const glm::vec2 palm = 0.5f * (0.5f * (at(INDEX_FINGER_MCP) + at(RING_FINGER_MCP)) + at(MIDDLE_FINGER_MCP));
    const float rotation = uprightRotation(at(WRIST), palm);

    // the steady points' box, turned with the hand, about the middle of their unturned box
    glm::vec2 low = at(WRIST);
    glm::vec2 high = low;
    for (int landmark : STEADY_LANDMARKS) {
        low = glm::min(low, at(landmark));
        high = glm::max(high, at(landmark));
    }
    const glm::vec2 middle = 0.5f * (low + high);
    const float c = std::cos(rotation);
    const float s = std::sin(rotation);
    glm::vec2 turnedLow(INFINITY);
    glm::vec2 turnedHigh(-INFINITY);
    for (int landmark : STEADY_LANDMARKS) {
        const glm::vec2 d = at(landmark) - middle;
        const glm::vec2 turned(c * d.x + s * d.y, -s * d.x + c * d.y);
        turnedLow = glm::min(turnedLow, turned);
        turnedHigh = glm::max(turnedHigh, turned);
    }
    const glm::vec2 turnedCenter = 0.5f * (turnedLow + turnedHigh);
    const glm::vec2 center = middle + glm::vec2(c * turnedCenter.x - s * turnedCenter.y, s * turnedCenter.x + c * turnedCenter.y);
    const glm::vec2 sides = turnedHigh - turnedLow;
    return transformed(center, sides.x, sides.y, rotation, HAND_SHIFT, HAND_SCALE);
}

HandLandmarker::Result HandLandmarker::process(const QImage& image) {
    Result result;
    if (!_landmarker.isLoaded() || image.isNull()) {
        return result;
    }
    const QImage frame = image.format() == QImage::Format_RGB32 || image.format() == QImage::Format_ARGB32
                             ? image
                             : image.convertToFormat(QImage::Format_RGB32);

    // the hands followed from the last frame, then any new palm that isn't one of them
    std::vector<CropSquare> squares = _followed;
    const size_t numFollowed = _followed.size();
    if ((int)squares.size() < MAX_HANDS && --_framesToSearch <= 0) {
        _framesToSearch = squares.empty() ? SEARCH_EVERY_NO_HAND : SEARCH_EVERY_ONE_HAND;
        for (const CropSquare& palm : palms(frame)) {
            if ((int)squares.size() < MAX_HANDS && !overlapsAny(palm, squares)) {
                squares.push_back(palm);
            }
        }
    }

    // each crop's hand, and its crop for the next frame; two crops that have closed on one hand keep the first
    _followed.clear();
    for (size_t i = 0; i < squares.size(); i++) {
        Hand hand;
        if (!landmarks(frame, squares[i], hand)) {
            if (i < numFollowed) {
                _framesToSearch = 0;  // a hand lost may still be in view: looked for again on the next frame
            }
            continue;
        }
        const CropSquare next = squareAroundLandmarks(hand);
        if (overlapsAny(next, _followed)) {
            continue;
        }
        _followed.push_back(next);
        result.hands.push_back(hand);
    }
    return result;
}
