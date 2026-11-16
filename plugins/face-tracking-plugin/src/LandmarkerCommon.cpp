//
//  LandmarkerCommon.cpp
//  plugins/face-tracking-plugin/src
//
//  The detector steps are MediaPipe's (mediapipe/calculators/tflite/ssd_anchors_calculator,
//  tensors_to_detections_calculator and util/non_max_suppression_calculator, Apache-2.0).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LandmarkerCommon.h"

#include <algorithm>
#include <cmath>

#include <tensorflow/lite/c/c_api.h>
#include <tensorflow/lite/delegates/xnnpack/xnnpack_delegate.h>

namespace {

const float PI = 3.14159265358979f;
const float SCORE_CLIP = 100.0f;

}  // namespace

bool TfliteRunner::load(const QByteArray& data, int threads, QString& error) {
    free();
    _data = data;
    _model = TfLiteModelCreate(_data.constData(), (size_t)_data.size());
    if (!_model) {
        error = "a model didn't load";
        return false;
    }
    TfLiteXNNPackDelegateOptions xnnpack = TfLiteXNNPackDelegateOptionsDefault();
    xnnpack.num_threads = threads;
    _delegate = TfLiteXNNPackDelegateCreate(&xnnpack);
    TfLiteInterpreterOptions* options = TfLiteInterpreterOptionsCreate();
    TfLiteInterpreterOptionsSetNumThreads(options, threads);
    if (_delegate) {
        TfLiteInterpreterOptionsAddDelegate(options, _delegate);
    }
    _interpreter = TfLiteInterpreterCreate(_model, options);
    TfLiteInterpreterOptionsDelete(options);
    if (!_interpreter || TfLiteInterpreterAllocateTensors(_interpreter) != kTfLiteOk) {
        error = "a model didn't start";
        free();
        return false;
    }
    return true;
}

void TfliteRunner::free() {
    if (_interpreter) {
        TfLiteInterpreterDelete(_interpreter);
        _interpreter = nullptr;
    }
    if (_delegate) {
        TfLiteXNNPackDelegateDelete(_delegate);
        _delegate = nullptr;
    }
    if (_model) {
        TfLiteModelDelete(_model);
        _model = nullptr;
    }
    _data = QByteArray();
}

namespace {

int floats(const TfLiteTensor* tensor) {
    return tensor && TfLiteTensorType(tensor) == kTfLiteFloat32 ? (int)(TfLiteTensorByteSize(tensor) / sizeof(float)) : -1;
}

}  // namespace

int TfliteRunner::inputFloats(int index) const {
    if (!_interpreter || index >= TfLiteInterpreterGetInputTensorCount(_interpreter)) {
        return -1;
    }
    return floats(TfLiteInterpreterGetInputTensor(_interpreter, index));
}

int TfliteRunner::outputFloats(int index) const {
    if (!_interpreter || index >= TfLiteInterpreterGetOutputTensorCount(_interpreter)) {
        return -1;
    }
    return floats(TfLiteInterpreterGetOutputTensor(_interpreter, index));
}

bool TfliteRunner::run(const std::vector<float>& input) {
    TfLiteTensor* tensor = TfLiteInterpreterGetInputTensor(_interpreter, 0);
    return TfLiteTensorCopyFromBuffer(tensor, input.data(), input.size() * sizeof(float)) == kTfLiteOk &&
           TfLiteInterpreterInvoke(_interpreter) == kTfLiteOk;
}

const float* TfliteRunner::output(int index) const {
    return static_cast<const float*>(TfLiteTensorData(TfLiteInterpreterGetOutputTensor(_interpreter, index)));
}

float sigmoid(float x) {
    return 1.0f / (1.0f + std::exp(-x));
}

float normalizeRadians(float angle) {
    return angle - 2.0f * PI * std::floor((angle + PI) / (2.0f * PI));
}

std::vector<glm::vec4> ssdAnchors(int inputSize, const std::vector<int>& strides, int anchorsPerLayer) {
    const int numLayers = (int)strides.size();
    std::vector<glm::vec4> anchors;
    for (int layer = 0; layer < numLayers;) {
        int perCell = 0;
        int last = layer;
        while (last < numLayers && strides[last] == strides[layer]) {
            perCell += anchorsPerLayer;
            last++;
        }
        const int cells = (int)std::ceil((float)inputSize / strides[layer]);
        for (int y = 0; y < cells; y++) {
            for (int x = 0; x < cells; x++) {
                for (int i = 0; i < perCell; i++) {
                    anchors.push_back(glm::vec4((x + 0.5f) / cells, (y + 0.5f) / cells, 1.0f, 1.0f));
                }
            }
        }
        layer = last;
    }
    return anchors;
}

