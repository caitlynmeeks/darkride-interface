//
//  AvatarMixerClientData.h
//  assignment-client/src/avatars
//
//  Created by Stephen Birarda on 2/4/2014.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_AvatarMixerClientData_h
#define hifi_AvatarMixerClientData_h

#include <algorithm>
#include <cfloat>
#include <memory>
#include <unordered_map>
#include <vector>
#include <queue>

#include <QtCore/QJsonObject>
#include <QtCore/QUrl>

#include "AvatarMixerChecks.h"
#include "MixerAvatar.h"
#include <AssociatedTraitValues.h>
#include <NodeData.h>
#include <NumericalConstants.h>
#include <udt/PacketHeaders.h>
#include <PortableHighResolutionClock.h>
#include <SimpleMovingAverage.h>
#include <UUIDHasher.h>
#include <shared/ConicalViewFrustum.h>

const QString OUTBOUND_AVATAR_DATA_STATS_KEY = "outbound_av_data_kbps";
const QString OUTBOUND_AVATAR_TRAITS_STATS_KEY = "outbound_av_traits_kbps";
const QString INBOUND_AVATAR_DATA_STATS_KEY = "inbound_av_data_kbps";

struct WorkerSharedData;
namespace worn_world_ids { class WornIdWaits; }
namespace worn_id_index { class WornIdIndexEntries; class WornIdContests; }
namespace worn_parents { class WornParents; }

class AvatarMixerClientData : public NodeData {
    Q_OBJECT
public:
    AvatarMixerClientData(const QUuid& nodeID, Node::LocalID nodeLocalID);
    virtual ~AvatarMixerClientData();
    using HRCTime = p_high_resolution_clock::time_point;
    using PerNodeTraitVersions = std::unordered_map<Node::LocalID, AvatarTraits::TraitVersions>;

    using NodeData::parseData;  // Avoid clang warning about hiding.
    int parseData(ReceivedMessage& message, const WorkerSharedData& WorkerSharedData);
    MixerAvatar& getAvatar() { return *_avatar; }
    const MixerAvatar& getAvatar() const { return *_avatar; }
    const MixerAvatar* getConstAvatarData() const { return _avatar.get(); }
    MixerAvatarSharedPointer getAvatarSharedPointer() const { return _avatar; }

    uint16_t getLastBroadcastSequenceNumber(NLPacket::LocalID nodeID) const;
    void setLastBroadcastSequenceNumber(NLPacket::LocalID nodeID, uint16_t sequenceNumber)
        { _lastBroadcastSequenceNumbers[nodeID] = sequenceNumber; }
    Q_INVOKABLE void removeLastBroadcastSequenceNumber(NLPacket::LocalID nodeID) { _lastBroadcastSequenceNumbers.erase(nodeID); }
    bool isIgnoreRadiusEnabled() const { return _isIgnoreRadiusEnabled; }
    void setIsIgnoreRadiusEnabled(bool enabled) { _isIgnoreRadiusEnabled = enabled; }

    uint64_t getLastBroadcastTime(NLPacket::LocalID nodeUUID) const;
    void setLastBroadcastTime(NLPacket::LocalID nodeUUID, uint64_t broadcastTime) { _lastBroadcastTimes[nodeUUID] = broadcastTime; }
    Q_INVOKABLE void removeLastBroadcastTime(NLPacket::LocalID nodeUUID) { _lastBroadcastTimes.erase(nodeUUID); }

    Q_INVOKABLE void cleanupKilledNode(const QUuid& nodeUUID, Node::LocalID nodeLocalID);

    uint16_t getLastReceivedSequenceNumber() const { return _lastReceivedSequenceNumber; }

    uint64_t getIdentityChangeTimestamp() const { return _identityChangeTimestamp; }
    void flagIdentityChange() { _identityChangeTimestamp = usecTimestampNow(); }
    
    bool getAvatarSessionDisplayNameMustChange() const { return _avatarSessionDisplayNameMustChange; }
    void setAvatarSessionDisplayNameMustChange(bool set = true) { _avatarSessionDisplayNameMustChange = set; }
    bool getAvatarSkeletonModelURLMustChange() const { return _avatarSkeletonModelURLMustChange; }
    void setAvatarSkeletonModelURLMustChange(bool set = true) { _avatarSkeletonModelURLMustChange = set; }

    void resetNumAvatarsSentLastFrame() { _numAvatarsSentLastFrame = 0; }
    void incrementNumAvatarsSentLastFrame() { ++_numAvatarsSentLastFrame; }
    int getNumAvatarsSentLastFrame() const { return _numAvatarsSentLastFrame; }

