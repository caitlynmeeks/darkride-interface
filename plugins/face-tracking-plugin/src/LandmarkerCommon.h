//
//  LandmarkerCommon.h
//  plugins/face-tracking-plugin/src
//
//  What the face and hand landmarkers share: a TensorFlow Lite model ready to run, MediaPipe's SSD detector steps (the
//  anchors, the decoding and the weighted non-maximum suppression) and the turned square a model's input is cropped
//  from.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#pragma once

#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtGui/QImage>

#include <glm/glm.hpp>

struct TfLiteModel;
struct TfLiteInterpreter;
struct TfLiteDelegate;

// a square in the frame, in pixels, turned clockwise (the frame's y points down) by rotation, in radians
struct CropSquare {
    glm::vec2 center;
    float size { 0.0f };
    float rotation { 0.0f };
};

// A TensorFlow Lite model and its interpreter, on the XNNPACK delegate.
class TfliteRunner {
public:
    TfliteRunner() = default;
    TfliteRunner(const TfliteRunner&) = delete;
    TfliteRunner& operator=(const TfliteRunner&) = delete;
    ~TfliteRunner() { free(); }

    // false, with error saying why, unless the model loads and its tensors are allocated
    bool load(const QByteArray& data, int threads, QString& error);
    void free();
    bool isLoaded() const { return _interpreter != nullptr; }

    // the floats a tensor holds: -1 when there's no such tensor or it isn't float32
    int inputFloats(int index) const;
    int outputFloats(int index) const;

    // input into the first input tensor, then the model run
    bool run(const std::vector<float>& input);
    const float* output(int index) const;

private:
    QByteArray _data;  // TensorFlow Lite reads the model in place for as long as it lives
    TfLiteModel* _model { nullptr };
    TfLiteInterpreter* _interpreter { nullptr };
    TfLiteDelegate* _delegate { nullptr };
};

struct Detection {
    // x and y of the box's center, its width and height, then each point's x and y: the detector's square, 0 to 1
    std::vector<float> values;
    float score { 0.0f };
};

float sigmoid(float x);
float normalizeRadians(float angle);

// MediaPipe's SsdAnchorsCalculator with fixed-size anchors, as its face and palm detectors use them: per layer, its
// stride's grid with anchorsPerLayer anchors a cell, the layers of one stride sharing a grid. Each anchor: x and y of
// its center (0 to 1), then its width and height (1).
std::vector<glm::vec4> ssdAnchors(int inputSize, const std::vector<int>& strides, int anchorsPerLayer);

// MediaPipe's TensorsToDetectionsCalculator then its weighted NonMaxSuppressionCalculator: scores through a sigmoid,
// boxes and points in the input's pixels about each anchor; then, best first, the boxes overlapping it by more than
// minOverlap (intersection over union) averaged into it by score, up to maxDetections.
std::vector<Detection> decodeDetections(const float* boxes, const float* logits, const std::vector<glm::vec4>& anchors,
                                        int coordinates, int inputSize, float minScore, float minOverlap,
                                        int maxDetections);

// what a crop holds outside the frame: black (MediaPipe's face and hand graphs) or the frame's nearest edge pixel
// (its pose landmarks graph)
enum class SampleBorder { Black, Edge };

// The square's pixels into a width x height x 3 tensor: bilinear, 0 to 255 mapped to low to high, outside the frame
// as border says. The frame is RGB32.
void sampleSquare(const QImage& frame, const CropSquare& square, int width, int height, float low, float high,
                  float* out, SampleBorder border = SampleBorder::Black);
