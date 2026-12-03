//
//  AvatarMixerWorker.h
//  assignment-client/src/avatar
//
//  Created by Brad Hefta-Gaub on 2/14/2017.
//  Copyright 2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_AvatarMixerWorker_h
#define hifi_AvatarMixerWorker_h

#include <NodeList.h>

class AvatarMixerClientData;

class AvatarMixerWorkerStats {
public:
    int nodesProcessed { 0 };
    int packetsProcessed { 0 };
    quint64 processIncomingPacketsElapsedTime { 0 };

    int nodesBroadcastedTo { 0 };
    int downstreamMixersBroadcastedTo { 0 };
    int numDataBytesSent { 0 };
    int numTraitsBytesSent { 0 };
    int numIdentityBytesSent { 0 };
    int numDataPacketsSent { 0 };
    int numTraitsPacketsSent { 0 };
    int numIdentityPacketsSent { 0 };
    int numOthersIncluded { 0 };
    int overBudgetAvatars { 0 };
    int numHeroesIncluded { 0 };

    quint64 ignoreCalculationElapsedTime { 0 };
    quint64 avatarDataPackingElapsedTime { 0 };
    quint64 packetSendingElapsedTime { 0 };
    quint64 toByteArrayElapsedTime { 0 };
    quint64 jobElapsedTime { 0 };

    void reset() {
        // receiving job stats
        nodesProcessed = 0;
        packetsProcessed = 0;
        processIncomingPacketsElapsedTime = 0;

        // sending job stats
        nodesBroadcastedTo = 0;
        downstreamMixersBroadcastedTo = 0;

        numDataBytesSent = 0;
        numTraitsBytesSent = 0;
        numIdentityBytesSent = 0;
        numDataPacketsSent = 0;
        numTraitsPacketsSent = 0;
        numIdentityPacketsSent = 0;
        numOthersIncluded = 0;
        overBudgetAvatars = 0;
        numHeroesIncluded = 0;

        ignoreCalculationElapsedTime = 0;
        avatarDataPackingElapsedTime = 0;
        packetSendingElapsedTime = 0;
        toByteArrayElapsedTime = 0;
        jobElapsedTime = 0;
    }

    AvatarMixerWorkerStats& operator+=(const AvatarMixerWorkerStats& rhs) {
        nodesProcessed += rhs.nodesProcessed;
        packetsProcessed += rhs.packetsProcessed;
        processIncomingPacketsElapsedTime += rhs.processIncomingPacketsElapsedTime;

        nodesBroadcastedTo += rhs.nodesBroadcastedTo;
        downstreamMixersBroadcastedTo += rhs.downstreamMixersBroadcastedTo;
        numDataBytesSent += rhs.numDataBytesSent;
        numTraitsBytesSent += rhs.numTraitsBytesSent;
        numIdentityBytesSent += rhs.numIdentityBytesSent;
        numDataPacketsSent += rhs.numDataPacketsSent;
        numTraitsPacketsSent += rhs.numTraitsPacketsSent;
        numIdentityPacketsSent += rhs.numIdentityPacketsSent;
        numOthersIncluded += rhs.numOthersIncluded;
        overBudgetAvatars += rhs.overBudgetAvatars;
        numHeroesIncluded += rhs.numHeroesIncluded;

        ignoreCalculationElapsedTime += rhs.ignoreCalculationElapsedTime;
        avatarDataPackingElapsedTime += rhs.avatarDataPackingElapsedTime;
        packetSendingElapsedTime += rhs.packetSendingElapsedTime;
        toByteArrayElapsedTime += rhs.toByteArrayElapsedTime;
        jobElapsedTime += rhs.jobElapsedTime;
        return *this;
    }
};

class EntityTree;
using EntityTreePointer = std::shared_ptr<EntityTree>;
namespace worn_world_ids { class WornWorldIds; }
namespace worn_id_index { class WornIdIndex; }
namespace worn_parents { class Shared; }

struct WorkerSharedData {
    EntityTreePointer entityTree;
    // which worn ids are world entities' (WornWorldIds.h); the mixer's main thread takes the entity server's answers
    std::shared_ptr<worn_world_ids::WornWorldIds> wornWorldIds;
    // every id an avatar wears now, whoever wears it (WornIdIndex.h): an avatar's own parent is never one of them
    std::shared_ptr<worn_id_index::WornIdIndex> wornIds;
    // the bytes all wearers' worn children wait with for their parents, and the counts line (WornParents.h)
    std::shared_ptr<worn_parents::Shared> wornParents;
};

class AvatarMixerWorker {
public:
    AvatarMixerWorker(WorkerSharedData* sharedData) : _sharedData(sharedData) {};
    using ConstIter = NodeList::const_iterator;

    void configure(ConstIter begin, ConstIter end);
    void configureBroadcast(ConstIter begin, ConstIter end, 
                    p_high_resolution_clock::time_point lastFrameTimestamp, 
                    float maxKbpsPerNode, float throttlingRatio,
                    float priorityReservedFraction);

    void processIncomingPackets(const SharedNodePointer& node);
    void broadcastAvatarData(const SharedNodePointer& node);

    void harvestStats(AvatarMixerWorkerStats& stats);

private:
    int sendIdentityPacket(NLPacketList& packet, const AvatarMixerClientData* nodeData, const Node& destinationNode);
    int sendReplicatedIdentityPacket(const Node& agentNode, const AvatarMixerClientData* nodeData, const Node& destinationNode);

    qint64 addTraitsNodeHeader(AvatarMixerClientData* listeningNodeData,
                               const AvatarMixerClientData* sendingNodeData,
                               NLPacketList& traitsPacketList,
                               qint64 bytesWritten);

    qint64 addChangedTraitsToBulkPacket(AvatarMixerClientData* listeningNodeData,
                                        const AvatarMixerClientData* sendingNodeData,
                                        NLPacketList& traitsPacketList);

    void broadcastAvatarDataToAgent(const SharedNodePointer& node);
    void broadcastAvatarDataToDownstreamMixer(const SharedNodePointer& node);

    // frame state
    ConstIter _begin;
    ConstIter _end;

    p_high_resolution_clock::time_point _lastFrameTimestamp;
    float _maxKbpsPerNode { 0.0f };
    float _throttlingRatio { 0.0f };
    float _avatarHeroFraction { 0.4f };

    AvatarMixerWorkerStats _stats;
    WorkerSharedData* _sharedData;
};

#endif // hifi_AvatarMixerWorker_h