    void recordNumOtherAvatarStarves(int numAvatarsHeldBack) { _otherAvatarStarves.updateAverage((float) numAvatarsHeldBack); }
    float getAvgNumOtherAvatarStarvesPerSecond() const { return _otherAvatarStarves.getAverageSampleValuePerSecond(); }

    void recordNumOtherAvatarSkips(int numOtherAvatarSkips) { _otherAvatarSkips.updateAverage((float) numOtherAvatarSkips); }
    float getAvgNumOtherAvatarSkipsPerSecond() const { return _otherAvatarSkips.getAverageSampleValuePerSecond(); }

    void incrementNumOutOfOrderSends() { ++_numOutOfOrderSends; }

    int getNumFramesSinceFRDAdjustment() const { return _numFramesSinceAdjustment; }
    void incrementNumFramesSinceFRDAdjustment() { ++_numFramesSinceAdjustment; }
    void resetNumFramesSinceFRDAdjustment() { _numFramesSinceAdjustment = 0; }

    void recordSentAvatarData(int numDataBytes, int numTraitsBytes = 0) {
        _avgOtherAvatarDataRate.updateAverage(numDataBytes);
        _avgOtherAvatarTraitsRate.updateAverage(numTraitsBytes);
    }

    float getOutboundAvatarDataKbps() const
        { return _avgOtherAvatarDataRate.getAverageSampleValuePerSecond() / (float) BYTES_PER_KILOBIT; }
    float getOutboundAvatarTraitsKbps() const
        { return _avgOtherAvatarTraitsRate.getAverageSampleValuePerSecond() / BYTES_PER_KILOBIT; }

    void loadJSONStats(QJsonObject& jsonObject) const;

    glm::vec3 getPosition() const { return _avatar ? _avatar->getClientGlobalPosition() : glm::vec3(0); }
    bool isRadiusIgnoring(const QUuid& other) const;
    void addToRadiusIgnoringSet(const QUuid& other);
    void removeFromRadiusIgnoringSet(const QUuid& other);
    void ignoreOther(SharedNodePointer self, SharedNodePointer other);
    void ignoreOther(const Node* self, const Node* other);

    void readViewFrustumPacket(const QByteArray& message);

    bool otherAvatarInView(const AABox& otherAvatarBox);

    void resetInViewStats() { _recentOtherAvatarsInView = _recentOtherAvatarsOutOfView = 0; }
    void incrementAvatarInView() { _recentOtherAvatarsInView++; }
    void incrementAvatarOutOfView() { _recentOtherAvatarsOutOfView++; }
    const QString& getBaseDisplayName() { return _baseDisplayName; }
    void setBaseDisplayName(const QString& baseDisplayName) { _baseDisplayName = baseDisplayName; }
    bool getRequestsDomainListData() { return _requestsDomainListData; }
    void setRequestsDomainListData(bool requesting) { _requestsDomainListData = requesting; }
    bool getPrevRequestsDomainListData() { return _prevRequestsDomainListData; }
    void setPrevRequestsDomainListData(bool requesting) { _prevRequestsDomainListData = requesting; }

    const ConicalViewFrustums& getViewFrustums() const { return _currentViewFrustums; }

    uint64_t getLastOtherAvatarEncodeTime(NLPacket::LocalID otherAvatar) const;
    void setLastOtherAvatarEncodeTime(NLPacket::LocalID otherAvatar, uint64_t time);

    QVector<JointData>& getLastOtherAvatarSentJoints(NLPacket::LocalID otherAvatar) { return _lastOtherAvatarSentJoints[otherAvatar]; }

    void queuePacket(QSharedPointer<ReceivedMessage> message, SharedNodePointer node);
    int processPackets(const WorkerSharedData& workerSharedData); // returns number of packets processed

    void processSetTraitsMessage(ReceivedMessage& message, const WorkerSharedData& workerSharedData, Node& sendingNode);
    void processBulkAvatarTraitsAckMessage(ReceivedMessage& message);
    void checkSkeletonURLAgainstWhitelist(const WorkerSharedData& workerSharedData, Node& sendingNode,
                                          AvatarTraits::TraitVersion traitVersion);

    using TraitsCheckTimestamp = std::chrono::steady_clock::time_point;

    TraitsCheckTimestamp getLastReceivedTraitsChange() const { return _lastReceivedTraitsChange; }

    AvatarTraits::TraitVersions& getLastReceivedTraitVersions() { return _lastReceivedTraitVersions; }
    const AvatarTraits::TraitVersions& getLastReceivedTraitVersions() const { return _lastReceivedTraitVersions; }

