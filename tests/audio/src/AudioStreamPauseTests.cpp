//
//  AudioStreamPauseTests.cpp
//
//  Created by audio on 2026-11-15.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The received audio stream (InboundAudioStream, the jitter buffer) after a pause longer than its buffer, as #81's
//  run6 and run8 showed on Windows (11-15): unmuting opened a Bluetooth microphone on the audio client's thread, which
//  held that thread about a second, and on Qt 6 the output's reads and the received packets both wait for it. The
//  output's reads after the pause starved with a second since the last packet, the target grew to 106 frames on a
//  100-frame buffer, and the stream stayed starved, silent, until the 10 s reduction window let go: 5-10 s of hearing
//  nobody after each unmute. Now the target never grows past what the buffer can fill up to, and a pause the client
//  causes itself (expectLocalPause) isn't taken as network jitter at all.
//

#include "AudioStreamPauseTests.h"

#include <vector>

#include <AudioConstants.h>
#include <MixedProcessedAudioStream.h>
#include <plugins/CodecPlugin.h>
#include <ReceivedMessage.h>
#include <SharedUtil.h>
#include <udt/PacketHeaders.h>

QTEST_MAIN(AudioStreamPauseTests)

namespace {

const int FRAME_BYTES = AudioConstants::NETWORK_FRAME_BYTES_STEREO;
const int FRAME_SAMPLES = AudioConstants::NETWORK_FRAME_SAMPLES_STEREO;
const quint64 FRAME_USECS = AudioConstants::NETWORK_FRAME_USECS;

// #81 run8: the Bluetooth microphone's open held the thread 1.03-1.06 s
const int PAUSE_FRAMES = 106;
// reads the output makes when the thread is free again, before the queued packets are handled (Qt 6's sink refills
// its buffer); one is enough to starve
const int CATCH_UP_READS = 4;
// #81 run6: an unmute every 25 s; three pauses within the 50 s starve window
const int FRAMES_BETWEEN_PAUSES = 2000;
// in ClientThread's queue while it is held up: the stats tick, not a packet
const int STATS_TICK = -1;

// a decoder as Opus's: every packet gives one whole frame of sound, every lost frame one of silence
class TestDecoder : public Decoder {
public:
    void decode(const QByteArray& encodedBuffer, QByteArray& decodedBuffer) override { decodedBuffer.fill(1, FRAME_BYTES); }
    void lostFrame(QByteArray& decodedBuffer) override { decodedBuffer.fill(0, FRAME_BYTES); }
};

class TestCodec : public CodecPlugin {
public:
    const QString getName() const override { return "test"; }
    Encoder* createEncoder(int sampleRate, int numChannels) override { return nullptr; }
    Decoder* createDecoder(int sampleRate, int numChannels) override { return new TestDecoder(); }
    void releaseEncoder(Encoder* encoder) override {}
    void releaseDecoder(Decoder* decoder) override { delete static_cast<TestDecoder*>(decoder); }
};

// the client's stream of the mixer's sound (AudioClient's: 100 frames, a dynamic jitter buffer)
class TestStream : public MixedProcessedAudioStream {
public:
    TestStream() : MixedProcessedAudioStream(100) {
        outputFormatChanged(AudioConstants::SAMPLE_RATE, AudioConstants::STEREO);
        setupCodec(std::make_shared<TestCodec>(), "test", AudioConstants::STEREO);
        // what AudioClient::processReceivedSamples hands back: one frame at the output's rate (here the same)
        QObject::connect(this, &MixedProcessedAudioStream::processSamples,
                         [](const QByteArray& inputBuffer, QByteArray& outputBuffer) {
            outputBuffer = inputBuffer;
        });
    }

    // a MixedAudio packet as the audio mixer sends it: the sequence number, the codec's name, the encoded frame
    void receive(quint16 sequence) {
        const QByteArray codec("test");
        const quint32 codecSize = codec.size();
        QByteArray packet;
        packet.append(reinterpret_cast<const char*>(&sequence), sizeof(sequence));
        packet.append(reinterpret_cast<const char*>(&codecSize), sizeof(codecSize));
        packet.append(codec);
        packet.append(QByteArray(40, 1));
        ReceivedMessage message(packet, PacketType::MixedAudio, versionForPacketType(PacketType::MixedAudio),
                                HifiSockAddr());
        parseData(message);
    }
};

// the stream reads the time with usecTimestampNow(); this sets it to a simulated time, never back
void setClock(quint64 usecs) {
    if (usecs <= usecTimestampNow()) {
        return;
    }
    usecTimestampNowForceClockSkew(0);
    usecTimestampNowForceClockSkew((qint64)(usecs - usecTimestampNow()));
}

// the audio client's thread on Qt 6: the received packets (AudioClient::handleAudioDataPacket) and the output's reads
// (AudioOutputIODevice::readData, one frame each 10 ms, whatever is there) both run on it, and so does the stats tick
// the main thread queues to it once a second (ApplicationFrame: sendDownstreamAudioStatsPacket, perSecondCallback...)
class ClientThread {
public:
    TestStream stream;

    ClientThread() : _now(usecTimestampNow() + USECS_PER_SECOND) { setClock(_now); }

    // 10 ms: the packet due arrives, the output reads a frame. True if it read a packet's sound (not silence: a starved
    // stream gives nothing, an underrun a concealed frame)
    bool step() {
        advance();
        stream.receive(_nextSequence++);
        return read();
    }

    void steps(int count) {
        for (int i = 0; i < count; i++) {
            step();
        }
    }