std::vector<Detection> decodeDetections(const float* boxes, const float* logits, const std::vector<glm::vec4>& anchors,
                                        int coordinates, int inputSize, float minScore, float minOverlap,
                                        int maxDetections) {
    const int numAnchors = (int)anchors.size();
    auto decode = [&](int i, int coordinate) {
        const float value = boxes[i * coordinates + coordinate] / inputSize;
        const bool isSize = coordinate == 2 || coordinate == 3;
        return isSize ? value * anchors[i][2 + (coordinate & 1)] : value + anchors[i][coordinate & 1];
    };
    auto overlap = [&](int a, int b) {
        const float ax0 = decode(a, 0) - decode(a, 2) * 0.5f, ax1 = decode(a, 0) + decode(a, 2) * 0.5f;
        const float ay0 = decode(a, 1) - decode(a, 3) * 0.5f, ay1 = decode(a, 1) + decode(a, 3) * 0.5f;
        const float bx0 = decode(b, 0) - decode(b, 2) * 0.5f, bx1 = decode(b, 0) + decode(b, 2) * 0.5f;
        const float by0 = decode(b, 1) - decode(b, 3) * 0.5f, by1 = decode(b, 1) + decode(b, 3) * 0.5f;
        const float w = std::max(0.0f, std::min(ax1, bx1) - std::max(ax0, bx0));
        const float h = std::max(0.0f, std::min(ay1, by1) - std::max(ay0, by0));
        const float both = w * h;
        const float either = (ax1 - ax0) * (ay1 - ay0) + (bx1 - bx0) * (by1 - by0) - both;
        return either > 0.0f ? both / either : 0.0f;
    };

    std::vector<float> scores(numAnchors);
    std::vector<int> left;
    for (int i = 0; i < numAnchors; i++) {
        scores[i] = sigmoid(glm::clamp(logits[i], -SCORE_CLIP, SCORE_CLIP));
        if (scores[i] >= minScore) {
            left.push_back(i);
        }
    }
    std::stable_sort(left.begin(), left.end(), [&](int a, int b) { return scores[a] > scores[b]; });

    std::vector<Detection> detections;
    while (!left.empty() && (int)detections.size() < maxDetections) {
        const int best = left[0];
        Detection detection;
        detection.values.assign(coordinates, 0.0f);
        detection.score = scores[best];
        float total = 0.0f;
        std::vector<int> rest;
        for (int i : left) {
            if (i == best || overlap(best, i) > minOverlap) {
                total += scores[i];
                for (int k = 0; k < coordinates; k++) {
                    detection.values[k] += scores[i] * decode(i, k);
                }
            } else {
                rest.push_back(i);
            }
        }
        for (float& value : detection.values) {
            value /= total;
        }
        detections.push_back(detection);
        left.swap(rest);
    }
    return detections;
}

void sampleSquare(const QImage& frame, const CropSquare& square, int width, int height, float low, float high,
                  float* out, SampleBorder border) {
    const float scale = (high - low) / 255.0f;
    const float c = std::cos(square.rotation);
    const float s = std::sin(square.rotation);
    const int frameWidth = frame.width();
    const int frameHeight = frame.height();
    const uchar* bits = frame.constBits();
    const int stride = frame.bytesPerLine();
    const bool edge = border == SampleBorder::Edge;
    auto pixel = [&](int x, int y) -> QRgb {
        if (edge) {
            x = std::min(std::max(x, 0), frameWidth - 1);
            y = std::min(std::max(y, 0), frameHeight - 1);
        } else if (x < 0 || y < 0 || x >= frameWidth || y >= frameHeight) {
            return 0;
        }
        return reinterpret_cast<const QRgb*>(bits + y * stride)[x];
    };
    for (int v = 0; v < height; v++) {
        const float ny = ((v + 0.5f) / height - 0.5f) * square.size;
        for (int u = 0; u < width; u++) {
            const float nx = ((u + 0.5f) / width - 0.5f) * square.size;
            // the pixel's center in the frame, then the four pixels around it
            const float x = square.center.x + c * nx - s * ny - 0.5f;
            const float y = square.center.y + s * nx + c * ny - 0.5f;
            const int x0 = (int)std::floor(x);
            const int y0 = (int)std::floor(y);
            const float fx = x - x0;
            const float fy = y - y0;
            const QRgb p00 = pixel(x0, y0);
            const QRgb p10 = pixel(x0 + 1, y0);
            const QRgb p01 = pixel(x0, y0 + 1);
            const QRgb p11 = pixel(x0 + 1, y0 + 1);
            auto mix = [&](int (*channel)(QRgb)) {
                const float top = channel(p00) + (channel(p10) - channel(p00)) * fx;
                const float bottom = channel(p01) + (channel(p11) - channel(p01)) * fx;
                return top + (bottom - top) * fy;
            };
            float* rgb = out + 3 * (v * width + u);
            rgb[0] = low + mix(qRed) * scale;
            rgb[1] = low + mix(qGreen) * scale;
            rgb[2] = low + mix(qBlue) * scale;
        }
    }
}
