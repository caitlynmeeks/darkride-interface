//
//  AudioInjectorOffsetTests.cpp
//  tests/audio/src
//
//  Created by audio on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AudioInjectorOffsetTests.h"

#include <limits>

#include <AudioConstants.h>
#include <AudioInjector.h>

QTEST_MAIN(AudioInjectorOffsetTests)

void AudioInjectorOffsetTests::startByteHonest() {
    // half a second into a one-second mono sound
    const qint64 oneSecondMono = AudioConstants::SAMPLE_RATE * AudioConstants::SAMPLE_SIZE;
    QCOMPARE(AudioInjector::byteOffsetFor(0.5f, 1, oneSecondMono), (int)(oneSecondMono / 2));
    // and of a one-second stereo sound
    QCOMPARE(AudioInjector::byteOffsetFor(0.5f, 2, 2 * oneSecondMono), (int)oneSecondMono);
}

void AudioInjectorOffsetTests::startByteWholeFrames() {
    // a time between two frames starts at the earlier frame, never between a frame's channels
    const float oneAndAHalfFrames = 1.5f / AudioConstants::SAMPLE_RATE;
    QCOMPARE(AudioInjector::byteOffsetFor(oneAndAHalfFrames, 2, 1000), 2 * AudioConstants::SAMPLE_SIZE);
    QCOMPARE(AudioInjector::byteOffsetFor(oneAndAHalfFrames, 4, 1000), 4 * AudioConstants::SAMPLE_SIZE);
    for (int channels : { 1, 2, 4 }) {
        const int offset = AudioInjector::byteOffsetFor(0.123456f, channels, 1000000);
        QCOMPARE(offset % (channels * AudioConstants::SAMPLE_SIZE), 0);
    }
}

void AudioInjectorOffsetTests::startBytePastTheEnd() {
    // at or past the end, however far: from the beginning, as the network side does
    const qint64 oneSecondMono = AudioConstants::SAMPLE_RATE * AudioConstants::SAMPLE_SIZE;
    QCOMPARE(AudioInjector::byteOffsetFor(1.0f, 1, oneSecondMono), 0);
    QCOMPARE(AudioInjector::byteOffsetFor(1.5f, 1, oneSecondMono), 0);
    QCOMPARE(AudioInjector::byteOffsetFor(1.0e6f, 4, oneSecondMono), 0);
    QCOMPARE(AudioInjector::byteOffsetFor(std::numeric_limits<float>::max(), 2, oneSecondMono), 0);
    // the last whole frame before the end is still inside
    const float lastFrame = (float)(AudioConstants::SAMPLE_RATE - 1) / AudioConstants::SAMPLE_RATE;
    const int offset = AudioInjector::byteOffsetFor(lastFrame, 1, oneSecondMono);
    QVERIFY(offset > 0);
    QVERIFY(offset < oneSecondMono);
}

void AudioInjectorOffsetTests::startByteNotAPositiveNumber() {
    const qint64 oneSecondMono = AudioConstants::SAMPLE_RATE * AudioConstants::SAMPLE_SIZE;
    for (float time : { 0.0f, -1.0f, -std::numeric_limits<float>::max(), std::numeric_limits<float>::infinity(),
                        -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() }) {
        QCOMPARE(AudioInjector::byteOffsetFor(time, 1, oneSecondMono), 0);
    }
    // an empty sound or a channel count of zero
    QCOMPARE(AudioInjector::byteOffsetFor(0.5f, 1, 0), 0);
    QCOMPARE(AudioInjector::byteOffsetFor(0.5f, 0, oneSecondMono), 0);
}
