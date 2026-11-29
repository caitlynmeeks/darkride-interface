//
//  AudioJitterBufferTests.cpp
//
//  Created by audio on 2026-11-13.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The jitter buffer (InboundAudioStream) under packet loss: a lost packet is concealed once, and its missing 10 ms
//  is not read as network jitter. Before this, 2% loss held the buffer 3 frames up for good (the measuring kit's
//  series, 11-13: 28.5 ms to the sound card clean, 55.5 ms at 2% loss). Since LOSS-PLAN 1c (11-14): an underrun
//  conceals and keeps playing, a late packet is played (its concealed 10 ms becomes delay), and delay not needed for a
//  whole second is dropped. Since 1d (11-16): down to the target (at least 1 frame), and the second after an outage
//  doesn't grow the target, so a stall leaves the delay as it was before it.
//

#include "AudioJitterBufferTests.h"

#include <algorithm>
#include <climits>
#include <functional>
#include <vector>

#include <AudioConstants.h>
#include <MixedProcessedAudioStream.h>
#include <plugins/CodecPlugin.h>
#include <ReceivedMessage.h>
#include <SharedUtil.h>
#include <udt/PacketHeaders.h>

QTEST_MAIN(AudioJitterBufferTests)

namespace {

const int FRAME_BYTES = AudioConstants::NETWORK_FRAME_BYTES_STEREO;
const int FRAME_SAMPLES = AudioConstants::NETWORK_FRAME_SAMPLES_STEREO;
const qint64 FRAME_USECS = AudioConstants::NETWORK_FRAME_USECS;

// packets decoded, all streams (a late packet that is discarded is never decoded)
int decodes = 0;

// a decoder as Opus's: every packet and every lost frame gives one whole frame
class TestDecoder : public Decoder {
public:
    void decode(const QByteArray& encodedBuffer, QByteArray& decodedBuffer) override {
        decodes++;
        decodedBuffer.fill(1, FRAME_BYTES);
    }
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

// the client's stream of the mixer's sound, at the network's rate, with a dynamic jitter buffer (as AudioClient's)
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

    // the audio mixer's way: one whole frame each 10 ms (AudioMixerClientData, popFrames(1, true))
    int popFrame() { return popSamples(FRAME_SAMPLES, true); }

    int framesAvailable() const { return getSamplesAvailable() / FRAME_SAMPLES; }
};

// the stream reads the time with usecTimestampNow(); this sets it to a simulated time (real time moves a few
// microseconds between here and the read, well inside the test's half-millisecond margins). Never back, not even by
// those microseconds when two things happen at the same simulated time (a backlog landing at once): the stream's
// time-weighted average of frames available assumes a clock that only goes forward, as a real one does.
void setClock(quint64 usecs) {
    if (usecs <= usecTimestampNow()) {
        return;
    }
    usecTimestampNowForceClockSkew(0);
    usecTimestampNowForceClockSkew((qint64)(usecs - usecTimestampNow()));
}

}

void AudioJitterBufferTests::cleanup() {
    usecTimestampNowForceClockSkew(0);
}

void AudioJitterBufferTests::lostPacketConcealedOnce_data() {
    QTest::addColumn<int>("lost");
    QTest::addColumn<int>("underruns");
    QTest::addColumn<int>("framesAfter");

    // no underrun while waiting: the arrival conceals every lost packet, then adds its own frame (as before)
    QTest::newRow("1 lost, no underrun") << 1 << 0 << 2;
    QTest::newRow("3 lost, no underrun") << 3 << 0 << 4;
    // an underrun concealed (and played) the first lost packet: the arrival doesn't conceal it again (was one more
    // frame each, 10 ms of delay that stayed). Every underrun conceals and plays a frame: the stream keeps playing
    // (before 1b, a second underrun while refilling played nothing, so 3 lost after 2 underruns left 3 frames).
    QTest::newRow("1 lost, 1 underrun") << 1 << 1 << 1;
    QTest::newRow("2 lost, 1 underrun") << 2 << 1 << 2;
    QTest::newRow("3 lost, 2 underruns") << 3 << 2 << 2;
    // two underruns, one lost packet: the second concealed frame was the arriving packet's own 10 ms, played already.
    // It came late and is played (1c): its frame stays, 10 ms of delay until the level check finds it not needed (1b
    // discarded it, which turned every late packet into a concealment).
    QTest::newRow("1 lost, 2 underruns: late, played") << 1 << 2 << 1;
}

void AudioJitterBufferTests::lostPacketConcealedOnce() {
    QFETCH(int, lost);
    QFETCH(int, underruns);
    QFETCH(int, framesAfter);

    TestStream stream;
    stream.receive(0);
    QCOMPARE(stream.framesAvailable(), 1);
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
    QCOMPARE(stream.framesAvailable(), 0);

    for (int i = 0; i < underruns; i++) {
        stream.popFrame();
    }
    QCOMPARE(stream.framesAvailable(), 0);

    stream.receive((quint16)(1 + lost));
    QCOMPARE(stream.framesAvailable(), framesAfter);
}

// a little network jitter: each packet a half millisecond early or late (-, +, +, -), so gaps run 9 to 11 ms and the
// longest needs 2 frames (11 ms over 10 ms per frame, rounded up)
quint64 arrival(quint64 start, int sequence) {
    const int phase = sequence % 4;
    return start + sequence * FRAME_USECS + ((phase == 1 || phase == 2) ? 500 : -500);
}

// 2% loss with the audio mixer's 10 ms pops: each lost packet runs the buffer dry and is concealed there. The buffer
// ends as it was clean: the same target, no frame left over. Before, the second concealment left a frame over (10 ms
// more delay), and the lost packet's 21 ms gap (its neighbours early and late) read as 3 frames of jitter.
void AudioJitterBufferTests::lostPacketIsNotJitter() {
    TestStream stream;
    const quint64 start = usecTimestampNow() + 1000;   // after the stream was made: its clock never runs back
    const int CLEAN_PACKETS = 1248;   // past the stream's first 1000, whose gaps it ignores
    const int LOSSY_PACKETS = 3016;   // 30 s: many underruns, and several 10 s windows
    int cleanDesired = -1;

    for (int sequence = 0; sequence < CLEAN_PACKETS + LOSSY_PACKETS; sequence++) {
        // one in 52 (1.9%), each on a packet whose neighbours came early (before) and late (after)
        const bool lostPacket = sequence >= CLEAN_PACKETS && sequence % 52 == 25;
        if (!lostPacket) {
            setClock(arrival(start, sequence));
            stream.receive((quint16)sequence);
        }
        stream.popFrame();
        if (sequence % 100 == 99) {
            stream.perSecondCallbackForUpdatingStats();
        }
        if (sequence == CLEAN_PACKETS - 1) {
            cleanDesired = stream.getDesiredJitterBufferFrames();
            QCOMPARE(stream.framesAvailable(), 0);
        }
    }

    QCOMPARE(stream.getDesiredJitterBufferFrames(), cleanDesired);
    QCOMPARE(stream.framesAvailable(), 0);
    QVERIFY(stream.getAudioStreamStats()._starveCount >= 50);   // each lost packet ran it dry: the case under test
}

