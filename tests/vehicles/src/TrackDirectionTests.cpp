//
//  TrackDirectionTests.cpp
//  tests/vehicles/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "TrackDirectionTests.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include <glm/glm.hpp>

#include <TrackCurve.h>

#include "TrackDirectionTestData.h"

QTEST_MAIN(TrackDirectionTests)

namespace {
    // The limits, in milliradians (1 mrad turns the view by a pixel or two)
    const double MAX_DIRECTION_ERROR = 0.1;     // on every segment of 1 m or longer
    const double MAX_STEP_ACROSS_POINT = 0.05;  // the direction's own step from one segment into the next
    const double MIN_SEGMENT = 1.0;             // metres

    // The same curve as TrackCurve (a centripetal Catmull-Rom spline through the points) in double precision, with
    // its derivative written out. It is the reference: what the direction is, to more digits than a float holds.
    class Reference {
    public:
        Reference(const std::vector<glm::vec3>& points, bool closed) : _closed(closed && points.size() >= 3) {
            for (const glm::vec3& point : points) {
                _points.push_back(glm::dvec3(point));
            }
        }

        size_t segmentCount() const { return _closed ? _points.size() : _points.size() - 1; }

        double chord(int segment) const { return glm::length(control(segment + 1) - control(segment)); }

        glm::dvec3 position(int segment, double u) const {
            glm::dvec3 derivative;
            return evaluate(segment, u, derivative);
        }

        // metres per whole segment
        glm::dvec3 derivative(int segment, double u) const {
            glm::dvec3 derivative;
            evaluate(segment, u, derivative);
            return derivative;
        }

        // The direction: the derivative's; where the curve stands still (a doubled point, a track that turns back
        // through a point), the chord's to the next point; where that is nothing too, the world's front.
        glm::dvec3 direction(int segment, double u) const {
            const double MIN_LENGTH = 1.0e-6;
            glm::dvec3 d = derivative(segment, u);
            if (glm::length(d) >= MIN_LENGTH) {
                return glm::normalize(d);
            }
            glm::dvec3 c = control(segment + 1) - control(segment);
            if (glm::length(c) >= MIN_LENGTH) {
                return glm::normalize(c);
            }
            return glm::dvec3(0.0, 0.0, -1.0);
        }

        // the parameter of the segment's point nearest to a position
        double nearest(int segment, const glm::dvec3& point) const {
            const int COARSE = 256;
            int best = 0;
            double bestDistance = 1.0e300;
            for (int k = 0; k <= COARSE; ++k) {
                double d = glm::length(position(segment, (double)k / COARSE) - point);
                if (d < bestDistance) {
                    bestDistance = d;
                    best = k;
                }
            }
            double low = std::max(0.0, (double)(best - 1) / COARSE);
            double high = std::min(1.0, (double)(best + 1) / COARSE);
            for (int i = 0; i < 80; ++i) {
                double a = low + (high - low) / 3.0;
                double b = high - (high - low) / 3.0;
                if (glm::length(position(segment, a) - point) < glm::length(position(segment, b) - point)) {
                    high = b;
                } else {
                    low = a;
                }
            }
            return 0.5 * (low + high);
        }

    private:
        glm::dvec3 control(int i) const {
            int n = (int)_points.size();
            if (_closed) {
                return _points[((i % n) + n) % n];
            }
            if (i < 0) {
                return _points[0] + (_points[0] - _points[1]);
            }
            if (i >= n) {
                return _points[n - 1] + (_points[n - 1] - _points[n - 2]);
            }
            return _points[i];
        }

