//
//  PoseLandmarker.cpp
//  plugins/face-tracking-plugin/src
//
//  The steps and constants are MediaPipe's pose landmarker graph's (mediapipe/tasks/cc/vision/pose_landmarker and
//  pose_detector, Apache-2.0): the pose detector on the letterboxed frame (values -1 to 1, its SSD anchors and weighted
//  non-maximum suppression); the crop from two points, the hips' middle and a point on the circle around the body
//  (AlignmentPointsRectsCalculator: centred on the first, twice their distance across, turned so the second is above
//  the first, then RectTransformationCalculator's 1.25), from the detector's first two keypoints or the landmark
//  model's points 33 and 34; the landmark crop's outside filled with the frame's edge pixels; and the landmarks refined
//  from the model's heatmap (RefineLandmarksFromHeatmapCalculator). Checked against MediaPipe's own output on photos
//  (team/avatars/test-kit/pose-check in the Darkride team's notes).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PoseLandmarker.h"

#include <algorithm>
#include <cmath>

#include "TaskBundle.h"

namespace {

const float PI = 3.14159265358979f;

// the pose detector: 224 x 224, values -1 to 1, 2254 anchors, each a box and four points (the hips' middle, a point on
// the circle around the body, then the same two for the upper body)
const int DETECTOR_SIZE = 224;
const int NUM_ANCHORS = 2254;
const int DETECTOR_COORDINATES = 12;
const float DETECTOR_MIN_SCORE = 0.5f;
const float DETECTOR_MIN_OVERLAP = 0.3f;  // boxes overlapping the best by more are averaged into it
const int BODY_MIDDLE_POINT = 0;
const int BODY_CIRCLE_POINT = 1;
const float CROP_SCALE = 1.25f;

// the landmarks: 256 x 256, values 0 to 1; 39 points of five values (x, y, z, visibility and presence, the last two
// before a sigmoid), the 33 landmarks then the crop's two points and four unused
const int LANDMARKER_SIZE = 256;
const int MODEL_POINTS = 39;
const int POINT_VALUES = 5;
const int CROP_MIDDLE_POINT = 33;
const int CROP_CIRCLE_POINT = 34;
const int WORLD_VALUES = MODEL_POINTS * 3;
const int HEATMAP_SIZE = 64;
const int HEATMAP_KERNEL = 7;
const float HEATMAP_MIN_CONFIDENCE = 0.5f;
// MediaPipe's bars (min_pose_presence_confidence and min_tracking_confidence)
const float MIN_POSE_PRESENCE = 0.5f;
const float MIN_KEPT_PRESENCE = 0.5f;
// At a desk the crop is several times the frame (it holds the whole body, most of it below the camera's view), so the
// shoulders span few of the model's pixels; sampled at the model's size such a crop skips most of the frame's pixels
// and the shoulders' angle wobbles 3-4 degrees on a still picture. A crop more than twice the model's size is sampled
// twice as finely each way and averaged, which halves that (test-kit/pose-check, 11-13).
const float FINE_SAMPLING_ABOVE = 2.0f * LANDMARKER_SIZE;
const float MIN_CROP = 32.0f;  // pixels: a crop smaller than this has lost the body

// MediaPipe's detector looks on every frame while no body is followed; here every few frames (the body is followed
// at the hands' half rate, so about 5 times a second)
const int SEARCH_EVERY = 3;

// MediaPipe's AlignmentPointsRectsCalculator (90 degrees) then RectTransformationCalculator (1.25, square on the
// longer side), in pixels
CropSquare cropAround(glm::vec2 middle, glm::vec2 circle) {
    CropSquare square;
    square.center = middle;
    square.size = 2.0f * glm::distance(middle, circle) * CROP_SCALE;
    square.rotation = normalizeRadians(0.5f * PI - std::atan2(-(circle.y - middle.y), circle.x - middle.x));
    return square;
}

}  // namespace