    TraitsCheckTimestamp getLastOtherAvatarTraitsSendPoint(Node::LocalID otherAvatar) const;
    void setLastOtherAvatarTraitsSendPoint(Node::LocalID otherAvatar, TraitsCheckTimestamp sendPoint)
        { _lastSentTraitsTimestamps[otherAvatar] = sendPoint; }

    AvatarTraits::TraitMessageSequence getTraitsMessageSequence() const { return _currentTraitsMessageSequence; }
    AvatarTraits::TraitMessageSequence nextTraitsMessageSequence() { return ++_currentTraitsMessageSequence; }
    AvatarTraits::TraitVersions& getPendingTraitVersions(AvatarTraits::TraitMessageSequence seq, Node::LocalID otherId) {
        return _perNodePendingTraitVersions[seq][otherId];
    }

    AvatarTraits::TraitVersions& getLastSentTraitVersions(Node::LocalID otherAvatar) { return _perNodeSentTraitVersions[otherAvatar]; }
    AvatarTraits::TraitVersions& getLastAckedTraitVersions(Node::LocalID otherAvatar) { return _perNodeAckedTraitVersions[otherAvatar]; }

    void resetSentTraitData(Node::LocalID nodeID);

    /// Logs data from this avatar's app that the mixer dropped (security #52's checks), at most once a minute per
    /// sender, with the number dropped since the last line (performance, 11-02).
    void logRefusedData(const QString& what, const QString& reason, const QUuid& sender);

private:
    // A worn entity isn't passed on: taken away from everyone else as a deleted one, its version kept negative so the
    // app's next version is judged again; the reason logged once per id (the value only for the log line).
    void refuseWornEntity(const QUuid& id, AvatarTraits::TraitVersion version, const QString& reason, const QString& value,
                          const QUuid& sender);
    // Each frame, on this avatar's worker: worn versions held for an answer about their id are passed on or refused
    // once it comes, or passed on when none comes in time; ids worn without an answer are asked again; one refused
    // because a world entity has its id is kept aside and passed on, after the checks a new version gets, once a fresh
    // "not found" for its id comes (WornIdWaits).
    void resolveWornWorldIds(quint64 now);
    // the id's version no longer waits or is kept aside (deleted, or refused for another reason) and is no longer asked
    // about here
    void dropWornIdWaits(const QUuid& id);
    // the avatar's own parent in the mixer's copy is set to none when it is itself, a node, or a worn entity passed on
    // (avatarParentRefusal); after each AvatarData packet while it is set, and each frame when the worn-id index moved
    // on since the last judgment (an app sends its parent only when it changes)
    void judgeAvatarParent(const WorkerSharedData& workerSharedData);
    // Worn entities' parents (WornParents.h). Passed on: its bytes to everyone else, its version kept, and the wearer's
    // passed list told. Taken away quietly (a child waiting for its parent): as refuseWornEntity without the log line,
    // and with what is passed on under it (takeAwayWornEntity); takeAwayOnly leaves its children to the caller's walk.
    void passOnWornEntity(const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data, int type,
                          const QUuid& parent);
    void takeAwayWornEntity(const QUuid& id, AvatarTraits::TraitVersion version);
    void takeAwayOnly(const QUuid& id, AvatarTraits::TraitVersion version);
    // it waits for its parent: any version of it passed on is taken away first; refused when the bounds are full
    void waitForWornParent(const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data,
                           const QUuid& parent, quint64 now);
    // lets go of the children waiting on `parent` (just passed on), each through the hold as a new version (never from
    // inside WornIdWaits::resolve)
    void releaseWornChildren(const QUuid& parent, quint64 now);
    // #393: a version that waited under an id another wearer owned, now this wearer's (handed over): judged in full as a
    // new version (the rules, the parent gate, the answer about its id), then passed on, held, waits or is refused
    void admitContestedWornEntity(const QUuid& id, AvatarTraits::TraitVersion version, const QByteArray& data,
                                  const QUuid& wearer, quint64 now);
    // at most once a second while any version waits for an id another wearer owns (WornIdContests::poll)
    void pollWornIdContests(quint64 now);

    struct PacketQueue : public std::queue<QSharedPointer<ReceivedMessage>> {
        QWeakPointer<Node> node;
    };
    PacketQueue _packetQueue;

    MixerAvatarSharedPointer _avatar { new MixerAvatar() };

    uint16_t _lastReceivedSequenceNumber { 0 };
    std::unordered_map<NLPacket::LocalID, uint16_t> _lastBroadcastSequenceNumbers;
    std::unordered_map<NLPacket::LocalID, uint64_t> _lastBroadcastTimes;

