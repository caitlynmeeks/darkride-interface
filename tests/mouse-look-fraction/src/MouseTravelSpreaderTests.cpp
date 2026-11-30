//
//  MouseTravelSpreaderTests.cpp
//  tests/mouse-look-fraction/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MouseTravelSpreaderTests.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <QtTest/QtTest>

#include <input-plugins/MouseTravelSpreader.h>

QTEST_GUILESS_MAIN(MouseTravelSpreaderTests)

namespace {

const double TICK_MS = 0.25;
const float NEAR = 1.0e-4f;

struct FrameRecord {
    double timeMs;
    float pixels;
    int counts;
    float handedOn;
    double pixelTotal;
    double handedTotal;
};

// A made-up desk: a mouse that reports its counts every reportMs, Windows' cursor moving in whole points (it keeps the
// fraction to itself, as Windows does), and the app's frames at frameHz. Time goes in 0.25 ms ticks.
class Desk {
public:
    Desk(double reportMs, double frameHz) :
        _reportMs(reportMs), _frameMs(1000.0 / frameHz), _nextReport(reportMs), _nextFrame(1000.0 / frameHz) {}

    // the hand moves for `ms` at `countsPerSecond` (negative: back), Windows turning each count into `pointsPerCount`
    void glide(MouseTravelSpreader& spreader, double ms, double countsPerSecond, double pointsPerCount) {
        const long end = _tick + std::lround(ms / TICK_MS);
        for (; _tick < end; ++_tick) {
            const double now = _tick * TICK_MS;
            _sensor += countsPerSecond * TICK_MS / 1000.0;
            const int whole = (int)std::trunc(_sensor);
            _sensor -= whole;
            _unreported += whole;
            if (now >= _nextReport) {
                _nextReport += _reportMs;
                if (_unreported != 0) {
                    _frameCounts += _unreported;
                    _cursorExact = std::min(_cursorExact + _unreported * pointsPerCount, _edge);
                    _cursor = (long)std::floor(_cursorExact);
                    _unreported = 0;
                }
            }
            if (now >= _nextFrame) {
                _nextFrame += _frameMs;
                const float pixels = (float)(_cursor - _frameCursor) + _jump;
                _jump = 0.0f;
                _frameCursor = _cursor;
                const float handedOn = spreader.step(pixels, _frameCounts, (float)(_frameMs / 1000.0));
                _pixelTotal += pixels;
                _handedTotal += handedOn;
                _frames.push_back({ now, pixels, _frameCounts, handedOn, _pixelTotal, _handedTotal });
                _frameCounts = 0;
            }
        }
    }

    void stopCursorAt(double edge) { _edge = edge; }
    void jump(float points) { _jump += points; }
    const std::vector<FrameRecord>& frames() const { return _frames; }
    double frameMs() const { return _frameMs; }

private:
    const double _reportMs;
    const double _frameMs;
    double _nextReport;
    double _nextFrame;
    long _tick { 0 };
    double _sensor { 0.0 };
    int _unreported { 0 };
    int _frameCounts { 0 };
    double _cursorExact { 0.0 };
    double _edge { std::numeric_limits<double>::infinity() };
    long _cursor { 0 };
    long _frameCursor { 0 };
    float _jump { 0.0f };
    double _pixelTotal { 0.0 };
    double _handedTotal { 0.0 };
    std::vector<FrameRecord> _frames;
};

double largestLeadOrLag(const std::vector<FrameRecord>& frames) {
    double largest = 0.0;
    for (const auto& frame : frames) {
        largest = std::max(largest, std::fabs(frame.pixelTotal - frame.handedTotal));
    }
    return largest;
}

double standardDeviation(const std::vector<double>& values) {
    double sum = 0.0;
    double squares = 0.0;
    for (double value : values) {
        sum += value;
        squares += value * value;
    }
    const double mean = sum / (double)values.size();
    return std::sqrt(std::max(0.0, squares / (double)values.size() - mean * mean));
}

// a slow glide: 250 counts a second at 0.125 points a count = 31 points a second, a whole point every 32 ms
const double SLOW_COUNTS_PER_SECOND = 250.0;
const double SLOW_POINTS_PER_COUNT = 0.125;

}  // namespace

void MouseTravelSpreaderTests::testSlowGlide_data() {
    QTest::addColumn<double>("reportMs");
    QTest::addColumn<double>("frameHz");
    QTest::newRow("125 Hz mouse, 60 Hz frames") << 8.0 << 60.0;
    QTest::newRow("1000 Hz mouse, 144 Hz frames") << 1.0 << 144.0;
    QTest::newRow("125 Hz mouse, 240 Hz frames (frames with no counts)") << 8.0 << 240.0;
    QTest::newRow("4000 Hz mouse, 165 Hz frames") << 0.25 << 165.0;
}