bool PoseLandmarker::load(const QByteArray& task, int threads, QString& error) {
    TaskBundle bundle;
    if (!bundle.open(task)) {
        error = "the body model is damaged: " + bundle.error();
        return false;
    }
    if (!_detector.load(bundle.file("pose_detector.tflite"), threads, error) ||
        !_landmarker.load(bundle.file("pose_landmarks_detector.tflite"), threads, error)) {
        return false;
    }
    // the models are the ones this code was written for: their inputs' and outputs' sizes
    if (_detector.inputFloats(0) != DETECTOR_SIZE * DETECTOR_SIZE * 3 ||
        _detector.outputFloats(0) != NUM_ANCHORS * DETECTOR_COORDINATES || _detector.outputFloats(1) != NUM_ANCHORS ||
        _landmarker.inputFloats(0) != LANDMARKER_SIZE * LANDMARKER_SIZE * 3 ||
        _landmarker.outputFloats(0) != MODEL_POINTS * POINT_VALUES || _landmarker.outputFloats(1) != 1 ||
        _landmarker.outputFloats(3) != HEATMAP_SIZE * HEATMAP_SIZE * MODEL_POINTS ||
        _landmarker.outputFloats(4) != WORLD_VALUES) {
        error = "the body model isn't the expected version";
        return false;
    }
    // the pose detector's: 28 x 28 cells of 2, 14 x 14 cells of 2, then 7 x 7 cells of 6
    _anchors = ssdAnchors(DETECTOR_SIZE, { 8, 16, 32, 32, 32 }, 2);
    if ((int)_anchors.size() != NUM_ANCHORS) {
        error = "the body model's anchors don't match it";
        return false;
    }
    return true;
}

void PoseLandmarker::reset() {
    _following = false;
    _framesToSearch = 0;
}

bool PoseLandmarker::shoulderRoll(const Result& result, float& degrees) {
    const float MIN_VISIBILITY = 0.5f;
    if (!result.found || result.visibility[LEFT_SHOULDER] < MIN_VISIBILITY ||
        result.visibility[RIGHT_SHOULDER] < MIN_VISIBILITY) {
        return false;
    }
    // the frame's pixels run down: the left shoulder higher is a smaller y
    const glm::vec3 left = result.landmarks[LEFT_SHOULDER];
    const glm::vec3 right = result.landmarks[RIGHT_SHOULDER];
    if (left.x <= right.x) {
        return false;  // turned away, or the two mixed up: no line to read
    }
    degrees = glm::degrees(std::atan2(right.y - left.y, left.x - right.x));
    return true;
}

PoseLandmarker::Result PoseLandmarker::process(const QImage& image) {
    const QImage frame = image.format() == QImage::Format_RGB32 || image.format() == QImage::Format_ARGB32
                             ? image
                             : image.convertToFormat(QImage::Format_RGB32);
    Result result;
    if (!_following) {
        if (_framesToSearch > 0) {
            _framesToSearch--;
            return result;
        }
        result.searched = true;
        _framesToSearch = SEARCH_EVERY - 1;
        if (!detect(frame, _crop)) {
            return result;
        }
    }
    CropSquare next;
    if (!landmarks(frame, _crop, result, next) || next.size < MIN_CROP) {
        // lost: the detector looks again on the next frame
        _following = false;
        _framesToSearch = 0;
        result.found = false;
        return result;
    }
    _following = true;
    _crop = next;
    result.found = true;
    return result;
}

bool PoseLandmarker::detect(const QImage& frame, CropSquare& crop) {
    // the whole frame, letterboxed into the detector's square
    const glm::vec2 frameCenter(frame.width() * 0.5f, frame.height() * 0.5f);
    const float frameSize = (float)std::max(frame.width(), frame.height());
    _input.resize(DETECTOR_SIZE * DETECTOR_SIZE * 3);
    sampleSquare(frame, { frameCenter, frameSize, 0.0f }, DETECTOR_SIZE, DETECTOR_SIZE, -1.0f, 1.0f, _input.data());
    if (!_detector.run(_input)) {
        return false;
    }
    const std::vector<Detection> bodies = decodeDetections(_detector.output(0), _detector.output(1), _anchors,
                                                           DETECTOR_COORDINATES, DETECTOR_SIZE, DETECTOR_MIN_SCORE,
                                                           DETECTOR_MIN_OVERLAP, 1);
    if (bodies.empty()) {
        return false;
    }
    const std::vector<float>& values = bodies.front().values;
    auto toFrame = [&](int point) {
        return frameCenter + (glm::vec2(values[4 + 2 * point], values[5 + 2 * point]) - 0.5f) * frameSize;
    };
    crop = cropAround(toFrame(BODY_MIDDLE_POINT), toFrame(BODY_CIRCLE_POINT));
    return crop.size >= MIN_CROP;
}

