//
//  InboundAudioStream.h
//  libraries/audio/src
//
//  Created by Yixin Wang on 7/17/2014.
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_InboundAudioStream_h
#define hifi_InboundAudioStream_h

#include <atomic>
#include <climits>

#include <Node.h>
#include <NodeData.h>
#include <NumericalConstants.h>
#include <udt/PacketHeaders.h>
#include <ReceivedMessage.h>
#include <StDev.h>

#include <plugins/CodecPlugin.h>

#include "AudioRingBuffer.h"
#include "MovingMinMaxAvg.h"
#include "SequenceNumberStats.h"
#include "AudioStreamStats.h"
#include "TimeWeightedAvg.h"

// Audio Env bitset
const int HAS_REVERB_BIT = 0; // 1st bit

using StreamSequenceNumber = quint16;

class InboundAudioStream : public NodeData {
    Q_OBJECT

public:
    // settings
    static const bool DEFAULT_DYNAMIC_JITTER_BUFFER_ENABLED;
    static const int DEFAULT_STATIC_JITTER_FRAMES;
    // legacy (now static) settings
    static const int MAX_FRAMES_OVER_DESIRED;
    static const int WINDOW_STARVE_THRESHOLD;
    static const int WINDOW_SECONDS_FOR_DESIRED_CALC_ON_TOO_MANY_STARVES;
    static const int WINDOW_SECONDS_FOR_DESIRED_REDUCTION;
    // unused (eradicated) settings
    static const bool USE_STDEV_FOR_JITTER;
    static const bool REPETITION_WITH_FADE;

    InboundAudioStream() = delete;
    InboundAudioStream(int numChannels, int numFrames, int numBlocks, int numStaticJitterBlocks);
    ~InboundAudioStream();

    void reset();
    virtual void resetStats();
    void clearBuffer();

    virtual int parseData(ReceivedMessage& packet) override;

    int popFrames(int maxFrames, bool allOrNothing);
    int popSamples(int maxSamples, bool allOrNothing);

    bool lastPopSucceeded() const { return _lastPopSucceeded; };
    const AudioRingBuffer::ConstIterator& getLastPopOutput() const { return _lastPopOutput; }

    quint64 usecsSinceLastPacket() { return usecTimestampNow() - _lastPacketReceivedTime; }

    void setToStarved();

    /// Called just before this computer holds up the thread that receives the packets (the audio client's, opening a
    /// microphone; a Bluetooth headset's can take a second): until the next packet arrives, the time since the last one
    /// is that hold-up, not the network's jitter, so it doesn't grow the jitter buffer's target or count as a gap.
    /// Safe from any thread.
    void expectLocalPause() { _localPauseExpected.store(true, std::memory_order_release); }

    void setDynamicJitterBufferEnabled(bool enable);
    void setStaticJitterBufferFrames(int staticJitterBufferFrames);

    virtual AudioStreamStats getAudioStreamStats() const;

    /// returns the desired number of jitter buffer frames under the dyanmic jitter buffers scheme
    int getCalculatedJitterBufferFrames() const { return _calculatedJitterBufferFrames; }
    
    bool dynamicJitterBufferEnabled() const { return _dynamicJitterBufferEnabled; }
    int getStaticJitterBufferFrames() { return _staticJitterBufferFrames; }
    int getDesiredJitterBufferFrames() { return _desiredJitterBufferFrames; }

    int getNumFrameSamples() const { return _ringBuffer.getNumFrameSamples(); }
    int getFrameCapacity() const { return _ringBuffer.getFrameCapacity(); }
    int getFramesAvailable() const { return _ringBuffer.framesAvailable(); }
    double getFramesAvailableAverage() const { return _framesAvailableStat.getAverage(); }
    int getSamplesAvailable() const { return _ringBuffer.samplesAvailable(); }

    bool isStarved() const { return _isStarved; }
    bool hasStarted() const { return _hasStarted; }

    int getConsecutiveNotMixedCount() const { return _consecutiveNotMixedCount; }
    int getStarveCount() const { return _starveCount; }

