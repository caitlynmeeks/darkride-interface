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
// MediaPipe's two bars (min_hand_presence_confidence and min_tracking_confidence): a new hand must be this sure, a
// followed one only this sure to be kept
const float MIN_HAND_PRESENCE = 0.5f;
const float MIN_KEPT_PRESENCE = 0.35f;
// a followed hand not found is looked for again this many frames, its crop moved on and widened each time
const int MAX_MISSES = 2;
const float MISSED_CROP_GROWTH = 0.25f;
const float VELOCITY_SMOOTHING = 0.5f;  // of the newest frame's movement
// a frame's vote on which hand it is, the log-odds of the model's probability, each bounded, and the sum bounded so a
// hand followed a long time can still be corrected
const float MAX_VOTE = 3.0f;
const float MAX_VOTES = 8.0f;
const float DEPTH_SCALE = 0.4f;  // MediaPipe's normalize_z for this model
const float HAND_SCALE = 2.0f;
const float HAND_SHIFT = -0.1f;
const float MIN_SAME_HAND = 0.5f;  // crops overlapping by more (intersection over union) hold the same hand

// The hand model is most of tracking's cost (about 4 W of CPU for two hands on a Mac Studio, performance 10-30), and
// a hand held still costs as much as one waving. Once every followed hand has been found barely moved this many times
// in a row, the model skips every other frame; a hand found moving is measured every frame again from the next. Barely
// moved: no landmark more than this share of its crop a frame, about 10 cm/s at arm's length on a 640 x 480 camera,
// slow enough for the plugin's smoothing (1.5-2 Hz at such speeds) to hide 15 measurements a second instead of 30.
const int STILL_RUNS = 10;
const float STILL_MOTION = 0.02f;
// In Low Power Mode it skips every other frame while each hand has moved slower than this for a few times in a row: a
// fast wave measured every other frame is lost and found again several times a second (the palm detector's cost too),
// and is measured every frame. A few, as a wave is slow for about four frames as it turns
const float LOW_POWER_MAX_MOTION = 0.1f;
const int LOW_POWER_SLOW_RUNS = 5;

// MediaPipe looks for palms on every frame while fewer than two hands are followed. Most of the time no hand is in
// view, so here every few frames: about 10 times a second with no hand, 3 with one.
const int SEARCH_EVERY_NO_HAND = 3;
const int SEARCH_EVERY_ONE_HAND = 10;
// a hint (searchSoon) brings a look forward to the next frame, but no closer than this to the last: a wrist in view whose
// palm the detector can't find (cut by the frame's edge, a fist on the desk) costs at most 6 looks a second
const int SEARCH_HINT_GAP = 5;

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
    _tracks.clear();
    _framesToSearch = 0;
    _lastHands.clear();
    _skippedLast = false;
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

