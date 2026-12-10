//
//  EchoCanceller.h
//  libraries/audio-client/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_EchoCanceller_h
#define hifi_EchoCanceller_h

#include <atomic>
#include <cstdint>
#include <memory>

// Acoustic echo cancellation on Apple-chip Macs (audio, 2026-12-10, team/audio/ECHO-PLAN.md): removes the sound the
// speakers play (the far end: other people's voices, world sounds) from the microphone (the near end), so people on
// speakers don't hear themselves come back. It uses freedesktop's webrtc-audio-processing 1.1 and is private to
// AudioClient.cpp: shared/WebRTC.h and AudioClient.h stay as they are (Windows, Intel Macs and Linux keep the 2019
// library on its own path there). Everywhere else this file compiles to a stand-in whose create() returns nullptr.
//
// Threads: processFarEnd is called from the output callback and processNearEnd from the microphone's; each from one
// thread at a time. The library keeps its own lock for each side. Neither call allocates or waits on anything of the
// app's. The owner makes it when the microphone opens and deletes it only after both callbacks have stopped.
class EchoCanceller {
public:
    // nullptr where there is no library, or when the library can't start (one log line says why)
    static EchoCanceller* create(int nearSampleRate, int nearChannels, int farSampleRate, int farChannels);
    ~EchoCanceller();

    EchoCanceller(const EchoCanceller&) = delete;
    EchoCanceller& operator=(const EchoCanceller&) = delete;

    // The sound about to play, interleaved, any number of frames: copied into 10 ms blocks and passed on. The samples
    // themselves are not changed.
    void processFarEnd(const int16_t* samples, int numFrames, int numChannels, int sampleRate);

    // The microphone, interleaved, exactly 10 ms: the echo is taken out in place. Returns false, the samples as they
    // were, when the block's length or format isn't one it takes, or after an error.
    bool processNearEnd(int16_t* samples, int numFrames, int numChannels, int sampleRate);

    // A library error turns echo cancelling off for the rest of the run, with one log line.
    bool hasFailed() const { return _failed.load(std::memory_order_relaxed); }

    // the 10 ms blocks given to the library on each side, and the time the library took for them (for the unit tests
    // and the count AudioClient logs when it stops); read them after the callbacks have stopped
    int farEndBlocks() const { return _farEndBlocks.load(std::memory_order_relaxed); }
    int nearEndBlocks() const { return _nearEndBlocks.load(std::memory_order_relaxed); }
    double farEndMeanMsecs() const;
    double farEndSlowestMsecs() const { return _farEndSlowestNsecs.load(std::memory_order_relaxed) / 1.0e6; }
    double nearEndMeanMsecs() const;
    double nearEndSlowestMsecs() const { return _nearEndSlowestNsecs.load(std::memory_order_relaxed) / 1.0e6; }

    // the formats it takes: 8 to 192 kHz in whole 10 ms blocks (the rate a multiple of 100), one or two channels
    static bool isSupportedFormat(int sampleRate, int numChannels);

private:
    EchoCanceller();
    void fail(const char* side, int error);

    struct Private;
    std::unique_ptr<Private> _private;
    std::atomic<bool> _failed { false };
    std::atomic<int> _farEndBlocks { 0 };
    std::atomic<int> _nearEndBlocks { 0 };
    std::atomic<int64_t> _farEndTotalNsecs { 0 };
    std::atomic<int64_t> _farEndSlowestNsecs { 0 };
    std::atomic<int64_t> _nearEndTotalNsecs { 0 };
    std::atomic<int64_t> _nearEndSlowestNsecs { 0 };
};

#endif // hifi_EchoCanceller_h