    // since the stream began (the 10 s log line gives them per 10 s): frames concealed at underruns, late packets played
    // after their 10 ms was concealed (each concealed frame became 10 ms of delay), frames of standing delay dropped
    // (the once-a-second level check), frames cut from a flood (over the target + 10), outages (each ended in a refill)
    int getConcealedFrames() const { return _concealedFrames; }
    int getLatePacketsPlayed() const { return _latePacketsPlayed; }
    int getStandingFramesDropped() const { return _standingFramesDropped; }
    int getFloodFramesDropped() const { return _floodFramesDropped; }
    int getOutages() const { return _outages; }
    // for the kit, side by side: runs of 2 or more packets lost in a row (the sequence numbers), and runs of 2 or more
    // frames concealed in a row in what plays (both ways of concealing). More of the second than the first means
    // concealment made runs the loss pattern didn't (qa's question on 1c, 11-16)
    int getLostRuns() const { return _lostRuns; }
    int getConcealedRuns() const { return _concealedRuns; }
    int getSilentFramesDropped() const { return _silentFramesDropped; }
    int getOverflowCount() const { return _ringBuffer.getOverflowCount(); }

    int getPacketsReceived() const { return _incomingSequenceNumberStats.getReceived(); }
    
    bool hasReverb() const { return _hasReverb; }
    float getRevebTime() const { return _reverbTime; }
    float getWetLevel() const { return _wetLevel; }
    void setReverb(float reverbTime, float wetLevel);
    void clearReverb() { _hasReverb = false; }

    void setupCodec(CodecPluginPointer codec, const QString& codecName, int numChannels);
    void cleanupCodec();

signals:
    void mismatchedAudioCodec(SharedNodePointer sendingNode, const QString& currentCodec, const QString& recievedCodec);

public slots:
    /// This function should be called every second for all the stats to function properly. If dynamic jitter buffers
    /// is enabled, those stats are used to calculate _desiredJitterBufferFrames.
    /// If the stats are not used and dynamic jitter buffers is disabled, it's not necessary to call this function.
    void perSecondCallbackForUpdatingStats();

private:
    /// packetsLostBefore: packets the sequence numbers show missing just before this one. Their 10 ms each is taken out
    /// of the time since the last arrival, so a lost packet doesn't read as network jitter and grow the buffer for good.
    void packetReceivedUpdateTimingStats(int packetsLostBefore);

    /// at a packet's arrival, when it was awaited through underruns a longer buffer would have prevented (it came late,
    /// not after lost ones): the wait goes in the starve history, once, and three in a window grow the buffer
    void starvedUntilArrival(quint64 waitedUsecs);

    /// the most the dynamic target may grow to: 200 ms, less if the ring buffer is small (what it holds less the frames
    /// it may sit over the target before old ones are dropped), so a stream at it can always fill up and leave its
    /// starve; a longer wait is an outage
    int maxDesiredJitterBufferFrames() const;

    /// a pop found the buffer empty while playing: counted, and decided at the next arrival (_starvesAwaitingArrival)
    void countUnderrun();

    /// frames just concealed (either thread): counts a run of 2 or more in a row once (_concealedRuns); a real frame
    /// written ends the run
    void countConcealedInARow(int concealed);

    /// every 10 s, from perSecondCallbackForUpdatingStats: one log line of the concealment counts, if any changed
    void logCountsEveryTenSeconds();

    /// after each pop, on the popping thread: notes the buffer's lowest level, and once a second (counted in samples
    /// popped) drops the whole frames that stayed above the target (at least 1 frame) all that second: delay never needed
    void dropStandingDelay(int samplesPopped);

    void popSamplesNoCheck(int samples);
    void framesAvailableChanged();

protected:
    // disallow copying of InboundAudioStream objects (deleted, not only undeclared-and-undefined: Qt 6's moc asks
    // whether a class is copyable, and a subclass's implicit copy constructor would otherwise name this one)
    InboundAudioStream(const InboundAudioStream&) = delete;
    InboundAudioStream& operator= (const InboundAudioStream&) = delete;

    /// parses the info between the seq num and the audio data in the network packet and calculates
    /// how many audio samples this packet contains (used when filling in samples for dropped packets).
    /// default implementation assumes no stream properties and raw audio samples after stream propertiess
    virtual int parseStreamProperties(PacketType type, const QByteArray& packetAfterSeqNum, int& networkSamples);

    /// parses the audio data in the network packet.
    /// default implementation assumes packet contains raw audio samples after stream properties
    virtual int parseAudioData(PacketType type, const QByteArray& packetAfterStreamProperties);

    /// produces audio data for lost network packets; returns how many packets it concealed (fewer than asked when a
    /// packet is being decoded at the same moment).
    virtual int lostAudioData(int numPackets);

    /// writes silent frames to the buffer that may be dropped to reduce latency caused by the buffer
    virtual int writeDroppableSilentFrames(int silentFrames);