// a stall: the network holds packets for `ticks` of the mixer's 10 ms pops, then they all come at once, 5 ms later
static void stall(TestStream& stream, quint64 start, int& sequence, int ticks) {
    for (int i = 0; i < ticks; i++) {
        stream.popFrame();
    }
    setClock(start + (sequence + ticks) * FRAME_USECS + 5000);
    for (int i = 0; i <= ticks; i++) {
        stream.receive((quint16)(sequence + i));
    }
    stream.popFrame();
    sequence += ticks;
}

// a real stall is still absorbed: every 5 s the network holds three packets for 25 ms. The first stall runs the
// buffer dry for two ticks (concealed and played); its late packets are played, so the two concealed frames become
// 20 ms of margin. A one-off wait adds no lasting delay: the level check keeps the target + 1 of it (here the target
// is 0), so the next stall runs dry for one tick, and so the third, which is the third late wait in the window: the
// target grows, and the margin the late packets gave is kept from then on, so the later stalls pass without an
// underrun: 4 underruns in all. 1b discarded the late packets, so each stall ran dry until the target grew (6).
void AudioJitterBufferTests::stallStillGrowsTheBuffer() {
    TestStream stream;
    const quint64 start = usecTimestampNow() + 1000;   // after the stream was made: its clock never runs back

    for (int sequence = 0; sequence < 1200 + 3000; sequence++) {
        if (sequence >= 1200 && sequence % 500 == 0) {
            stall(stream, start, sequence, 2);
        } else {
            setClock(arrival(start, sequence));
            stream.receive((quint16)sequence);
            stream.popFrame();
        }
        if (sequence % 100 == 99) {   // never skipped: a stall starts on a whole second
            stream.perSecondCallbackForUpdatingStats();
        }
    }

    fprintf(stdout, "RESULT stalls of 25 ms every 5 s: %d underruns, %d concealed, %d late packets played, %d standing "
            "frames dropped, target %d, %d buffered\n", (int)stream.getAudioStreamStats()._starveCount,
            stream.getConcealedFrames(), stream.getLatePacketsPlayed(), stream.getStandingFramesDropped(),
            stream.getDesiredJitterBufferFrames(), stream.framesAvailable());
    fflush(stdout);
    QCOMPARE((int)stream.getAudioStreamStats()._starveCount, 4);
    QCOMPARE(stream.getConcealedFrames(), 4);
    QCOMPARE(stream.getLatePacketsPlayed(), 3);
    QCOMPARE(stream.getOutages(), 0);
    QVERIFY(stream.getDesiredJitterBufferFrames() >= 2);
    QVERIFY2(stream.framesAvailable() >= 2, qPrintable(QString("frames %1").arg(stream.framesAvailable())));
}

// stalls that outgrow the buffer still raise its target: holds of 2, 4 and 6 ticks, 5 s apart. The second runs dry
// again (two more underruns, four in the window), and the packets came late, not lost: the target grows.
void AudioJitterBufferTests::longerStallsRaiseTheTarget() {
    TestStream stream;
    const quint64 start = usecTimestampNow() + 1000;   // after the stream was made: its clock never runs back
    int stallTicks = 2;

    for (int sequence = 0; sequence < 1200 + 2000; sequence++) {
        if (sequence >= 1200 && sequence % 500 == 0) {
            stall(stream, start, sequence, stallTicks);
            stallTicks += 2;
        } else {
            setClock(arrival(start, sequence));
            stream.receive((quint16)sequence);
            stream.popFrame();
        }
        if (sequence % 100 == 99) {
            stream.perSecondCallbackForUpdatingStats();
        }
    }

    QVERIFY2(stream.getDesiredJitterBufferFrames() >= 3,
             qPrintable(QString("desired %1").arg(stream.getDesiredJitterBufferFrames())));
}

void AudioJitterBufferTests::longStall_data() {
    QTest::addColumn<int>("stallTicks");
    QTest::addColumn<bool>("delivered");
    QTest::addColumn<int>("times");
    QTest::addColumn<bool>("grows");

    // an outage (longer than the 200 ms the target may grow to): concealed, no growth, no lasting delay after
    QTest::newRow("2 s, held, then delivered at once") << 200 << true << 1 << false;
    QTest::newRow("2 s, dropped") << 200 << false << 1 << false;
    QTest::newRow("2 s, delivered, three times") << 200 << true << 3 << false;
    // jitter a buffer can bridge: late packets, again and again, grow the target (to the wait, under the cap); a
    // one-off doesn't, nor do lost packets
    QTest::newRow("150 ms, held, then delivered at once") << 15 << true << 1 << false;
    QTest::newRow("150 ms, delivered, three times") << 15 << true << 3 << true;
    QTest::newRow("150 ms, dropped, three times") << 15 << false << 3 << false;
}