        glm::dvec3 evaluate(int segment, double u, glm::dvec3& derivative) const {
            const double MIN_KNOT = 1.0e-4;
            // relative to the segment's own start: the differences below are then between small numbers
            glm::dvec3 origin = control(segment);
            glm::dvec3 p[4];
            for (int j = 0; j < 4; ++j) {
                p[j] = control(segment - 1 + j) - origin;
            }
            double t[4] = { 0.0, 0.0, 0.0, 0.0 };
            for (int j = 1; j < 4; ++j) {
                t[j] = t[j - 1] + std::max(std::sqrt(glm::length(p[j] - p[j - 1])), MIN_KNOT);
            }
            double x = t[1] + glm::clamp(u, 0.0, 1.0) * (t[2] - t[1]);
            glm::dvec3 a1 = (t[1] - x) / (t[1] - t[0]) * p[0] + (x - t[0]) / (t[1] - t[0]) * p[1];
            glm::dvec3 a2 = (t[2] - x) / (t[2] - t[1]) * p[1] + (x - t[1]) / (t[2] - t[1]) * p[2];
            glm::dvec3 a3 = (t[3] - x) / (t[3] - t[2]) * p[2] + (x - t[2]) / (t[3] - t[2]) * p[3];
            glm::dvec3 da1 = (p[1] - p[0]) / (t[1] - t[0]);
            glm::dvec3 da2 = (p[2] - p[1]) / (t[2] - t[1]);
            glm::dvec3 da3 = (p[3] - p[2]) / (t[3] - t[2]);
            glm::dvec3 b1 = (t[2] - x) / (t[2] - t[0]) * a1 + (x - t[0]) / (t[2] - t[0]) * a2;
            glm::dvec3 b2 = (t[3] - x) / (t[3] - t[1]) * a2 + (x - t[1]) / (t[3] - t[1]) * a3;
            glm::dvec3 db1 = (a2 - a1) / (t[2] - t[0]) + (t[2] - x) / (t[2] - t[0]) * da1 + (x - t[0]) / (t[2] - t[0]) * da2;
            glm::dvec3 db2 = (a3 - a2) / (t[3] - t[1]) + (t[3] - x) / (t[3] - t[1]) * da2 + (x - t[1]) / (t[3] - t[1]) * da3;
            glm::dvec3 c = (t[2] - x) / (t[2] - t[1]) * b1 + (x - t[1]) / (t[2] - t[1]) * b2;
            glm::dvec3 dc = (b2 - b1) / (t[2] - t[1]) + (t[2] - x) / (t[2] - t[1]) * db1 + (x - t[1]) / (t[2] - t[1]) * db2;
            derivative = dc * (t[2] - t[1]);
            return origin + c;
        }

        std::vector<glm::dvec3> _points;
        bool _closed;
    };

    // the angle between two directions in milliradians, from the cross product: an acos of the dot product cannot
    // tell angles under half a milliradian apart in single precision
    double angleMrad(const glm::dvec3& a, const glm::dvec3& b) {
        return 1000.0 * std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
    }

