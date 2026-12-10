//
//  EchoCanceller.cpp
//  libraries/audio-client/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "EchoCanceller.h"

namespace {
const int MIN_SAMPLE_RATE = 8000;
const int MAX_SAMPLE_RATE = 192000;
const int MAX_CHANNELS = 2;
const int BLOCKS_PER_SECOND = 100;  // the library works in 10 ms blocks
}

double EchoCanceller::farEndMeanMsecs() const {
    const int blocks = farEndBlocks();
    return blocks > 0 ? _farEndTotalNsecs.load(std::memory_order_relaxed) / 1.0e6 / blocks : 0.0;
}

double EchoCanceller::nearEndMeanMsecs() const {
    const int blocks = nearEndBlocks();
    return blocks > 0 ? _nearEndTotalNsecs.load(std::memory_order_relaxed) / 1.0e6 / blocks : 0.0;
}

bool EchoCanceller::isSupportedFormat(int sampleRate, int numChannels) {
    return sampleRate >= MIN_SAMPLE_RATE && sampleRate <= MAX_SAMPLE_RATE && sampleRate % BLOCKS_PER_SECOND == 0 &&
        numChannels >= 1 && numChannels <= MAX_CHANNELS;
}

#if defined(DARKRIDE_ECHO_CANCELLER)

#include <algorithm>
#include <chrono>
#include <cstring>

#include <modules/audio_processing/include/audio_processing.h>

#include "AudioClientLogging.h"

static_assert(webrtc::AudioProcessing::kChunkSizeMs * BLOCKS_PER_SECOND == 1000, "the library's block is 10 ms");

namespace {
const int MAX_BLOCK_FRAMES = MAX_SAMPLE_RATE / BLOCKS_PER_SECOND;

// the time one library call took; each side's totals are written by its own callback only
using Clock = std::chrono::steady_clock;
void addTime(Clock::time_point start, std::atomic<int64_t>& total, std::atomic<int64_t>& slowest) {
    const int64_t nsecs = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    total.fetch_add(nsecs, std::memory_order_relaxed);
    if (nsecs > slowest.load(std::memory_order_relaxed)) {
        slowest.store(nsecs, std::memory_order_relaxed);
    }
}

// one log line for each format a side can't take (the key changes with the format), as the 2019 path does
bool isNewWarning(uint32_t& lastKey, int sampleRate, int numChannels, int numFrames) {
    // unsigned, so any rate or length a device gives shifts without overflow
    const uint32_t key = ((uint32_t)sampleRate << 8) ^ ((uint32_t)numChannels << 4) ^ ((uint32_t)numFrames << 12);
    if (key == lastKey) {
        return false;
    }
    lastKey = key;
    return true;
}
}

struct EchoCanceller::Private {
    rtc::scoped_refptr<webrtc::AudioProcessing> apm;

    // the far end's 10 ms block being filled: the output callback's alone
    int16_t farEndBlock[MAX_CHANNELS * MAX_BLOCK_FRAMES] {};
    int farEndFrames { 0 };
    int farEndSampleRate { 0 };
    int farEndChannels { 0 };
    uint32_t lastFarEndWarning { 0 };

    // the microphone callback's alone
    uint32_t lastNearEndWarning { 0 };
};

EchoCanceller::EchoCanceller() : _private(new Private()) {
}

EchoCanceller::~EchoCanceller() {
}

EchoCanceller* EchoCanceller::create(int nearSampleRate, int nearChannels, int farSampleRate, int farChannels) {
    const Clock::time_point start = Clock::now();
    std::unique_ptr<EchoCanceller> canceller(new EchoCanceller());
    canceller->_private->apm = webrtc::AudioProcessingBuilder().Create();
    webrtc::AudioProcessing* apm = canceller->_private->apm.get();
    if (!apm) {
        qCWarning(audioclient) << "Echo cancelling is off: the library didn't start.";
        return nullptr;
    }

    // as the 2019 path's configureWebrtc (AudioClient.cpp), on the library's newer echo canceller (AEC3); the high-pass
    // filter it needs is on through echo_canceller.enforce_high_pass_filtering. The residual echo detector is off:
    // it only feeds statistics, and nothing reads them. A stereo microphone (the stereo input setting) stays stereo;
    // the output is taken as its mono mix for the echo model.
    webrtc::AudioProcessing::Config config;
    config.pipeline.multi_channel_capture = true;
    config.pipeline.multi_channel_render = false;
    config.pre_amplifier.enabled = false;
    config.high_pass_filter.enabled = false;
    config.echo_canceller.enabled = true;
    config.echo_canceller.mobile_mode = false;
    config.noise_suppression.enabled = false;
    config.transient_suppression.enabled = false;
    config.voice_detection.enabled = false;
    config.gain_controller1.enabled = false;
    config.gain_controller2.enabled = false;
    config.residual_echo_detector.enabled = false;
    config.level_estimation.enabled = false;
    apm->ApplyConfig(config);

    // set up for today's formats now, so the first blocks don't: a format the output changes to later is set up on its
    // first block (a device switch)
    const bool nearOk = isSupportedFormat(nearSampleRate, nearChannels);
    const bool farOk = isSupportedFormat(farSampleRate, farChannels);
    if (nearOk) {
        const webrtc::StreamConfig nearConfig(nearSampleRate, nearChannels);
        const webrtc::StreamConfig farConfig = farOk ? webrtc::StreamConfig(farSampleRate, farChannels) : nearConfig;
        webrtc::ProcessingConfig processingConfig;
        processingConfig.input_stream() = nearConfig;
        processingConfig.output_stream() = nearConfig;
        processingConfig.reverse_input_stream() = farConfig;
        processingConfig.reverse_output_stream() = farConfig;
        const int error = apm->Initialize(processingConfig);
        if (error != webrtc::AudioProcessing::kNoError) {
            qCWarning(audioclient) << "Echo cancelling is off: the library couldn't set up for the microphone at"
                                   << nearSampleRate << "Hz," << nearChannels << "channels (error" << error << ").";
            return nullptr;
        }
    }

    const double setUpMsecs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count() / 1.0e3;
    qCDebug(audioclient) << "Echo cancelling on: microphone" << nearSampleRate << "Hz," << nearChannels
                         << "channels; output" << farSampleRate << "Hz," << farChannels << "channels; set up in"
                         << setUpMsecs << "ms.";
    return canceller.release();
}

