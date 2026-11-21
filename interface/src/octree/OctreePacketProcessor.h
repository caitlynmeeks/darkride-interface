//
//  OctreePacketProcessor.h
//  interface/src/octree
//
//  Created by Brad Hefta-Gaub on 8/12/13.
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_OctreePacketProcessor_h
#define hifi_OctreePacketProcessor_h

#include <atomic>

#include <ReceivedPacketProcessor.h>
#include <ReceivedMessage.h>
#include <SimpleMovingAverage.h>

#include "SafeLanding.h"

/// Handles processing of incoming voxel packets for the interface application. As with other ReceivedPacketProcessor classes
/// the user is responsible for reading inbound packets and adding them to the processing queue by calling queueReceivedPacket()
class OctreePacketProcessor : public ReceivedPacketProcessor {
    Q_OBJECT
public:
    OctreePacketProcessor();
    ~OctreePacketProcessor();

    void startSafeLanding();
    void updateSafeLanding();
    void stopSafeLanding();
    void resetSafeLanding();
    bool safeLandingIsActive() const;
    bool safeLandingIsComplete() const;

    float domainLoadingProgress() const { return _safeLanding->loadingProgressPercentage(); }
    // radius: whole-world loading's, 0 for everything; negative for the arrival gate's own (SafeLanding::setWaitForVisuals)
    void setSafeLandingWaitsForVisuals(bool wait, float radius = -1.0f) { _safeLanding->setWaitForVisuals(wait, radius); }
    SafeLanding::Progress safeLandingProgress() const { return _safeLanding->getProgress(); }

    // microseconds this processor waits for the entity tree's write lock a packet (the tree's own figure,
    // OctreeProcessor::getAverageWaitLockPerPacket, reads about 0 in the app: the lock is already held when it asks)
    float getAverageWaitLockPerPacket() const { return _waitLockPerPacket.getAverage(); }

signals:
    void packetVersionMismatch();

protected:
    virtual void processPacket(QSharedPointer<ReceivedMessage> message, SharedNodePointer sendingNode) override;
    virtual quint64 stampOnReceipt() const override { return currentStamp(); }
    virtual void processStampedPacket(QSharedPointer<ReceivedMessage> message, SharedNodePointer sendingNode,
                                      quint64 stamp) override;

private slots:
    void handleOctreePacket(QSharedPointer<ReceivedMessage> message, SharedNodePointer senderNode);

private:
    // The world's entity stream now: the number of times the domain connection has changed plus the number of times
    // its entity server has changed (gone, or a new one). Both only ever rise, so the sum changes whenever either
    // does. Two atomic reads, no lock.
    quint64 currentStamp() const {
        return DomainHandler::connectionChanges() + _entityServerChanges.load(std::memory_order_acquire);
    }
    // reads an entity data or erase packet into the tree under the tree's write lock, unless the stream changed
    // since the packet was queued (tested under the same hold); read is given the renderer
    template <typename F> void readUnlessStale(quint64 stamp, F&& read);
    void countDropped(quint64& counter);

    std::unique_ptr<SafeLanding> _safeLanding;
    std::atomic<quint64> _entityServerChanges { 0 };
    // processor thread only
    quint64 _droppedFromEarlierStream { 0 };
    quint64 _droppedMultiPacket { 0 };
    quint64 _lastDropReport { 0 };
    SimpleMovingAverage _waitLockPerPacket;
};
#endif  // hifi_OctreePacketProcessor_h