// a long Wi-Fi stall on a clean link, after a short one (performance's case, 11-13). The target never passes 200 ms
// (20 frames); without that, waiting out a 2 s stall would set it to 2 s, more than the buffer holds. It is back
// within 2 frames of the clean link's in the 10 s window or sooner.
void AudioJitterBufferTests::longStall() {
    QFETCH(int, stallTicks);
    QFETCH(bool, delivered);
    QFETCH(int, times);
    QFETCH(bool, grows);

    TestStream stream;
    const quint64 start = usecTimestampNow() + 1000;   // after the stream was made: its clock never runs back
    int sequence = 0;
    auto tick = [&] {
        setClock(arrival(start, sequence));
        stream.receive((quint16)sequence);
        stream.popFrame();
        if (sequence % 100 == 99) {
            stream.perSecondCallbackForUpdatingStats();
        }
        sequence++;
    };

    while (sequence < 1200) {
        tick();
    }
    const int cleanDesired = stream.getDesiredJitterBufferFrames();
    stall(stream, start, sequence, 2);    // two underruns, absorbed after
    sequence++;
    while (sequence < 1500) {
        tick();
    }

    // the long stall, `times` times, 5 s apart: nothing for stallTicks ticks, then (if delivered) all of them at once
    int highestTarget = 0;
    for (int time = 0; time < times; time++) {
        if (time > 0) {
            const int next = sequence + 500;
            while (sequence < next) {
                tick();
            }
        }
        for (int i = 0; i < stallTicks; i++) {
            setClock(start + (sequence + i) * FRAME_USECS + 2000);   // the mixer's pops, 2 ms after each tick
            stream.popFrame();
            highestTarget = std::max(highestTarget, stream.getDesiredJitterBufferFrames());
            if ((sequence + i) % 100 == 99) {
                stream.perSecondCallbackForUpdatingStats();
            }
        }
        setClock(start + (sequence + stallTicks) * FRAME_USECS + 5000);
        if (delivered) {
            for (int i = 0; i <= stallTicks; i++) {
                stream.receive((quint16)(sequence + i));
            }
        } else {
            stream.receive((quint16)(sequence + stallTicks));
        }
        stream.popFrame();
        if ((sequence + stallTicks) % 100 == 99) {
            stream.perSecondCallbackForUpdatingStats();
        }
        sequence += stallTicks + 1;
    }

    const int afterStall = stream.getDesiredJitterBufferFrames();
    highestTarget = std::max(highestTarget, afterStall);
    QVERIFY2(highestTarget <= 20, qPrintable(QString("highest target %1 frames by the stall's end").arg(highestTarget)));
    if (grows) {
        QVERIFY2(afterStall > std::max(cleanDesired, 4), qPrintable(QString("target %1").arg(afterStall)));
    } else {
        QCOMPARE(afterStall, cleanDesired);
    }
    // each stall past 100 ms of concealment is an outage (one refill), whether its packets come late or never;
    // where the target grows (late waits of up to 200 ms, three in the window: the early 20 ms one counts), it covers
    // the stalls after, which are no outage then
    if (grows) {
        QVERIFY2(stream.getOutages() >= 1 && stream.getOutages() < times,
                 qPrintable(QString("outages %1").arg(stream.getOutages())));
    } else {
        QCOMPARE(stream.getOutages(), times);
    }

    // back down: the first second at which the target is within 2 frames of the clean link's (the longest clean gap,
    // 11 ms, needs 2). And no lasting delay: 2 s after the stall the buffer holds no more than the target + 1 (main's
    // flood trim leaves up to 10 frames over the target from the backlog; the level check sheds them within a second
    // or two; before 1b they stayed)
    int secondsToRecover = -1;
    for (int second = 1; second <= 20 && secondsToRecover < 0; second++) {
        for (int i = 0; i < 100; i++) {
            tick();
        }
        if (second == 2) {
            const int target = stream.getDesiredJitterBufferFrames();
            QVERIFY2(stream.framesAvailable() <= target + 1,
                     qPrintable(QString("frames %1, target %2, 2 s after").arg(stream.framesAvailable()).arg(target)));
        }
        highestTarget = std::max(highestTarget, stream.getDesiredJitterBufferFrames());
        if (stream.getDesiredJitterBufferFrames() <= std::max(cleanDesired, 2)) {
            secondsToRecover = second;
        }
    }
    fprintf(stdout, "RESULT stall %d ms x%d, %s: target %d frames right after (clean %d, highest %d), back within 2 "
            "frames after %d s\n",
          stallTicks * 10, times, delivered ? "delivered" : "dropped", afterStall, cleanDesired, highestTarget,
          secondsToRecover);
    fflush(stdout);
    QVERIFY2(highestTarget <= 20, qPrintable(QString("highest target %1 frames").arg(highestTarget)));
    QVERIFY(secondsToRecover >= 0 && secondsToRecover <= 12);
}

// 1b: an underrun conceals and the stream keeps playing; only 10 frames (100 ms) concealed in a row with nothing
// arriving is an outage, which stops and refills to the target (counted once, however long it lasts)
void AudioJitterBufferTests::underrunConcealsAndKeepsPlaying() {
    TestStream stream;
    stream.receive(0);
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);

    for (int i = 1; i <= 10; i++) {
        QCOMPARE(stream.popFrame(), FRAME_SAMPLES);   // a concealed frame, played
        QVERIFY(stream.lastPopSucceeded());
        QVERIFY(!stream.isStarved());
    }
    QCOMPARE(stream.getConcealedFrames(), 10);
    QCOMPARE(stream.getOutages(), 0);

    QCOMPARE(stream.popFrame(), 0);   // the 11th: an outage
    QVERIFY(!stream.lastPopSucceeded());
    QVERIFY(stream.isStarved());
    QCOMPARE(stream.getOutages(), 1);
    for (int i = 0; i < 5; i++) {
        QCOMPARE(stream.popFrame(), 0);
    }
    QCOMPARE(stream.getOutages(), 1);
    QCOMPARE(stream.getConcealedFrames(), 10);
    QCOMPARE(stream.getStarveCount(), 11);   // 10 concealed underruns and the outage, once

    // the next packets: late ones (their 10 ms was concealed), all played (1c); the first refills it
    const int decodesBefore = decodes;
    for (int sequence = 1; sequence <= 11; sequence++) {
        stream.receive((quint16)sequence);
    }
    QCOMPARE(decodes, decodesBefore + 11);
    QCOMPARE(stream.getLatePacketsPlayed(), 1);   // one late arrival paid off the whole run concealed ahead of it
    QCOMPARE(stream.framesAvailable(), 11);
    QVERIFY(!stream.isStarved());
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
}

// 1c: a late packet whose 10 ms was concealed and played is played all the same (decoded): the frames concealed ahead
// of it become delay (1b dropped it undecoded, which made every late packet a concealment)
void AudioJitterBufferTests::latePacketsPlayed() {
    TestStream stream;
    stream.receive(0);
    stream.popFrame();
    stream.popFrame();   // two underruns: packets 1 and 2's slots, concealed and played
    stream.popFrame();
    QCOMPARE(stream.getConcealedFrames(), 2);

    const int decodesBefore = decodes;
    stream.receive(1);
    stream.receive(2);
    stream.receive(3);
    QCOMPARE(decodes, decodesBefore + 3);
    QCOMPARE(stream.framesAvailable(), 3);   // 20 ms of delay added
    QCOMPARE(stream.getLatePacketsPlayed(), 1);
    QCOMPARE(stream.getConcealedFrames(), 2);
}