bool HandLandmarker::landmarks(const QImage& frame, const CropSquare& square, float minPresence, Hand& hand,
                               float& rightness) {
    _input.resize(LANDMARKER_SIZE * LANDMARKER_SIZE * 3);
    sampleSquare(frame, square, LANDMARKER_SIZE, LANDMARKER_SIZE, 0.0f, 1.0f, _input.data());
    if (!_landmarker.run(_input)) {
        return false;
    }
    // this model gives its presence and handedness as probabilities already; handedness is the right hand's
    hand.presence = *_landmarker.output(1);
    if (hand.presence < minPresence) {
        return false;
    }
    rightness = *_landmarker.output(2);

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
    _framesSinceSearch++;
    const QImage frame = image.format() == QImage::Format_RGB32 || image.format() == QImage::Format_ARGB32
                             ? image
                             : image.convertToFormat(QImage::Format_RGB32);

    // every other frame skipped while the hands hold still (in Low Power Mode, while they move slowly), as long as none
    // is missed and the palm detector isn't due to look for a second hand
    for (Track& track : _tracks) {
        track.framesSince++;
    }
    const bool noneMissed = std::all_of(_tracks.begin(), _tracks.end(), [](const Track& track) {
        return track.misses == 0;
    });
    const bool still = std::all_of(_tracks.begin(), _tracks.end(), [](const Track& track) {
        return track.stillRuns >= STILL_RUNS;
    });
    const bool slow = std::all_of(_tracks.begin(), _tracks.end(), [](const Track& track) {
        return track.slowRuns >= LOW_POWER_SLOW_RUNS;
    });
    const bool searchDue = (int)_tracks.size() < MAX_HANDS && _framesToSearch <= 1;
    if (!_tracks.empty() && noneMissed && !_skippedLast && (still || (_lowPower && slow)) && !searchDue) {
        _skippedLast = true;
        if ((int)_tracks.size() < MAX_HANDS) {
            _framesToSearch--;
        }
        result.hands = _lastHands;
        result.skipped = true;
        return result;
    }
    _skippedLast = false;

    // each followed hand looked for where it's heading (wider for one missed), then any new palm that isn't one of
    // them; a palm where a missed hand was looked for is that hand, found again
    std::vector<CropSquare> squares;
    std::vector<int> owners;  // the track each crop is for, or -1 for a new palm
    bool anyMissed = false;
    for (size_t t = 0; t < _tracks.size(); t++) {
        CropSquare square = _tracks[t].crop;
        square.center += _tracks[t].velocity * (float)_tracks[t].framesSince;
        square.size *= 1.0f + MISSED_CROP_GROWTH * _tracks[t].misses;
        squares.push_back(square);
        owners.push_back((int)t);
        anyMissed = anyMissed || _tracks[t].misses > 0;
    }
    if (((int)_tracks.size() < MAX_HANDS || anyMissed) && --_framesToSearch <= 0) {
        _framesToSearch = _tracks.empty() ? SEARCH_EVERY_NO_HAND : SEARCH_EVERY_ONE_HAND;
        _framesSinceSearch = 0;
        for (const CropSquare& palm : palms(frame)) {
            // a palm on a hand still followed is that hand's, however near a missed one it is (crossed hands)
            bool placed = false;
            for (size_t i = 0; i < squares.size() && !placed; i++) {
                placed = owners[i] >= 0 && _tracks[owners[i]].misses == 0 && overlap(palm, squares[i]) > MIN_SAME_HAND;
            }
            for (size_t i = 0; i < squares.size() && !placed; i++) {
                const int owner = owners[i];
                if (owner >= 0 && _tracks[owner].misses > 0 &&
                    glm::distance(palm.center, squares[i].center) < 0.5f * squares[i].size) {
                    squares[i] = palm;
                    placed = true;
                }
            }
            if (!placed && (int)squares.size() < MAX_HANDS && !overlapsAny(palm, squares)) {
                squares.push_back(palm);
                owners.push_back(-1);
            }
        }
    }

    // each crop's hand; two crops that have closed on one hand keep the first
    std::vector<Track> tracks;
    std::vector<CropSquare> taken;
    for (size_t i = 0; i < squares.size(); i++) {
        const int owner = owners[i];
        Hand hand;
        float rightness = 0.5f;
        if (!landmarks(frame, squares[i], owner >= 0 ? MIN_KEPT_PRESENCE : MIN_HAND_PRESENCE, hand, rightness)) {
            if (owner >= 0) {
                Track track = _tracks[owner];
                if (++track.misses <= MAX_MISSES) {
                    tracks.push_back(track);
                } else {
                    result.lost++;
                }
                _framesToSearch = 0;  // a hand missed may still be in view: the palm detector looks on the next frame
            }
            continue;
        }
        const CropSquare next = squareAroundLandmarks(hand);
        if (overlapsAny(next, taken)) {
            if (owner >= 0) {
                result.lost++;
            }
            continue;
        }
        Track track;
        if (owner >= 0) {
            track = _tracks[owner];
            const float frames = (float)std::max(track.framesSince, 1);
            const glm::vec2 moved = (next.center - track.crop.center) / frames;
            track.velocity += VELOCITY_SMOOTHING * (moved - track.velocity);
            float motion = 0.0f;
            for (int i = 0; i < NUM_LANDMARKS; i++) {
                motion = std::max(motion, glm::distance(glm::vec2(hand.landmarks[i]), track.landmarks[i]));
            }
            motion /= track.crop.size * frames;
            track.stillRuns = motion < STILL_MOTION ? track.stillRuns + 1 : 0;
            track.slowRuns = motion < LOW_POWER_MAX_MOTION ? track.slowRuns + 1 : 0;
        } else {
            track.number = _nextTrack++;
            result.found++;
        }
        track.crop = next;
        track.misses = 0;
        track.framesSince = 0;
        for (int i = 0; i < NUM_LANDMARKS; i++) {
            track.landmarks[i] = glm::vec2(hand.landmarks[i]);
        }
        const float sure = glm::clamp(rightness, 0.01f, 0.99f);
        const float vote = glm::clamp(std::log(sure / (1.0f - sure)), -MAX_VOTE, MAX_VOTE);
        track.rightVotes = glm::clamp(track.rightVotes + vote, -MAX_VOTES, MAX_VOTES);
        hand.right = track.rightVotes > 0.0f;
        hand.handednessScore = 1.0f / (1.0f + std::exp(-std::abs(track.rightVotes)));
        hand.track = track.number;
        tracks.push_back(track);
        taken.push_back(next);
        result.hands.push_back(hand);
    }
    _tracks = std::move(tracks);
    _lastHands = result.hands;
    return result;
}

bool HandLandmarker::searchSoon() {
    if ((int)_tracks.size() < MAX_HANDS && _framesSinceSearch >= SEARCH_HINT_GAP && _framesToSearch > 1) {
        _framesToSearch = 1;
        return true;
    }
    return false;
}