void MouseTravelSpreaderTests::testSlowGlide() {
    QFETCH(double, reportMs);
    QFETCH(double, frameHz);

    MouseTravelSpreader spreader;
    Desk desk(reportMs, frameHz);
    desk.glide(spreader, 2000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    const size_t glideFrames = desk.frames().size();
    desk.glide(spreader, 500.0, 0.0, SLOW_POINTS_PER_COUNT);   // the hand stops
    const auto& frames = desk.frames();

    // never more than a point from the cursor
    QVERIFY2(largestLeadOrLag(frames) <= 1.0 + NEAR, qPrintable(QString::number(largestLeadOrLag(frames))));

    // from 0.5 s (the ratio learned) to the stop: travel every frame or report, where the cursor alone gives a whole
    // point every ~33 ms; smaller and more even steps
    double lastTravel = 500.0;
    double lastPixel = 500.0;
    double largestTravelGap = 0.0;
    double largestPixelGap = 0.0;
    float largestStep = 0.0f;
    std::vector<double> steps;
    std::vector<double> pixelSteps;
    for (size_t i = 0; i < glideFrames; ++i) {
        const FrameRecord& frame = frames[i];
        if (frame.timeMs < 500.0) {
            continue;
        }
        if (frame.handedOn != 0.0f) {
            largestTravelGap = std::max(largestTravelGap, frame.timeMs - lastTravel);
            lastTravel = frame.timeMs;
        }
        if (frame.pixels != 0.0f) {
            largestPixelGap = std::max(largestPixelGap, frame.timeMs - lastPixel);
            lastPixel = frame.timeMs;
        }
        largestStep = std::max(largestStep, std::fabs(frame.handedOn));
        steps.push_back(frame.handedOn);
        pixelSteps.push_back(frame.pixels);
    }
    QVERIFY2(largestPixelGap >= 30.0, "the made-up cursor must step slowly, or the row proves nothing");
    QVERIFY2(largestTravelGap <= std::max(reportMs, desk.frameMs()) + desk.frameMs(),
             qPrintable(QString("largest gap %1 ms").arg(largestTravelGap)));
    QVERIFY2(largestStep < 1.0f, qPrintable(QString("largest step %1").arg(largestStep)));
    QVERIFY2(standardDeviation(steps) <= 0.5 * standardDeviation(pixelSteps),
             qPrintable(QString("steps vary %1, the cursor's %2").arg(standardDeviation(steps)).arg(standardDeviation(pixelSteps))));
    QVERIFY2(spreader.largestCatchUp() <= 0.1f, qPrintable(QString::number(spreader.largestCatchUp())));

    // once the hand stops, nothing more: what is owed is carried, never paid back
    size_t lastCounts = 0;
    for (size_t i = 0; i < frames.size(); ++i) {
        if (frames[i].counts != 0) {
            lastCounts = i;
        }
    }
    QVERIFY(lastCounts > 0 && lastCounts < frames.size() - 1);
    for (size_t i = lastCounts + 1; i < frames.size(); ++i) {
        QVERIFY2(frames[i].handedOn == 0.0f, qPrintable(QString("at %1 ms: %2").arg(frames[i].timeMs).arg(frames[i].handedOn)));
    }
    QVERIFY(std::fabs(spreader.owed()) <= 1.0f + NEAR);
}

void MouseTravelSpreaderTests::testNoCounts() {
    const float SECONDS = 1.0f / 60.0f;
    // fractions (a display scaled to 125% moves the cursor 0.8 of a point a pixel) and whole points, both ways
    const std::vector<float> moves { 0.8f, 0.0f, 1.6f, -0.8f, 3.0f, 0.0f, -2.4f, 0.8f, 12.0f, -0.8f, 0.1f, -0.1f };

    // never any counts
    MouseTravelSpreader spreader;
    for (float move : moves) {
        QVERIFY(spreader.step(move, 0, SECONDS) == move);
    }

    // a new hold with no counts, after a hold that learned the ratio
    Desk desk(8.0, 60.0);
    desk.glide(spreader, 1000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    QVERIFY(spreader.ratio() > 0.0f);
    spreader.start();
    for (float move : moves) {
        QVERIFY(spreader.step(move, 0, SECONDS) == move);
    }

    // counts that stop: after COUNTS_STOPPED_SECONDS with none, the cursor's travel exactly again
    spreader.start();
    spreader.step(1.0f, 8, SECONDS);
    float waited = 0.0f;
    while (waited < MouseTravelSpreader::COUNTS_STOPPED_SECONDS) {
        spreader.step(0.0f, 0, SECONDS);
        waited += SECONDS;
    }
    for (float move : moves) {
        QVERIFY(spreader.step(move, 0, SECONDS) == move);
    }
}

void MouseTravelSpreaderTests::testAccelerationChange() {
    MouseTravelSpreader spreader;
    Desk desk(1.0, 144.0);
    desk.glide(spreader, 1000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    desk.glide(spreader, 1000.0, SLOW_COUNTS_PER_SECOND, 2.0 * SLOW_POINTS_PER_COUNT);   // the same hand, twice the points
    QVERIFY2(largestLeadOrLag(desk.frames()) <= 1.0 + NEAR, qPrintable(QString::number(largestLeadOrLag(desk.frames()))));
    const float expected = (float)(2.0 * SLOW_POINTS_PER_COUNT);
    QVERIFY2(std::fabs(spreader.ratio() - expected) <= 0.2f * expected, qPrintable(QString::number(spreader.ratio())));
}

void MouseTravelSpreaderTests::testScreenEdge() {
    MouseTravelSpreader spreader;
    Desk desk(1.0, 144.0);
    desk.stopCursorAt(20.0);   // reached at ~0.64 s; the hand goes on to 2 s
    desk.glide(spreader, 2000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    const auto& frames = desk.frames();

    double edgeReached = -1.0;
    for (const auto& frame : frames) {
        QVERIFY2(frame.handedTotal <= frame.pixelTotal + 1.0 + NEAR,
                 qPrintable(QString("at %1 ms: %2 handed on, the cursor %3").arg(frame.timeMs).arg(frame.handedTotal).arg(frame.pixelTotal)));
        if (edgeReached < 0.0 && frame.pixelTotal >= 20.0) {
            edgeReached = frame.timeMs;
        }
    }
    QVERIFY(edgeReached > 0.0 && edgeReached < 1000.0);
    for (const auto& frame : frames) {
        if (frame.timeMs >= edgeReached + 250.0) {
            QVERIFY2(std::fabs(frame.handedOn) <= NEAR, qPrintable(QString("at %1 ms: %2").arg(frame.timeMs).arg(frame.handedOn)));
        }
    }
}

void MouseTravelSpreaderTests::testCursorJump() {
    MouseTravelSpreader spreader;
    Desk desk(8.0, 60.0);
    desk.glide(spreader, 1000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    const size_t before = desk.frames().size();
    desk.jump(40.0f);
    desk.glide(spreader, 100.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    const FrameRecord& jumped = desk.frames()[before];
    QVERIFY(jumped.pixels >= 40.0f);
    QVERIFY2(jumped.handedOn >= jumped.pixels - 2.0f, qPrintable(QString::number(jumped.handedOn)));
    QVERIFY(largestLeadOrLag(desk.frames()) <= 1.0 + NEAR);
}

void MouseTravelSpreaderTests::testReversalAndAxes() {
    MouseTravelSpreader x;
    Desk desk(1.0, 144.0);
    desk.glide(x, 1000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    const size_t turned = desk.frames().size();
    desk.glide(x, 1000.0, -SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    const auto& frames = desk.frames();
    QVERIFY(largestLeadOrLag(frames) <= 1.0 + NEAR);

    // after the turn, the look goes back with the hand
    double firstBack = -1.0;
    int back = 0;
    for (size_t i = turned; i < frames.size(); ++i) {
        if (firstBack < 0.0 && frames[i].counts < 0) {
            firstBack = frames[i].timeMs;
        }
        if (firstBack >= 0.0 && frames[i].timeMs >= firstBack + 50.0) {
            QVERIFY2(frames[i].handedOn <= 0.0f, qPrintable(QString("at %1 ms: %2").arg(frames[i].timeMs).arg(frames[i].handedOn)));
            back += frames[i].handedOn < 0.0f ? 1 : 0;
        }
    }
    QVERIFY(back > 100);

    // the other axis, fed the cursor alone at the same frames, hands it on exactly
    MouseTravelSpreader y;
    const std::vector<float> moves { 0.0f, 0.8f, -1.6f, 1.0f, 0.0f, 2.4f };
    for (size_t i = 0; i < frames.size(); ++i) {
        const float move = moves[i % moves.size()];
        QVERIFY(y.step(move, 0, (float)(desk.frameMs() / 1000.0)) == move);
    }
}

void MouseTravelSpreaderTests::testControlWithoutBound() {
    // testScreenEdge's desk, with the bound taken away: the travel runs on past the cursor, so that row can fail
    MouseTravelSpreader unbounded(std::numeric_limits<float>::infinity());
    Desk desk(1.0, 144.0);
    desk.stopCursorAt(20.0);
    desk.glide(unbounded, 2000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    double furthest = 0.0;
    for (const auto& frame : desk.frames()) {
        furthest = std::max(furthest, frame.handedTotal - frame.pixelTotal);
    }
    QVERIFY2(furthest > 1.0 + NEAR, qPrintable(QString::number(furthest)));
}

void MouseTravelSpreaderTests::testStartKeepsRatio() {
    MouseTravelSpreader spreader;
    Desk desk(8.0, 60.0);
    desk.glide(spreader, 1000.0, SLOW_COUNTS_PER_SECOND, SLOW_POINTS_PER_COUNT);
    const float learned = spreader.ratio();
    QVERIFY(std::fabs(learned - (float)SLOW_POINTS_PER_COUNT) <= 0.2f * (float)SLOW_POINTS_PER_COUNT);

    spreader.start();
    QCOMPARE(spreader.owed(), 0.0f);
    QCOMPARE(spreader.largestCatchUp(), 0.0f);
    QCOMPARE(spreader.ratio(), learned);
    // counts before the cursor's first pixel are handed on at once, by the kept ratio
    const float first = spreader.step(0.0f, 4, 1.0f / 60.0f);
    QVERIFY2(std::fabs(first - 4.0f * learned) <= NEAR, qPrintable(QString::number(first)));
}