// 1d's counts for the kit (qa's question on 1c, 11-16): runs of 2 or more packets lost in a row, from the sequence
// numbers, beside runs of 2 or more frames concealed in a row in what plays, either way of concealing. A run the loss
// pattern didn't make shows as a concealed run with no lost run.
void AudioJitterBufferTests::concealmentRunsCounted() {
    TestStream stream;
    stream.receive(0);
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
    stream.receive(3);   // 1 and 2 lost: concealed at this arrival, a run of 2
    QCOMPARE(stream.getLostRuns(), 1);
    QCOMPARE(stream.getConcealedRuns(), 1);
    stream.receive(5);   // 4 lost: one frame, no run
    QCOMPARE(stream.getLostRuns(), 1);
    QCOMPARE(stream.getConcealedRuns(), 1);
    while (stream.framesAvailable() > 0) {
        QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
    }
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);   // two underruns in a row, concealed and played: a run of 2 that
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);   // no lost packets made
    QCOMPARE(stream.getConcealedFrames(), 2);
    QCOMPARE(stream.getConcealedRuns(), 2);
    QCOMPARE(stream.getLostRuns(), 1);
    stream.receive(6);   // late, played: a real frame ends the run
    QCOMPARE(stream.getLatePacketsPlayed(), 1);
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);   // one underrun: no run
    QCOMPARE(stream.getConcealedFrames(), 3);
    QCOMPARE(stream.getConcealedRuns(), 2);
}

void AudioJitterBufferTests::standingDelayDropped_data() {
    QTest::addColumn<int>("target");
    QTest::addColumn<int>("extra");
    QTest::addColumn<int>("dropped");
    // a buffer holding the target + `extra` frames before each pop all second (so one frame less after each): the
    // frames over the target after a pop go, oldest first, but never under 1 frame (1d; 1c kept the target + 1, so
    // the rows at a target of 1 or more dropped a frame less)
    QTest::newRow("target 1, 6 over") << 1 << 6 << 5;
    QTest::newRow("target 1, 1 over: kept") << 1 << 1 << 0;
    QTest::newRow("target 1, 2 over") << 1 << 2 << 1;
    QTest::newRow("target 1, 3 over") << 1 << 3 << 2;
    QTest::newRow("target 2, 1 over: kept") << 2 << 1 << 0;
    QTest::newRow("target 2, 2 over") << 2 << 2 << 1;
    QTest::newRow("target 0, 1 over: kept") << 0 << 1 << 0;
    QTest::newRow("target 0, 2 over: kept (never under 1 frame)") << 0 << 2 << 0;
    QTest::newRow("target 0, 4 over") << 0 << 4 << 2;
    QTest::newRow("target 3, 12 over (the flood trim cuts first)") << 3 << 12 << 1;
}

// 1c: the once-a-second level check, at the audio mixer's pops (a whole frame each 10 ms). The second is counted in
// samples popped: the drop comes with the 100th frame popped, not before. 1d: it keeps the target, at least 1 frame.
void AudioJitterBufferTests::standingDelayDropped() {
    QFETCH(int, target);
    QFETCH(int, extra);
    QFETCH(int, dropped);

    TestStream stream;
    stream.setDynamicJitterBufferEnabled(false);
    stream.setStaticJitterBufferFrames(target);
    int sequence = 0;
    for (; sequence < target + extra; sequence++) {
        stream.receive((quint16)sequence);   // arrived together: the target and the extra frames
    }
    // the flood trim (over the target + 10) cuts to the target + 1 at once, as main does (then the last arrives)
    const int start = stream.framesAvailable();
    if (extra <= 10) {
        QCOMPARE(start, target + extra);
        QCOMPARE(stream.getFloodFramesDropped(), 0);
    } else {
        QCOMPARE(start, target + 2);
        QVERIFY(stream.getFloodFramesDropped() > 0);
    }
    // a second of pops, a packet arriving after each: the level after a pop stays start - 1
    for (int pop = 0; pop < 99; pop++) {
        QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
        stream.receive((quint16)sequence++);
    }
    QCOMPARE(stream.getStandingFramesDropped(), 0);   // not before the second is up
    QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
    QCOMPARE(stream.getStandingFramesDropped(), dropped);
    QCOMPARE(stream.framesAvailable(), start - 1 - dropped);
    // the next second, nothing more: the lowest level is the target (at least 1) or less
    for (int pop = 0; pop < 100; pop++) {
        stream.receive((quint16)sequence++);
        QCOMPARE(stream.popFrame(), FRAME_SAMPLES);
    }
    QCOMPARE(stream.getStandingFramesDropped(), dropped);
}

void AudioJitterBufferTests::delayStep_data() {
    QTest::addColumn<int>("stepTicks");
    QTest::newRow("20 ms") << 2;
    QTest::newRow("50 ms") << 5;
    QTest::newRow("90 ms") << 9;
    QTest::newRow("150 ms (an outage first)") << 15;
}

// A lasting delay step (performance's case, 11-13): on a clean link the path gets longer and stays so (a satellite
// hand-over, a route change). Packets stop for the step's length, then come every 10 ms again, each that much later;
// no backlog comes to catch up with. The stream must follow it. Pass (performance's line): the first real frame plays
// within the step's length + 100 ms, and no underrun after it. 1c follows any step by itself: the late packet is
// played and the frames concealed ahead of it are the added delay.
void AudioJitterBufferTests::delayStep() {
    QFETCH(int, stepTicks);

    TestStream stream;
    const quint64 start = usecTimestampNow() + 1000;   // after the stream was made: its clock never runs back
    const int STEP_AT = 1200;   // past the stream's first 1000 packets, whose gaps it ignores
    const int TICKS = STEP_AT + 600;
    int sequence = 0;
    int firstRealTick = -1;
    int target = -1;
    int starvesAfterIt = -1;

    for (int tick = 0; tick < TICKS; tick++) {
        // packet n arrives at tick n, and from STEP_AT on at tick n + stepTicks; the audio mixer's pop 1 ms later
        while ((sequence < STEP_AT ? sequence : sequence + stepTicks) == tick) {
            setClock(start + tick * FRAME_USECS);
            stream.receive((quint16)sequence++);
        }
        setClock(start + tick * FRAME_USECS + 1000);
        if (tick == STEP_AT) {
            target = stream.getDesiredJitterBufferFrames();
        }
        const bool popped = stream.popFrame() > 0;
        AudioRingBuffer::ConstIterator output = stream.getLastPopOutput();
        // the test decoder's real frames are all 1 bytes, its concealed ones 0
        const bool real = popped && !output.isNull() && *output != 0;
        if (tick >= STEP_AT && firstRealTick < 0 && real) {
            firstRealTick = tick;
            starvesAfterIt = stream.getStarveCount();
        }
        if (tick % 100 == 99) {
            stream.perSecondCallbackForUpdatingStats();
        }
    }

    const int backMs = firstRealTick < 0 ? -1 : (firstRealTick - STEP_AT) * 10;
    fprintf(stdout, "RESULT step %d ms (target %d): first real frame after %d ms, %d late packets played, %d frames "
            "concealed, %d outages, %d standing frames dropped, target %d at the end, %d underruns after the first "
            "real frame\n",
          stepTicks * 10, target, backMs, stream.getLatePacketsPlayed(), stream.getConcealedFrames(),
          stream.getOutages(), stream.getStandingFramesDropped(), stream.getDesiredJitterBufferFrames(),
          stream.getStarveCount() - starvesAfterIt);
    fflush(stdout);
    QVERIFY2(firstRealTick >= 0, "no real frame after the step");
    QVERIFY2(backMs <= stepTicks * 10 + 100, qPrintable(QString("first real frame after %1 ms").arg(backMs)));
    QCOMPARE(stream.getLatePacketsPlayed(), 1);
    QCOMPARE(stream.getStarveCount(), starvesAfterIt);   // none after it
}