    bool finite(const glm::vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    float segmentEnd(const TrackCurve& curve, size_t segment) {
        return segment + 1 < curve.pointCount() ? curve.arcLengthAtPoint(segment + 1) : curve.length();
    }

    // the direction's error at an arc length inside a segment, against the reference at the point of the reference
    // curve nearest to where the pose is
    double errorAt(const TrackCurve& curve, const Reference& reference, int segment, float s) {
        TrackCurve::Pose pose = curve.poseAt(s);
        double u = reference.nearest(segment, glm::dvec3(pose.position));
        return angleMrad(glm::dvec3(pose.tangent), reference.direction(segment, u));
    }

    struct HardCase {
        const char* name;
        std::vector<glm::vec3> points;
    };

    std::vector<HardCase> hardCaseList() {
        const glm::vec3 A(0.0f, 0.0f, 0.0f), B(10.0f, 0.0f, 0.0f), C(20.0f, 0.0f, 5.0f), D(30.0f, 0.0f, 5.0f);
        return {
            { "a doubled point", { A, B, B, C, D } },
            { "a tripled point", { A, B, B, B, C, D } },
            { "four points on one place", { A, B, B, B, B, C } },
            { "three points in a line", { A, B, { 20.0f, 0.0f, 0.0f } } },
            { "an open track's two ends", { A, B, C, D } },
            { "a vertical piece", { A, { 0.0f, 10.0f, 0.0f }, { 0.0f, 20.0f, 0.0f }, { 5.0f, 30.0f, 0.0f } } },
            { "a segment of a millimetre", { A, B, { 10.001f, 0.0f, 0.0f }, C, D } },
            { "back through a point", { A, B, A, B } },
        };
    }
}

// On a real loop, at 400 places a segment: the direction is the reference's to a tenth of a milliradian on every
// segment of a metre or longer.
void TrackDirectionTests::precisionOnTheLoop() {
    TrackCurve curve;
    curve.build(TRACK_DIRECTION_LOOP, {}, true);
    QVERIFY(curve.isValid());
    Reference reference(TRACK_DIRECTION_LOOP, true);

    const int PLACES = 400;
    double worst = 0.0;
    int worstSegment = -1;
    for (size_t segment = 0; segment < curve.segmentCount(); ++segment) {
        if (reference.chord((int)segment) < MIN_SEGMENT) {
            continue;
        }
        float from = curve.arcLengthAtPoint(segment);
        float to = segmentEnd(curve, segment);
        for (int k = 0; k < PLACES; ++k) {
            float s = from + (to - from) * ((float)k + 0.5f) / (float)PLACES;
            double error = errorAt(curve, reference, (int)segment, s);
            if (error > worst) {
                worst = error;
                worstSegment = (int)segment;
            }
        }
    }
    qDebug() << "largest direction error" << worst << "mrad, on segment" << worstSegment << "of"
        << reference.chord(worstSegment) << "m; the limit is" << MAX_DIRECTION_ERROR;
    QVERIFY(worst < MAX_DIRECTION_ERROR);
}

// At every control point: the direction just before it and the direction at it differ by no more than the curve
// itself turns between the two places.
void TrackDirectionTests::continuityAcrossPoints() {
    TrackCurve curve;
    curve.build(TRACK_DIRECTION_LOOP, {}, true);
    QVERIFY(curve.isValid());
    Reference reference(TRACK_DIRECTION_LOOP, true);

    int segments = (int)curve.segmentCount();
    double worst = 0.0;
    int worstPoint = -1;
    for (int point = 0; point < segments; ++point) {
        int before = (point + segments - 1) % segments;
        if (reference.chord(point) < MIN_SEGMENT || reference.chord(before) < MIN_SEGMENT) {
            continue;
        }
        // at the point: the first place of the segment that starts there
        float at = curve.arcLengthAtPoint((size_t)point);
        TrackCurve::Pose after = curve.poseAt(at);
        // just before it: the last representable arc length of the segment that ends there
        float justBefore = std::nextafter(point == 0 ? curve.length() : at, 0.0f);
        TrackCurve::Pose ahead = curve.poseAt(justBefore);
        glm::dvec3 expectedAfter = reference.direction(point, 0.0);
        glm::dvec3 expectedAhead = reference.direction(before, reference.nearest(before, glm::dvec3(ahead.position)));
        glm::dvec3 step = glm::dvec3(after.tangent) - glm::dvec3(ahead.tangent);
        glm::dvec3 expectedStep = expectedAfter - expectedAhead;
        double error = 1000.0 * glm::length(step - expectedStep);
        if (error > worst) {
            worst = error;
            worstPoint = point;
        }
    }
    qDebug() << "largest step of the direction across a control point" << worst << "mrad, at point" << worstPoint
        << "; the limit is" << MAX_STEP_ACROSS_POINT;
    QVERIFY(worst < MAX_STEP_ACROSS_POINT);
}

// Where the track IS does not depend on how its direction is computed. The positions at 10,000 arc lengths are
// folded into one number and printed; a change to the direction must leave that number as it was on the same
// machine and compiler (it is not the same number between compilers, which round a*b+c differently). Set
// TRACK_POSITION_RECORD to the number from the build before to have the test compare.
void TrackDirectionTests::positionRecord() {
    TrackCurve curve;
    curve.build(TRACK_DIRECTION_LOOP, {}, true);
    QVERIFY(curve.isValid());

    const int PLACES = 10000;
    uint64_t record = 1469598103934665603ULL;   // FNV-1a
    auto fold = [&record](float value) {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        for (int i = 0; i < 4; ++i) {
            record ^= (bits >> (8 * i)) & 0xffu;
            record *= 1099511628211ULL;
        }
    };
    fold(curve.length());
    for (int k = 0; k < PLACES; ++k) {
        float s = curve.length() * (float)k / (float)PLACES;
        glm::vec3 position = curve.poseAt(s).position;
        QVERIFY(finite(position));
        fold(position.x);
        fold(position.y);
        fold(position.z);
    }
    for (size_t point = 0; point < curve.pointCount(); ++point) {
        fold(curve.arcLengthAtPoint(point));
        // and the curve passes through its points
        QVERIFY(glm::distance(curve.poseAt(curve.arcLengthAtPoint(point)).position, TRACK_DIRECTION_LOOP[point]) < 1.0e-3f);
    }
    QByteArray text = QByteArray::number((qulonglong)record, 16);
    qDebug() << "position record" << text << "(length" << curve.length() << "m)";
    QByteArray wanted = qgetenv("TRACK_POSITION_RECORD");
    if (!wanted.isEmpty()) {
        QCOMPARE(text, wanted.trimmed().toLower());
    }
}

// Tracks with places where a direction is hard to take, each built at the origin and again 300 m out: the answer is
// a direction (finite, of length one), it is the reference's wherever the segment has a length, and so it is the
// same answer wherever the track lies.
void TrackDirectionTests::hardCases() {
    const glm::vec3 PLACES[2] = { glm::vec3(0.0f), glm::vec3(300.0f, 10.0f, 200.0f) };
    const double MIN_CHORD = 1.0e-6;
    for (const HardCase& hardCase : hardCaseList()) {
        for (const glm::vec3& place : PLACES) {
            std::vector<glm::vec3> points;
            for (const glm::vec3& point : hardCase.points) {
                points.push_back(point + place);
            }
            TrackCurve curve;
            curve.build(points, {}, false);
            QVERIFY2(curve.isValid(), hardCase.name);
            Reference reference(points, false);

            // everywhere along it: a direction
            const int SWEEP = 2000;
            for (int k = 0; k <= SWEEP; ++k) {
                TrackCurve::Pose pose = curve.poseAt(curve.length() * (float)k / (float)SWEEP);
                QVERIFY2(finite(pose.position) && finite(pose.tangent) && finite(pose.up), hardCase.name);
                QVERIFY2(std::fabs(glm::length(pose.tangent) - 1.0f) < 1.0e-4f, hardCase.name);
                QVERIFY2(std::isfinite(pose.rotation.w) && std::isfinite(pose.rotation.x)
                         && std::isfinite(pose.rotation.y) && std::isfinite(pose.rotation.z), hardCase.name);
            }

            // at the start of every segment that has a length: the reference's direction there
            double worst = 0.0;
            for (size_t segment = 0; segment < curve.segmentCount(); ++segment) {
                if (reference.chord((int)segment) < MIN_CHORD) {
                    continue;
                }
                TrackCurve::Pose pose = curve.poseAt(curve.arcLengthAtPoint(segment));
                double error = angleMrad(glm::dvec3(pose.tangent), reference.direction((int)segment, 0.0));
                worst = std::max(worst, error);
            }
            // and inside every segment of a millimetre or longer, away from a place where the curve stands still
            double farthest = 1.0;
            for (const glm::vec3& point : points) {
                farthest = std::max(farthest, (double)glm::length(point));
            }
            const double positionRounding = 4.0 * (double)std::numeric_limits<float>::epsilon() * farthest;
            for (size_t segment = 0; segment < curve.segmentCount(); ++segment) {
                double chord = reference.chord((int)segment);
                if (chord < 1.0e-3) {
                    continue;
                }
                // Not next to a doubled point: there the POSITION of a place inside the segment is itself rough far
                // from the origin (the recursion divides by the doubled point's tiny knot span), so the place on
                // the reference cannot be found from it. The direction at the segment's start is checked above.
                bool nextToDoubled = (segment > 0 && reference.chord((int)segment - 1) < MIN_CHORD)
                    || (segment + 1 < curve.segmentCount() && reference.chord((int)segment + 1) < MIN_CHORD);
                if (nextToDoubled) {
                    continue;
                }
                float from = curve.arcLengthAtPoint(segment);
                float to = segmentEnd(curve, segment);
                for (int k = 1; k < 16; ++k) {
                    float s = from + (to - from) * (float)k / 16.0f;
                    TrackCurve::Pose pose = curve.poseAt(s);
                    double u = reference.nearest((int)segment, glm::dvec3(pose.position));
                    double speed = glm::length(reference.derivative((int)segment, u));
                    if (speed < 0.05 * chord) {
                        continue;
                    }
                    // The place on the reference is found from the pose's position, a float: it is known only to
                    // that float's rounding, and next to a doubled point the curve turns sharply within that
                    // distance. What the reference itself turns by across the rounding is not the direction's error.
                    double du = positionRounding / speed;
                    double allowance = angleMrad(reference.direction((int)segment, std::max(0.0, u - du)),
                                                 reference.direction((int)segment, std::min(1.0, u + du)));
                    double error = angleMrad(glm::dvec3(pose.tangent), reference.direction((int)segment, u));
                    worst = std::max(worst, error - allowance);
                }
            }
            qDebug() << hardCase.name << (place.x == 0.0f ? "at the origin:" : "300 m out:") << "largest direction error"
                << worst << "mrad";
            QVERIFY2(worst < MAX_DIRECTION_ERROR, hardCase.name);
        }
    }
}

// What a pose costs: the train asks for one or two per car per physics step.
void TrackDirectionTests::poseCost() {
    TrackCurve curve;
    curve.build(TRACK_DIRECTION_LOOP, {}, true);
    QVERIFY(curve.isValid());
    const int PLACES = 10000;
    float sum = 0.0f;
    QBENCHMARK {
        for (int k = 0; k < PLACES; ++k) {
            sum += curve.poseAt(curve.length() * (float)k / (float)PLACES).tangent.x;
        }
    }
    QVERIFY(std::isfinite(sum));
}
