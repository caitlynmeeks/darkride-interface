//
//  EchoCancellerTests.cpp
//  tests/audio/src
//
//  Created by audio on 2026-12-10.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// Echo cancelling on Apple-chip Macs (EchoCanceller.h): the formats it takes, the output copied into whole 10 ms
// blocks whatever the callback's size, microphone blocks taken only at exactly 10 ms, and the echo of a known output
// taken out of the microphone. Where the app has no echo canceller library (Windows, Intel Macs, Linux) the rows that
// need one are skipped.

#include "EchoCancellerTests.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <EchoCanceller.h>

QTEST_MAIN(EchoCancellerTests)

namespace {

const int RATE = 48000;
const int BLOCK = RATE / 100;

std::unique_ptr<EchoCanceller> makeCanceller(int nearRate = RATE, int nearChannels = 1, int farRate = RATE,
                                             int farChannels = 2) {
    return std::unique_ptr<EchoCanceller>(EchoCanceller::create(nearRate, nearChannels, farRate, farChannels));
}

// a fixed noise, the same on every run
struct Noise {
    uint32_t state { 12345 };
    int16_t next(int amplitude) {
        state = state * 1664525u + 1013904223u;
        return (int16_t)((int32_t)((state >> 16) & 0xffff) - 32768) * amplitude / 32768;
    }
};

double energy(const int16_t* samples, int count) {
    double sum = 0.0;
    for (int i = 0; i < count; i++) {
        sum += (double)samples[i] * samples[i];
    }
    return sum;
}

} // namespace

void EchoCancellerTests::supportedFormats_data() {
    QTest::addColumn<int>("sampleRate");
    QTest::addColumn<int>("channels");
    QTest::addColumn<bool>("supported");

    QTest::newRow("48 kHz mono") << 48000 << 1 << true;
    QTest::newRow("44.1 kHz stereo") << 44100 << 2 << true;
    QTest::newRow("24 kHz mono (a headset in call mode)") << 24000 << 1 << true;
    QTest::newRow("16 kHz mono") << 16000 << 1 << true;
    QTest::newRow("8 kHz mono") << 8000 << 1 << true;
    QTest::newRow("192 kHz stereo") << 192000 << 2 << true;
    QTest::newRow("22.05 kHz: no whole 10 ms block") << 22050 << 1 << false;
    QTest::newRow("three channels") << 48000 << 3 << false;
    QTest::newRow("no channels") << 48000 << 0 << false;
    QTest::newRow("no rate") << 0 << 1 << false;
    QTest::newRow("384 kHz") << 384000 << 1 << false;
}

void EchoCancellerTests::supportedFormats() {
    QFETCH(int, sampleRate);
    QFETCH(int, channels);
    QFETCH(bool, supported);
    QCOMPARE(EchoCanceller::isSupportedFormat(sampleRate, channels), supported);
}

void EchoCancellerTests::farEndBlocks_data() {
    QTest::addColumn<int>("sampleRate");
    QTest::addColumn<int>("callbackFrames");

    QTest::newRow("48 kHz, 10 ms callbacks") << 48000 << 480;
    QTest::newRow("48 kHz, 256-frame callbacks") << 48000 << 256;
    QTest::newRow("48 kHz, 1024-frame callbacks") << 48000 << 1024;
    QTest::newRow("44.1 kHz, 441-frame callbacks") << 44100 << 441;
    QTest::newRow("44.1 kHz, 512-frame callbacks") << 44100 << 512;
}

void EchoCancellerTests::farEndBlocks() {
    QFETCH(int, sampleRate);
    QFETCH(int, callbackFrames);
    auto canceller = makeCanceller(RATE, 1, sampleRate, 2);
    if (!canceller) {
        QSKIP("no echo canceller library on this platform");
    }

    // one second of stereo output in callbacks of this size: exactly 100 blocks, whatever the callback's size
    Noise noise;
    std::vector<int16_t> callback(callbackFrames * 2);
    int framesLeft = sampleRate;
    while (framesLeft > 0) {
        const int frames = std::min(framesLeft, callbackFrames);
        for (int i = 0; i < frames * 2; i++) {
            callback[i] = noise.next(3000);
        }
        const std::vector<int16_t> before(callback.begin(), callback.begin() + frames * 2);
        canceller->processFarEnd(callback.data(), frames, 2, sampleRate);
        // what plays is never changed
        QVERIFY(std::equal(before.begin(), before.end(), callback.begin()));
        framesLeft -= frames;
    }
    QCOMPARE(canceller->farEndBlocks(), 100);
    QVERIFY(!canceller->hasFailed());
}