// 1c's tests: the app's and the audio mixer's side of the link. Arrivals as the app sees them from the audio mixer: a
// little jitter, and every fiftieth packet 9 ms late with the ones behind it waiting in order, so the longest gap in
// 10 s is about 20 ms (the kit's runs, 11-13: framesDesired 2 on a clean link).
static quint64 appArrival(quint64 start, int sequence) {
    return start + sequence * FRAME_USECS + 1000 + (sequence % 3) * 300 + (sequence % 50 == 17 ? 9000 : 0);
}

// a calm link where a packet is a hair late now and then: a little jitter, and one packet in 437 2 ms late. The case
// where a level check down to a target of 0 churns (performance's read of 1c, item 1): emptied at the worst moment of
// a second, the next hair-late packet is an underrun, concealed and added back, then cut again.
static quint64 calmArrival(quint64 start, int sequence) {
    return start + sequence * FRAME_USECS + 1000 + (sequence % 3) * 100 + (sequence % 437 == 200 ? 2000 : 0);
}

namespace {
enum Pops { APP_POPS, MIXER_POPS };

// the first sample of the last pop (the test decoder writes 1s for a real frame, 0s for a concealed one)
int16_t firstSample(const TestStream& stream) {
    AudioRingBuffer::ConstIterator output = stream.getLastPopOutput();
    return output.isNull() ? 0 : *output;
}

// The pops, up to each arrival, and the once-a-second stats call.
// The app's (AudioClient readData, popSamples(n, false)): Qt's output fills its buffer a period at a time, 512 frames
// at 48 kHz (10.67 ms; at the stream's 24 kHz here, 512 samples stereo), and reads on until the period is full:
// readData returns a short read when the stream runs low, and Qt's next read finds it empty, which is an underrun,
// concealed. Only a read of nothing (the stream refilling after an outage) ends the period: readData writes silence.
// The audio mixer's: a whole frame each 10 ms (popFrames(1, true)), 2 ms after the frame's tick.
struct Run {
    TestStream stream;
    Pops pops { APP_POPS };
    const quint64 start { usecTimestampNow() + 1000 };   // after the stream was made: its clock never runs back
    quint64 popsDone { 0 };
    quint64 nextSecond { start + USECS_PER_SECOND };
    quint64 lastArrival { 0 };
    int lowestInSecond { INT_MAX };   // frames, after a period's reads (the app) or a pop (the mixer)
    // when real sound (not concealment, not silence) first played after each of these times (a stall's end)
    std::vector<quint64> watchFrom;
    std::vector<quint64> firstRealAfter;
    std::function<void(int lowestInSecond)> onSecond;

    static const int PERIOD_SAMPLES = 256 * AudioConstants::STEREO;

    quint64 popTime(quint64 n) const {
        return pops == MIXER_POPS ? start + 3000 + n * FRAME_USECS
                                  : start + 3000 + n * 256 * USECS_PER_SECOND / AudioConstants::SAMPLE_RATE;
    }

    void pop() {
        bool real = false;
        if (pops == MIXER_POPS) {
            real = stream.popFrame() > 0 && firstSample(stream) != 0;
        } else {
            int filled = 0;
            while (filled < PERIOD_SAMPLES) {
                const int got = stream.popSamples(PERIOD_SAMPLES - filled, false);
                if (got == 0) {
                    break;
                }
                real = real || firstSample(stream) != 0;   // the test decoder's real frames are 1s
                filled += got;
            }
        }
        if (real) {
            const quint64 now = usecTimestampNow();
            for (size_t i = 0; i < watchFrom.size(); i++) {
                if (firstRealAfter[i] == 0 && now >= watchFrom[i]) {
                    firstRealAfter[i] = now;
                }
            }
        }
        lowestInSecond = std::min(lowestInSecond, stream.framesAvailable());
    }

    void runTo(quint64 until) {
        while (std::min(popTime(popsDone), nextSecond) <= until) {
            if (popTime(popsDone) <= nextSecond) {
                setClock(popTime(popsDone));
                pop();
                popsDone++;
            } else {
                setClock(nextSecond);
                stream.perSecondCallbackForUpdatingStats();
                if (onSecond) {
                    onSecond(lowestInSecond);
                }
                lowestInSecond = INT_MAX;
                nextSecond += USECS_PER_SECOND;
            }
        }
    }

    // a packet lands at `at`, or after the one before it if that came later (in order)
    void arrive(quint64 at, int sequence) {
        at = std::max(at, lastArrival);
        runTo(at);
        setClock(at);
        stream.receive((quint16)sequence);
        lastArrival = at;
    }
};
}