    /// remakes the ring buffer for another frame size (a sender changing between mono and stereo) and forgets the frame
    /// last popped, which was in the old buffer; at most once a second, since each change allocates. False when
    /// refused: the stream keeps its frame size.
    bool changeFrameSize(int numFrameSamples);
    
protected:

    AudioRingBuffer _ringBuffer;
    int _numChannels;

    bool _lastPopSucceeded { false };
    AudioRingBuffer::ConstIterator _lastPopOutput;
    quint64 _lastFrameSizeChange { 0 };   // usecs, 0 before the first change
    
    bool _dynamicJitterBufferEnabled { DEFAULT_DYNAMIC_JITTER_BUFFER_ENABLED };
    int _staticJitterBufferFrames { DEFAULT_STATIC_JITTER_FRAMES };
    int _desiredJitterBufferFrames;

    bool _isStarved { true };
    bool _hasStarted { false };

    // frames concealed at underruns (popSamples, the audio thread) and played ahead of the packets; arrivals (parseData,
    // the network thread) pay them off: packets they show lost first (not concealed a second time); past those, the
    // arriving packet came late and is played, and the frames concealed ahead of it are the delay it added
    std::atomic<int> _framesConcealedAhead { 0 };
    // underruns since the last packet arrived; parseData decides whether they grow the buffer
    std::atomic<int> _starvesAwaitingArrival { 0 };
    // an outage (10 frames concealed in a row, nothing arriving) began; the next arrival ends it
    std::atomic<bool> _inOutage { false };
    // the network thread's own: when the last outage ended (usecs, 0 before the first), for its tail (OUTAGE_TAIL_USECS)
    quint64 _outageEndedAt { 0 };
    // frames concealed since the last real frame was written (both threads), for _concealedRuns
    std::atomic<int> _concealedInARow { 0 };

    // the popping thread's own: samples popped in the current second and the buffer's lowest level after a pop in it
    // (in samples), for the standing-delay check
    int _samplesPoppedInSecond { 0 };
    int _lowestSamplesInSecond { INT_MAX };

    std::atomic<int> _concealedFrames { 0 };
    std::atomic<int> _latePacketsPlayed { 0 };
    std::atomic<int> _standingFramesDropped { 0 };
    std::atomic<int> _floodFramesDropped { 0 };
    std::atomic<int> _outages { 0 };
    std::atomic<int> _lostRuns { 0 };
    std::atomic<int> _concealedRuns { 0 };
    int _secondsSinceCountsLog { 0 };
    static const int COUNTS_LOGGED = 7;
    int _countsAtLastLog[COUNTS_LOGGED] { 0, 0, 0, 0, 0, 0, 0 };
    bool _countsAnnounced { false };   // the stream's first packet says, once, that the counts are kept

    // stats

    int _consecutiveNotMixedCount { 0 };
    int _starveCount { 0 };
    int _silentFramesDropped { 0 };
    int _oldFramesDropped { 0 };

    SequenceNumberStats _incomingSequenceNumberStats;

    quint64 _lastPacketReceivedTime { 0 };
    std::atomic<bool> _localPauseExpected { false };  // expectLocalPause(), until the next packet
    MovingMinMaxAvg<quint64> _timeGapStatsForDesiredCalcOnTooManyStarves { 0, WINDOW_SECONDS_FOR_DESIRED_CALC_ON_TOO_MANY_STARVES };
    int _calculatedJitterBufferFrames { 0 };
    MovingMinMaxAvg<quint64> _timeGapStatsForDesiredReduction { 0, WINDOW_SECONDS_FOR_DESIRED_REDUCTION };

    RingBufferHistory<quint64> _starveHistory;

    TimeWeightedAvg<int> _framesAvailableStat;
    MovingMinMaxAvg<float> _unplayedMs;

    // this value is periodically updated with the time-weighted avg from _framesAvailableStat. it is only used for
    // dropping silent frames right now.
    int _currentJitterBufferFrames { 0 };

    MovingMinMaxAvg<quint64> _timeGapStatsForStatsPacket;

    // Reverb properties
    bool _hasReverb { false };
    float _reverbTime { 0.0f };
    float _wetLevel { 0.0f };

    CodecPluginPointer _codec;
    QString _selectedCodecName;
    QMutex _decoderMutex;
    Decoder* _decoder { nullptr };
    int _mismatchedAudioCodecCount { 0 };
};

float calculateRepeatedFrameFadeFactor(int indexOfRepeat);

#endif // hifi_InboundAudioStream_h