void EchoCancellerTests::farEndFormatChange() {
    auto canceller = makeCanceller();
    if (!canceller) {
        QSKIP("no echo canceller library on this platform");
    }
    std::vector<int16_t> samples(2 * RATE, 0);

    // half a block at 48 kHz, then the output changes to 44.1 kHz: the half block is dropped, not mixed into the new
    // format's first block
    canceller->processFarEnd(samples.data(), BLOCK / 2, 2, RATE);
    QCOMPARE(canceller->farEndBlocks(), 0);
    canceller->processFarEnd(samples.data(), 441 - 1, 2, 44100);
    QCOMPARE(canceller->farEndBlocks(), 0);
    canceller->processFarEnd(samples.data(), 1, 2, 44100);
    QCOMPARE(canceller->farEndBlocks(), 1);

    // a format it doesn't take is skipped, and the next good block still counts
    canceller->processFarEnd(samples.data(), 2205, 2, 22050);
    QCOMPARE(canceller->farEndBlocks(), 1);
    canceller->processFarEnd(samples.data(), 441, 2, 44100);
    QCOMPARE(canceller->farEndBlocks(), 2);
    QVERIFY(!canceller->hasFailed());
}

void EchoCancellerTests::nearEndOnlyTenMilliseconds() {
    auto canceller = makeCanceller();
    if (!canceller) {
        QSKIP("no echo canceller library on this platform");
    }
    Noise noise;
    std::vector<int16_t> block(BLOCK + 1);
    for (auto& sample : block) {
        sample = noise.next(3000);
    }
    const std::vector<int16_t> before = block;

    // one frame short or long, or a format it doesn't take: left exactly as the microphone gave it
    QVERIFY(!canceller->processNearEnd(block.data(), BLOCK - 1, 1, RATE));
    QVERIFY(!canceller->processNearEnd(block.data(), BLOCK + 1, 1, RATE));
    QVERIFY(!canceller->processNearEnd(block.data(), 2205, 1, 22050));
    QVERIFY(block == before);
    QCOMPARE(canceller->nearEndBlocks(), 0);

    QVERIFY(canceller->processNearEnd(block.data(), BLOCK, 1, RATE));
    QCOMPARE(canceller->nearEndBlocks(), 1);
    QVERIFY(!canceller->hasFailed());
}

void EchoCancellerTests::echoTakenOut_data() {
    QTest::addColumn<int>("micChannels");
    QTest::newRow("mono microphone") << 1;
    QTest::newRow("stereo microphone") << 2;
}

void EchoCancellerTests::echoTakenOut() {
    QFETCH(int, micChannels);
    auto canceller = makeCanceller(RATE, micChannels);
    if (!canceller) {
        QSKIP("no echo canceller library on this platform");
    }

    // The output plays noise; the microphone hears only its echo: the mono mix, half as loud (a stereo microphone's
    // right channel 0.4), 20 ms late (a room and a speaker). After 4 s to adapt, the next second's echo must be at least
    // 10 dB quieter than it came in. The per-block times are performance's line (a): means together under 0.5 ms.
    const int ECHO_DELAY_FRAMES = RATE / 50;
    const int ADAPT_BLOCKS = 400;
    const int MEASURE_BLOCKS = 100;
    Noise noise;
    std::vector<int16_t> played;  // mono mix of everything played, for the echo
    std::vector<int16_t> farBlock(BLOCK * 2);
    std::vector<int16_t> nearBlock(BLOCK * micChannels);
    double energyIn = 0.0;
    double energyOut = 0.0;

    for (int b = 0; b < ADAPT_BLOCKS + MEASURE_BLOCKS; b++) {
        for (int i = 0; i < BLOCK; i++) {
            const int16_t left = noise.next(6000);
            const int16_t right = noise.next(6000);
            farBlock[i * 2] = left;
            farBlock[i * 2 + 1] = right;
            played.push_back((int16_t)(((int)left + right) / 2));
        }
        canceller->processFarEnd(farBlock.data(), BLOCK, 2, RATE);

        const int start = b * BLOCK - ECHO_DELAY_FRAMES;
        for (int i = 0; i < BLOCK; i++) {
            const int at = start + i;
            const int echo = at >= 0 ? played[at] : 0;
            nearBlock[i * micChannels] = (int16_t)(echo / 2);
            if (micChannels == 2) {
                nearBlock[i * 2 + 1] = (int16_t)(echo * 2 / 5);
            }
        }
        const bool measuring = b >= ADAPT_BLOCKS;
        if (measuring) {
            energyIn += energy(nearBlock.data(), BLOCK * micChannels);
        }
        QVERIFY(canceller->processNearEnd(nearBlock.data(), BLOCK, micChannels, RATE));
        if (measuring) {
            energyOut += energy(nearBlock.data(), BLOCK * micChannels);
        }
    }

    const double reductionDb = 10.0 * std::log10(energyIn / std::max(energyOut, 1.0));
    qDebug() << micChannels << "channel microphone: echo taken out by" << reductionDb << "dB; output blocks mean" << canceller->farEndMeanMsecs()
             << "ms, slowest" << canceller->farEndSlowestMsecs() << "ms; microphone blocks mean"
             << canceller->nearEndMeanMsecs() << "ms, slowest" << canceller->nearEndSlowestMsecs() << "ms";
    QVERIFY2(reductionDb >= 10.0, qPrintable(QString("only %1 dB").arg(reductionDb)));
    QCOMPARE(canceller->farEndBlocks(), ADAPT_BLOCKS + MEASURE_BLOCKS);
    QCOMPARE(canceller->nearEndBlocks(), ADAPT_BLOCKS + MEASURE_BLOCKS);
    QVERIFY(!canceller->hasFailed());
}