    // the thread held up (opening a microphone): the packets due and the stats tick queue up, the output doesn't read
    void holdUp(int frames) {
        for (int i = 0; i < frames; i++) {
            advance(true);
            _queued.push_back(_nextSequence++);
        }
    }

    // the thread free again: the output catches up first, then what queued is handled in order
    void catchUp() {
        for (int i = 0; i < CATCH_UP_READS; i++) {
            read();
        }
        for (int event : _queued) {
            if (event == STATS_TICK) {
                stream.perSecondCallbackForUpdatingStats();
            } else {
                stream.receive((quint16)event);
            }
        }
        _queued.clear();
    }

    // steps until the output reads sound again, at most the limit
    int stepsUntilHeard(int limit) {
        int silent = 0;
        while (silent < limit && !step()) {
            silent++;
        }
        return silent;
    }

private:
    void advance(bool heldUp = false) {
        _now += FRAME_USECS;
        setClock(_now);
        if (++_frames % 100 == 0) {
            if (heldUp) {
                _queued.push_back(STATS_TICK);
            } else {
                stream.perSecondCallbackForUpdatingStats();
            }
        }
    }

    bool read() {
        if (stream.popSamples(FRAME_SAMPLES, false) != FRAME_SAMPLES) {
            return false;
        }
        int16_t sample = 0;
        AudioRingBuffer::ConstIterator lastPopOutput = stream.getLastPopOutput();
        lastPopOutput.readSamples(&sample, 1);
        return sample != 0;
    }

    quint64 _now;
    quint16 _nextSequence { 0 };
    int _frames { 0 };
    std::vector<int> _queued;  // packets' sequence numbers, and the stats tick
};

}

void AudioStreamPauseTests::cleanup() {
    usecTimestampNowForceClockSkew(0);
}

// any pause longer than the buffer (a stall on the network, #75, or on this computer): the stream plays again as soon
// as the packets are back. Before the cap, the third pause in 50 s grew the target to 107 frames on the 100-frame
// buffer, and the stream stayed silent until the reduction window let go of the gap (~10 s)
void AudioStreamPauseTests::pauseLongerThanTheBufferStillPlays() {
    ClientThread client;
    client.steps(1500);  // 15 s: the gap stats are on (after 1000 packets), the 10 s reduction window has run
    const int maxDesired = client.stream.getFrameCapacity() - InboundAudioStream::MAX_FRAMES_OVER_DESIRED - 1;

    for (int pause = 1; pause <= 3; pause++) {
        client.holdUp(PAUSE_FRAMES);
        client.catchUp();
        const int targetAfter = client.stream.getDesiredJitterBufferFrames();
        const int silent = client.stepsUntilHeard(3000);
        QVERIFY2(silent <= 1, qPrintable(QString("pause %1: silent for %2 ms after the packets came back (target %3)")
                                             .arg(pause).arg(silent * 10).arg(targetAfter)));
        QVERIFY2(targetAfter <= maxDesired, qPrintable(QString("pause %1: target %2 frames, the buffer can fill to %3")
                                                           .arg(pause).arg(targetAfter).arg(maxDesired)));
        client.steps(FRAMES_BETWEEN_PAUSES);
    }
}

// the pauses a microphone switch held the thread for (#81, Windows, a Bluetooth headset): the first open after a
// longer mute, and a reopen within a few seconds of the release (R4, 11-15: 56 ms, the headset still in its call
// mode). The short one is the case the jitter buffer would take as network jitter: under its 200 ms limit, three in
// the 50 s starve window would grow the target
void AudioStreamPauseTests::localPauseIsNotJitter_data() {
    QTest::addColumn<int>("pauseFrames");
    QTest::newRow("open 1.06 s") << PAUSE_FRAMES;
    QTest::newRow("reopen 60 ms") << 6;
}

// a pause the client says it causes (expectLocalPause, before a microphone switch): the target doesn't grow, the
// gap isn't measured, the backlog that queued up is cut back to the target, and the stream plays at once
void AudioStreamPauseTests::localPauseIsNotJitter() {
    QFETCH(int, pauseFrames);
    ClientThread client;
    client.steps(1500);
    // the steady link's gaps are 10 ms and a few microseconds: 1 or 2 frames
    const int MAX_STEADY_FRAMES = 2;
    const int desiredBefore = client.stream.getDesiredJitterBufferFrames();
    QVERIFY(desiredBefore <= MAX_STEADY_FRAMES);

    for (int pause = 1; pause <= 3; pause++) {
        client.stream.expectLocalPause();
        client.holdUp(pauseFrames);
        client.catchUp();
        QVERIFY(client.stream.getDesiredJitterBufferFrames() <= desiredBefore);
        // the second's packets that queued up are cut back (the voice doesn't run a second behind)
        QVERIFY2(client.stream.getFramesAvailable() <= desiredBefore + InboundAudioStream::MAX_FRAMES_OVER_DESIRED,
                 qPrintable(QString("pause %1: %2 frames buffered after the backlog")
                                .arg(pause).arg(client.stream.getFramesAvailable())));
        QCOMPARE(client.stepsUntilHeard(300), 0);
        client.steps(FRAMES_BETWEEN_PAUSES);
        // the 50 s gap window (the one a later starve grows the target from) holds the network's gaps, not the pause
        QVERIFY2(client.stream.getCalculatedJitterBufferFrames() <= MAX_STEADY_FRAMES,
                 qPrintable(QString("pause %1: the gap window says %2 frames")
                                .arg(pause).arg(client.stream.getCalculatedJitterBufferFrames())));
        QVERIFY(client.stream.getDesiredJitterBufferFrames() <= desiredBefore);
    }
}