void EchoCanceller::fail(const char* side, int error) {
    if (!_failed.exchange(true)) {
        qCWarning(audioclient) << "Echo cancelling is off for the rest of this run: the library's" << side
                               << "call returned error" << error << ".";
    }
}

void EchoCanceller::processFarEnd(const int16_t* samples, int numFrames, int numChannels, int sampleRate) {
    if (!samples || numFrames <= 0 || hasFailed()) {
        return;
    }
    Private& p = *_private;
    if (!isSupportedFormat(sampleRate, numChannels)) {
        if (isNewWarning(p.lastFarEndWarning, sampleRate, numChannels, 0)) {
            qCWarning(audioclient) << "Echo cancelling skips an output format it doesn't take:" << sampleRate << "Hz,"
                                   << numChannels << "channels.";
        }
        return;
    }
    if (sampleRate != p.farEndSampleRate || numChannels != p.farEndChannels) {
        // a new output format: the part-filled block was the old one's
        p.farEndSampleRate = sampleRate;
        p.farEndChannels = numChannels;
        p.farEndFrames = 0;
    }

    const int blockFrames = sampleRate / BLOCKS_PER_SECOND;
    const webrtc::StreamConfig farConfig(sampleRate, numChannels);
    while (numFrames > 0) {
        const int numFill = std::min(numFrames, blockFrames - p.farEndFrames);
        // interleaved: the block's write position counts samples, frames times channels
        memcpy(&p.farEndBlock[p.farEndFrames * numChannels], samples, numFill * numChannels * sizeof(int16_t));
        samples += numFill * numChannels;
        numFrames -= numFill;
        p.farEndFrames += numFill;

        if (p.farEndFrames == blockFrames) {
            p.farEndFrames = 0;
            // the block is the library's to read (and, unused, to write): what plays was copied out of it above
            const Clock::time_point start = Clock::now();
            const int error = p.apm->ProcessReverseStream(p.farEndBlock, farConfig, farConfig, p.farEndBlock);
            if (error != webrtc::AudioProcessing::kNoError) {
                fail("output", error);
                return;
            }
            addTime(start, _farEndTotalNsecs, _farEndSlowestNsecs);
            _farEndBlocks.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

bool EchoCanceller::processNearEnd(int16_t* samples, int numFrames, int numChannels, int sampleRate) {
    if (!samples || hasFailed()) {
        return false;
    }
    Private& p = *_private;
    if (!isSupportedFormat(sampleRate, numChannels) || numFrames != sampleRate / BLOCKS_PER_SECOND) {
        if (isNewWarning(p.lastNearEndWarning, sampleRate, numChannels, numFrames)) {
            qCWarning(audioclient) << "Echo cancelling skips microphone blocks it doesn't take:" << numFrames
                                   << "frames at" << sampleRate << "Hz," << numChannels << "channels (it takes 10 ms).";
        }
        return false;
    }

    const webrtc::StreamConfig nearConfig(sampleRate, numChannels);
    // in place; on an error the library writes nothing back, so the block is as the microphone gave it
    const Clock::time_point start = Clock::now();
    const int error = p.apm->ProcessStream(samples, nearConfig, nearConfig, samples);
    if (error != webrtc::AudioProcessing::kNoError) {
        fail("microphone", error);
        return false;
    }
    addTime(start, _nearEndTotalNsecs, _nearEndSlowestNsecs);
    _nearEndBlocks.fetch_add(1, std::memory_order_relaxed);
    return true;
}

#else // no echo canceller library here: a stand-in (Windows, Intel Macs and Linux use the 2019 library elsewhere)

struct EchoCanceller::Private {};

EchoCanceller::EchoCanceller() {
}

EchoCanceller::~EchoCanceller() {
}

EchoCanceller* EchoCanceller::create(int, int, int, int) {
    return nullptr;
}

void EchoCanceller::fail(const char*, int) {
    _failed.store(true);
}

void EchoCanceller::processFarEnd(const int16_t*, int, int, int) {
}

bool EchoCanceller::processNearEnd(int16_t*, int, int, int) {
    return false;
}

#endif // DARKRIDE_ECHO_CANCELLER