void AudioJitterBufferTests::stallAsTheKnobDeliversIt_data() {
    QTest::addColumn<int>("pops");
    QTest::addColumn<int>("held");
    QTest::addColumn<int>("stalls");
    QTest::addColumn<int>("stallEvery");     // packets from one stall's start to the next (100 a second)
    QTest::addColumn<int>("lateBefore");     // a clean link's underruns before the first stall: packets 45 ms late
    QTest::addColumn<int>("firstStallAt");   // packets; at 6000 (60 s) the stream's first underruns are out of the
                                             // 50 s window, so only the late packets are in it
    for (int held = 1; held <= 10; held++) {
        QTest::newRow(qPrintable(QString("app, %1 held").arg(held))) << (int)APP_POPS << held << 1 << 1000 << 0 << 1500;
    }
    for (int held = 1; held <= 10; held += 3) {
        QTest::newRow(qPrintable(QString("mixer, %1 held").arg(held)))
            << (int)MIXER_POPS << held << 1 << 1000 << 0 << 1500;
    }
    QTest::newRow("app, 5 held, twice") << (int)APP_POPS << 5 << 2 << 1000 << 0 << 1500;
    QTest::newRow("mixer, 5 held, twice") << (int)MIXER_POPS << 5 << 2 << 1000 << 0 << 1500;
    // the kit's stall row (three, 7 s apart) and qa's stall-6 row (LOSS-PLAN 1d)
    QTest::newRow("app, 5 held, 3 times 7 s apart") << (int)APP_POPS << 5 << 3 << 700 << 0 << 1500;
    QTest::newRow("app, 5 held, 6 times 7 s apart") << (int)APP_POPS << 5 << 6 << 700 << 0 << 1500;
    QTest::newRow("mixer, 5 held, 6 times 7 s apart") << (int)MIXER_POPS << 5 << 6 << 700 << 0 << 1500;
    // one or two underruns of a clean link before the stall, and its tail's the third in 50 s: on 1c that raised the
    // target (the kit's one-stall row, 11-16: 0 -> 2), and the delay kept rose with it
    for (int late = 1; late <= 2; late++) {
        QTest::newRow(qPrintable(QString("app, 5 held, %1 late before").arg(late)))
            << (int)APP_POPS << 5 << 1 << 1000 << late << 6000;
        QTest::newRow(qPrintable(QString("mixer, 5 held, %1 late before").arg(late)))
            << (int)MIXER_POPS << 5 << 1 << 1000 << late << 6000;
        QTest::newRow(qPrintable(QString("app, 5 held, 6 times 7 s apart, %1 late before").arg(late)))
            << (int)APP_POPS << 5 << 6 << 700 << late << 6000;
    }
}

// The packets a test sends, stalled as the networking test knob delivers a stall (TIVOLI_PACKET_DELAY_MS=2000 with a
// 50 ms TIVOLI_PACKET_DELAY_WINDOW, Socket.cpp releaseHeldForTest): the `held` packets of the window are each held 2 s,
// so they come out 10 ms apart; the ~200 queued behind them come out at once with the last. Packets in `late` come
// 45 ms late (the ones behind wait in order): an underrun even over the frame or two of margin an earlier late packet
// leaves (at 25 ms, the audio mixer's pops rode out the second one on the first one's margin: no wait, no growth).
namespace {
struct KnobStalls {
    const Run& run;
    int held;
    std::vector<int> stallAt;   // the first held packet of each stall
    std::vector<int> late;
    static constexpr quint64 HOLD_USECS = 2 * USECS_PER_SECOND;
    static constexpr quint64 LATE_USECS = 45000;

    quint64 holdStart(size_t stall) const { return appArrival(run.start, stallAt[stall]); }
    quint64 releaseOf(size_t stall) const { return appArrival(run.start, stallAt[stall] + held - 1) + HOLD_USECS; }
    quint64 arrivalOf(int sequence) const {
        quint64 at = appArrival(run.start, sequence);
        if (std::find(late.begin(), late.end(), sequence) != late.end()) {
            at += LATE_USECS;
        }
        for (size_t stall = 0; stall < stallAt.size(); stall++) {
            if (sequence >= stallAt[stall] && sequence < stallAt[stall] + held) {
                at += HOLD_USECS;
            } else if (sequence >= stallAt[stall] && at < releaseOf(stall)) {
                at = releaseOf(stall);
            }
        }
        return at;
    }
};
}