    // this is a map of the last time we encoded an "other" avatar for
    // sending to "this" node
    std::unordered_map<NLPacket::LocalID, uint64_t> _lastOtherAvatarEncodeTime;
    std::unordered_map<NLPacket::LocalID, QVector<JointData>> _lastOtherAvatarSentJoints;

    uint64_t _identityChangeTimestamp;
    bool _avatarSessionDisplayNameMustChange{ true };
    bool _avatarSkeletonModelURLMustChange{ true };

    int _numAvatarsSentLastFrame = 0;
    int _numFramesSinceAdjustment = 0;

    SimpleMovingAverage _otherAvatarStarves;
    SimpleMovingAverage _otherAvatarSkips;
    int _numOutOfOrderSends = 0;

    SimpleMovingAverage _avgOtherAvatarDataRate;
    SimpleMovingAverage _avgOtherAvatarTraitsRate;
    std::vector<QUuid> _radiusIgnoredOthers;
    ConicalViewFrustums _currentViewFrustums;

    int _recentOtherAvatarsInView { 0 };
    int _recentOtherAvatarsOutOfView { 0 };
    QString _baseDisplayName{}; // The santized key used in determinging unique sessionDisplayName, so that we can remove from dictionary.
    bool _requestsDomainListData { false };
    bool _prevRequestsDomainListData{ false };

    AvatarTraits::TraitVersions _lastReceivedTraitVersions;
    // why each worn entity not passed on was refused, so the log says it once, not on every update (performance, 10-30)
    std::unordered_map<QUuid, QString> _refusedCarriedEntities;
    // the refused-data log's last line and the refusals since (logRefusedData; the identity's is read on the main
    // thread, the traits' on a worker)
    std::atomic<quint64> _lastRefusedDataLogUsecs { 0 };
    std::atomic<int> _refusedDataSinceLog { 0 };
    // worn entities held until the entity server says whether a world entity has their id (WornWorldIds.h); made on
    // this avatar's first packets, when the worker's shared data gives the mixer's WornWorldIds
    std::unique_ptr<worn_world_ids::WornIdWaits> _wornIdWaits;
    // this avatar's worn ids in the mixer's index of every worn id (WornIdIndex.h); made with _wornIdWaits, and its ids
    // leave the index with it
    std::unique_ptr<worn_id_index::WornIdIndexEntries> _wornIdEntries;
    uint64_t _parentJudgedGeneration { 0 };   // the index's generation when the parent was last judged
    // this avatar's worn entities' parents: what it has passed on, and the children waiting for theirs (WornParents.h);
    // made with _wornIdWaits
    std::unique_ptr<worn_parents::WornParents> _wornParents;
    // #393: this avatar's claims on the ids it wears, and its versions waiting under an id another wearer owns
    // (WornIdIndex.h); made with _wornParents, and its claims and waits are let go with it
    std::unique_ptr<worn_id_index::WornIdContests> _wornIdContests;
    // how fast this avatar adds new instance ids (read with the traits, on one worker at a time)
    avatar_mixer_checks::NewInstanceRate _newInstanceRate;
    TraitsCheckTimestamp _lastReceivedTraitsChange;

    AvatarTraits::TraitMessageSequence _currentTraitsMessageSequence{ 0 };

    // Cache of trait versions sent in a given packet (indexed by sequence number)
    // When an ack is received, the sequence number in the ack is used to look up
    // the sent trait versions and they are copied to _perNodeAckedTraitVersions.
    // We remember the data in _perNodePendingTraitVersions instead of requiring
    // the client to return all of the versions for each trait it received in a given packet,
    // reducing the size of the ack packet.
    std::unordered_map<AvatarTraits::TraitMessageSequence, PerNodeTraitVersions> _perNodePendingTraitVersions;

    // Versions of traits that have been acked, which will be compared to incoming
    // trait updates.  Incoming updates going to a given node will be ignored if 
    // the ack for the previous packet (containing those versions) has not been
    // received.
    PerNodeTraitVersions _perNodeAckedTraitVersions;

    std::unordered_map<Node::LocalID, TraitsCheckTimestamp> _lastSentTraitsTimestamps;

    // cache of traits sent to a node which are compared to incoming traits to 
    // prevent sending traits that have already been sent.
    PerNodeTraitVersions _perNodeSentTraitVersions;

    std::atomic_bool _isIgnoreRadiusEnabled { false };
};

#endif // hifi_AvatarMixerClientData_h