bool PoseLandmarker::landmarks(const QImage& frame, const CropSquare& crop, Result& result, CropSquare& next) {
    const int count = LANDMARKER_SIZE * LANDMARKER_SIZE * 3;
    _input.resize(count);
    if (crop.size > FINE_SAMPLING_ABOVE) {
        const int fine = 2 * LANDMARKER_SIZE;
        _fine.resize(fine * fine * 3);
        sampleSquare(frame, crop, fine, fine, 0.0f, 1.0f, _fine.data(), SampleBorder::Edge);
        for (int v = 0; v < LANDMARKER_SIZE; v++) {
            for (int u = 0; u < LANDMARKER_SIZE; u++) {
                const float* a = _fine.data() + 3 * ((2 * v) * fine + 2 * u);
                const float* b = a + 3 * fine;
                float* out = _input.data() + 3 * (v * LANDMARKER_SIZE + u);
                for (int c = 0; c < 3; c++) {
                    out[c] = 0.25f * (a[c] + a[c + 3] + b[c] + b[c + 3]);
                }
            }
        }
    } else {
        sampleSquare(frame, crop, LANDMARKER_SIZE, LANDMARKER_SIZE, 0.0f, 1.0f, _input.data(), SampleBorder::Edge);
    }
    if (!_landmarker.run(_input)) {
        return false;
    }
    // this model gives its presence as a probability already
    result.presence = *_landmarker.output(1);
    if (result.presence < (_following ? MIN_KEPT_PRESENCE : MIN_POSE_PRESENCE)) {
        return false;
    }

    const float* points = _landmarker.output(0);
    const float* heatmap = _landmarker.output(3);
    const float* world = _landmarker.output(4);
    const float c = std::cos(crop.rotation);
    const float s = std::sin(crop.rotation);
    // the world points are in the crop's frame: turned back by the crop's turn, as MediaPipe does
    // (WorldLandmarkProjectionCalculator)
    for (int i = 0; i < NUM_LANDMARKS; i++) {
        const float* w = world + 3 * i;
        result.world[i] = glm::vec3(c * w[0] - s * w[1], s * w[0] + c * w[1], w[2]);
    }
    glm::vec2 cropPoints[2];
    for (int i = 0; i < MODEL_POINTS; i++) {
        if (i >= NUM_LANDMARKS && i != CROP_MIDDLE_POINT && i != CROP_CIRCLE_POINT) {
            continue;
        }
        const float* p = points + POINT_VALUES * i;
        // in the crop, 0 to 1
        float x = p[0] / LANDMARKER_SIZE;
        float y = p[1] / LANDMARKER_SIZE;
        // refined from the heatmap: the confidence-weighted middle of the cells around it, where it is sure enough
        const int column = (int)(x * HEATMAP_SIZE);
        const int row = (int)(y * HEATMAP_SIZE);
        if (column >= 0 && column < HEATMAP_SIZE && row >= 0 && row < HEATMAP_SIZE) {
            const int reach = (HEATMAP_KERNEL - 1) / 2;
            float sum = 0.0f;
            float most = 0.0f;
            glm::vec2 weighted(0.0f);
            for (int r = std::max(0, row - reach); r < std::min(HEATMAP_SIZE, row + reach + 1); r++) {
                for (int k = std::max(0, column - reach); k < std::min(HEATMAP_SIZE, column + reach + 1); k++) {
                    const float confidence = sigmoid(heatmap[(r * HEATMAP_SIZE + k) * MODEL_POINTS + i]);
                    sum += confidence;
                    most = std::max(most, confidence);
                    weighted += confidence * glm::vec2((float)k, (float)r);
                }
            }
            if (most >= HEATMAP_MIN_CONFIDENCE && sum > 0.0f) {
                x = weighted.x / sum / HEATMAP_SIZE;
                y = weighted.y / sum / HEATMAP_SIZE;
            }
        }
        const float u = x - 0.5f;
        const float v = y - 0.5f;
        const glm::vec2 inFrame(crop.center.x + (c * u - s * v) * crop.size, crop.center.y + (s * u + c * v) * crop.size);
        if (i < NUM_LANDMARKS) {
            result.landmarks[i] = glm::vec3(inFrame, p[2] / LANDMARKER_SIZE * crop.size);
            result.visibility[i] = sigmoid(p[3]);
        } else {
            cropPoints[i == CROP_MIDDLE_POINT ? 0 : 1] = inFrame;
        }
    }
    next = cropAround(cropPoints[0], cropPoints[1]);
    return true;
}