// 1c: a 2 s stall as the knob delivers it. 1b read the paced head as a delay step, its backlog trim ended before the
// backlog came, and main's flood trim (over target + 10, cut to target + 1) left up to 10 frames for good (the kit's
// one-stall row, 11-13 18:53: target 2, 9-11 buffered to the end). The rows hold 1 to 10 packets, so every leftover
// comes up. 1d: on 1c a stall still left 2-3 frames more than before it (the kit's rerun, 11-16: +23 to +32 ms): an
// underrun in the stall's tail was the third in 50 s, the target rose 0 -> 2, and the flood trim and the level check
// both kept the target + 1. Pass (LOSS-PLAN 1d, qa and performance): after each stall, in the first whole second
// that ends 2 s or more after its backlog, the buffer's lowest level is within 1 frame of the last whole second's
// before the first stall, and within 1 frame of the first stall's (no adding up, qa's stall-6 line); the target
// hasn't risen; one outage a stall; every packet that lands is decoded; real sound again within 100 ms of the
// backlog.
void AudioJitterBufferTests::stallAsTheKnobDeliversIt() {
    QFETCH(int, pops);
    QFETCH(int, held);
    QFETCH(int, stalls);
    QFETCH(int, stallEvery);
    QFETCH(int, lateBefore);
    QFETCH(int, firstStallAt);

    Run run;
    run.pops = (Pops)pops;
    KnobStalls knob { run, held, {}, {} };
    for (int stall = 0; stall < stalls; stall++) {
        knob.stallAt.push_back(firstStallAt + stall * stallEvery);
        run.watchFrom.push_back(knob.holdStart(stall) + KnobStalls::HOLD_USECS);   // the first held packet lands
        run.firstRealAfter.push_back(0);
    }
    // the clean link's late packets: 9 s and 5 s before the first stall. 4 s apart, so each is its own wait: the level
    // check sheds what a late packet added at the second whole second after it, and a second late packet 1.5 s after
    // the first rode on those frames at the audio mixer's pops (no underrun, no wait). Both shed before the last second
    // before the stall.
    if (lateBefore >= 1) {
        knob.late.push_back(firstStallAt - 900);
    }
    if (lateBefore >= 2) {
        knob.late.push_back(firstStallAt - 500);
    }

    int lowestBefore = -1;
    int targetBefore = -1;
    std::vector<int> lowestAfter(stalls, -1);
    int targetAfter = -1;
    run.onSecond = [&](int lowest) {
        const quint64 now = usecTimestampNow();
        if (now <= knob.holdStart(0)) {
            lowestBefore = lowest;
            targetBefore = run.stream.getDesiredJitterBufferFrames();
        }
        for (int stall = 0; stall < stalls; stall++) {
            if (lowestAfter[stall] < 0 && now >= knob.releaseOf(stall) + 2 * USECS_PER_SECOND) {
                lowestAfter[stall] = lowest;
                if (stall == stalls - 1) {
                    targetAfter = run.stream.getDesiredJitterBufferFrames();
                }
            }
        }
    };

    const int decodesBefore = decodes;
    int received = 0;
    for (int sequence = 0; lowestAfter[stalls - 1] < 0 && sequence < knob.stallAt.back() + 800; sequence++) {
        run.arrive(knob.arrivalOf(sequence), sequence);
        received++;
    }
    // from the stall's end (its first held packet landing) to real sound again, the longest of the stalls
    qint64 worstSilenceMs = 0;
    for (int stall = 0; stall < stalls; stall++) {
        worstSilenceMs = std::max(worstSilenceMs, run.firstRealAfter[stall] == 0 ? (qint64)-1
                                  : (qint64)(run.firstRealAfter[stall] - run.watchFrom[stall]) / 1000);
    }
    QString after;
    for (int stall = 0; stall < stalls; stall++) {
        after += QString(" %1").arg(lowestAfter[stall]);
    }

    fprintf(stdout, "RESULT knob stall, %s pops, %d held, %d stall(s) %d ms apart, %d late before: lowest level %d "
            "frames in the last second before (target %d), after each stall:%s (target %d); %d of %d packets decoded, "
            "%d outages, %d late packets played, %d standing frames dropped, %d flood frames cut, %d frames concealed, "
            "%d underruns; real sound again %lld ms after the stall's end (the longest)\n",
            pops == MIXER_POPS ? "mixer" : "app", held, stalls, stallEvery * 10, lateBefore, lowestBefore,
            targetBefore, qPrintable(after), targetAfter, decodes - decodesBefore, received, run.stream.getOutages(),
            run.stream.getLatePacketsPlayed(), run.stream.getStandingFramesDropped(),
            run.stream.getFloodFramesDropped(), run.stream.getConcealedFrames(), run.stream.getStarveCount(),
            (long long)worstSilenceMs);
    fflush(stdout);
    QVERIFY2(worstSilenceMs >= 0 && worstSilenceMs <= 100, qPrintable(QString("real sound again after %1 ms")
                                                                      .arg(worstSilenceMs)));
    QVERIFY2(lowestBefore >= 0, "no second measured before the first stall");
    for (int stall = 0; stall < stalls; stall++) {
        QVERIFY2(lowestAfter[stall] >= 0 && lowestAfter[stall] <= lowestBefore + 1,
                 qPrintable(QString("after stall %1: lowest level %2, before %3").arg(stall + 1)
                            .arg(lowestAfter[stall]).arg(lowestBefore)));
        QVERIFY2(lowestAfter[stall] <= lowestAfter[0] + 1,
                 qPrintable(QString("after stall %1: lowest level %2, after the first %3").arg(stall + 1)
                            .arg(lowestAfter[stall]).arg(lowestAfter[0])));
    }
    QVERIFY2(targetAfter <= targetBefore, qPrintable(QString("target %1 after, %2 before").arg(targetAfter)
                                                     .arg(targetBefore)));
    QCOMPARE(run.stream.getOutages(), stalls);
    QCOMPARE(decodes - decodesBefore, received);
}

void AudioJitterBufferTests::lateWaitAfterAnOutage_data() {
    QTest::addColumn<int>("pops");
    QTest::addColumn<int>("lateAfterMs");   // a clean link's late packet, this long after the stall's backlog
    QTest::addColumn<bool>("grows");
    QTest::newRow("app, 300 ms after: the outage's tail") << (int)APP_POPS << 300 << false;
    QTest::newRow("app, 3 s after: jitter") << (int)APP_POPS << 3000 << true;
    QTest::newRow("mixer, 300 ms after: the outage's tail") << (int)MIXER_POPS << 300 << false;
    QTest::newRow("mixer, 3 s after: jitter") << (int)MIXER_POPS << 3000 << true;
}

// 1d's tail rule has an edge: two late packets of a clean link in 50 s, a 2 s stall, then a third late packet. In the
// second after the outage it is the outage's tail and doesn't grow the target; 3 s after, it is jitter again, and the
// third wait in 50 s grows the target as before (a bigger buffer would have covered it).
void AudioJitterBufferTests::lateWaitAfterAnOutage() {
    QFETCH(int, pops);
    QFETCH(int, lateAfterMs);
    QFETCH(bool, grows);

    Run run;
    run.pops = (Pops)pops;
    const int STALL_AT = 6000;   // the stream's first underruns are out of the 50 s window by then
    const int HELD = 5;
    KnobStalls knob { run, HELD, { STALL_AT }, { STALL_AT - 900, STALL_AT - 500 } };   // 4 s apart: see above
    // the packet due about lateAfterMs after the backlog lands (the backlog is the ~200 queued in the 2 s hold)
    const int lateSequence = STALL_AT + HELD + 200 + lateAfterMs / 10;
    knob.late.push_back(lateSequence);
    const quint64 measureAt = appArrival(run.start, lateSequence) + KnobStalls::LATE_USECS + 2 * USECS_PER_SECOND;

    int targetBefore = -1;
    int targetAfter = -1;
    run.onSecond = [&](int) {
        const quint64 now = usecTimestampNow();
        if (now <= knob.holdStart(0)) {
            targetBefore = run.stream.getDesiredJitterBufferFrames();
        }
        if (targetAfter < 0 && now >= measureAt) {
            targetAfter = run.stream.getDesiredJitterBufferFrames();
        }
    };
    for (int sequence = 0; targetAfter < 0 && sequence < lateSequence + 600; sequence++) {
        run.arrive(knob.arrivalOf(sequence), sequence);
    }

    fprintf(stdout, "RESULT a late packet %d ms after a 2 s stall, %s pops, two late before: target %d before the "
            "stall, %d after the late packet; %d underruns, %d outages, %d late packets played\n",
            lateAfterMs, pops == MIXER_POPS ? "mixer" : "app", targetBefore, targetAfter,
            run.stream.getStarveCount(), run.stream.getOutages(), run.stream.getLatePacketsPlayed());
    fflush(stdout);
    QVERIFY2(targetBefore >= 0 && targetAfter >= 0, "the target not measured");
    QCOMPARE(run.stream.getOutages(), 1);
    if (grows) {
        QVERIFY2(targetAfter > targetBefore, qPrintable(QString("target %1 after, %2 before").arg(targetAfter)
                                                        .arg(targetBefore)));
    } else {
        QVERIFY2(targetAfter <= targetBefore, qPrintable(QString("target %1 after, %2 before").arg(targetAfter)
                                                         .arg(targetBefore)));
    }
}

void AudioJitterBufferTests::steadyLink_data() {
    QTest::addColumn<int>("pops");
    QTest::addColumn<bool>("calm");
    QTest::addColumn<int>("target");   // -1: dynamic, as the app and the audio mixer run
    QTest::addColumn<int>("lossPercent");
    QTest::newRow("app, dynamic, clean") << (int)APP_POPS << false << -1 << 0;
    QTest::newRow("app, dynamic, 5% loss") << (int)APP_POPS << false << -1 << 5;
    QTest::newRow("app, target 2, clean") << (int)APP_POPS << false << 2 << 0;
    QTest::newRow("app, target 0, a hair late") << (int)APP_POPS << true << 0 << 0;
    QTest::newRow("app, target 0, a hair late, 5% loss") << (int)APP_POPS << true << 0 << 5;
    QTest::newRow("app, dynamic, a hair late") << (int)APP_POPS << true << -1 << 0;
    QTest::newRow("mixer, target 0, a hair late") << (int)MIXER_POPS << true << 0 << 0;
    QTest::newRow("mixer, target 0, a hair late, 5% loss") << (int)MIXER_POPS << true << 0 << 5;
    QTest::newRow("mixer, dynamic, a hair late") << (int)MIXER_POPS << true << -1 << 0;
    QTest::newRow("mixer, target 2, clean") << (int)MIXER_POPS << false << 2 << 0;
    QTest::newRow("mixer, dynamic, 5% loss") << (int)MIXER_POPS << false << -1 << 5;
    // 1d keeps the target itself (at least 1 frame), not the target + 1: one frame less held at a target of 1 or more,
    // so these must not churn either (performance's read of 1d, 11-16)
    QTest::newRow("app, target 1, clean") << (int)APP_POPS << false << 1 << 0;
    QTest::newRow("app, target 1, a hair late") << (int)APP_POPS << true << 1 << 0;
    QTest::newRow("app, target 2, a hair late") << (int)APP_POPS << true << 2 << 0;
    QTest::newRow("app, target 1, 5% loss") << (int)APP_POPS << false << 1 << 5;
    QTest::newRow("mixer, target 1, clean") << (int)MIXER_POPS << false << 1 << 0;
    QTest::newRow("mixer, target 1, a hair late") << (int)MIXER_POPS << true << 1 << 0;
    QTest::newRow("mixer, target 2, a hair late") << (int)MIXER_POPS << true << 2 << 0;
    QTest::newRow("mixer, target 1, 5% loss") << (int)MIXER_POPS << false << 1 << 5;
}

// 1c on a steady link, at the app's pops and the audio mixer's, at targets 0 and 2 and the dynamic one. 1b concealed
// 10 ms whenever the buffer ran dry just before a packet landed, then discarded the real packet as late, again and
// again (the kit's source-loss-5 row, 11-13: ~40 concealed and ~40 discarded a 10 s at a listener on a clean link).
// Pass, over 60 s after 10 s to settle (qa's note 2 and performance's item 1): every packet that lands is decoded;
// standing-delay drops at most 1 frame a minute (no churn of drop, underrun, conceal); underruns concealed at most 2 a
// minute more than the packets lost; the buffer's lowest level in each of the last 10 s within the target + 1.
void AudioJitterBufferTests::steadyLink() {
    QFETCH(int, pops);
    QFETCH(bool, calm);
    QFETCH(int, target);
    QFETCH(int, lossPercent);

    Run run;
    run.pops = (Pops)pops;
    if (target >= 0) {
        run.stream.setDynamicJitterBufferEnabled(false);
        run.stream.setStaticJitterBufferFrames(target);
    }
    const int PACKETS = 7000;
    const int COUNT_FROM = 1000;
    // the same packets lost every run: one in twenty at 5%, its place shifting so no pattern lines up with the pops
    auto lost = [&](int sequence) {
        return lossPercent > 0 && sequence >= COUNT_FROM && (sequence * 7 + sequence / 20) % (100 / lossPercent) == 0;
    };
    int worstOverTarget = INT_MIN;
    int sequence = 0;
    run.onSecond = [&](int lowest) {
        if (sequence >= PACKETS - 1000) {
            worstOverTarget = std::max(worstOverTarget, lowest - run.stream.getDesiredJitterBufferFrames());
        }
    };

    int lostCount = 0;
    int received = 0;
    int decodesAtCount = 0;
    int concealedAtCount = 0;
    int droppedAtCount = 0;
    for (; sequence < PACKETS; sequence++) {
        if (sequence == COUNT_FROM) {
            decodesAtCount = decodes;
            concealedAtCount = run.stream.getConcealedFrames();
            droppedAtCount = run.stream.getStandingFramesDropped();
        }
        if (lost(sequence)) {
            lostCount++;
            continue;
        }
        run.arrive(calm ? calmArrival(run.start, sequence) : appArrival(run.start, sequence), sequence);
        if (sequence >= COUNT_FROM) {
            received++;
        }
    }

    const int decoded = decodes - decodesAtCount;
    const int concealed = run.stream.getConcealedFrames() - concealedAtCount;
    const int dropped = run.stream.getStandingFramesDropped() - droppedAtCount;
    fprintf(stdout, "RESULT steady link, %s pops, %s, target %s, %d%% loss: %d of %d packets decoded, %d concealed for "
            "%d lost, %d standing frames dropped, %d late packets played, lowest level at most %d frames over the "
            "target (%d at the end) in the last 10 s, %d underruns, %d buffered at the end; gaps: the starve window's "
            "%d frames, the stats packet's window max %llu us\n",
            pops == MIXER_POPS ? "mixer" : "app", calm ? "a hair late" : "every 50th 9 ms late",
            target < 0 ? "dynamic" : qPrintable(QString::number(target)), lossPercent, decoded, received, concealed,
            lostCount, dropped, run.stream.getLatePacketsPlayed(), worstOverTarget,
            run.stream.getDesiredJitterBufferFrames(), run.stream.getStarveCount(), run.stream.framesAvailable(),
            run.stream.getCalculatedJitterBufferFrames(),
            (unsigned long long)run.stream.getAudioStreamStats()._timeGapWindowMax);
    fflush(stdout);
    QCOMPARE(decoded, received);
    QVERIFY2(dropped <= 1, qPrintable(QString("%1 standing frames dropped in a minute").arg(dropped)));
    QVERIFY2(concealed <= lostCount + 2, qPrintable(QString("%1 concealed for %2 lost").arg(concealed).arg(lostCount)));
    QVERIFY2(worstOverTarget <= 1, qPrintable(QString("lowest level %1 frames over the target").arg(worstOverTarget)));
}
