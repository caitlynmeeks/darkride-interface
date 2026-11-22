//
//  Connection.h
//  libraries/networking/src/udt
//
//  Created by Clement on 7/27/15.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_Connection_h
#define hifi_Connection_h

#include <deque>
#include <list>
#include <memory>
#include <set>

#include <QtCore/QObject>

#include <PortableHighResolutionClock.h>

#include "ConnectionStats.h"
#include "Constants.h"
#include "LossList.h"
#include "SendQueue.h"
#include "../HifiSockAddr.h"

namespace udt {
    
class CongestionControl;
class ControlPacket;
class Packet;
class PacketList;
class Socket;

class PendingReceivedMessage {
public:
    // false = a duplicate, not kept
    bool enqueuePacket(std::unique_ptr<Packet> packet);
    bool hasAvailablePackets() const;
    std::unique_ptr<Packet> removeNextPacket();
    Packet::MessagePartNumber nextPartNumber() const { return _nextPartNumber; }
    // what the parts in the list count against their sender's and the process's budgets
    static qint64 heldCost(const Packet& packet);
    qint64 bytesHeld() const;
    
    std::list<std::unique_ptr<Packet>> _packets;

private:
    bool _hasLastPacket { false };
    Packet::MessagePartNumber _nextPartNumber = 0;
    unsigned int _numPackets { 0 };
};

class Connection : public QObject {
    Q_OBJECT
public:
    using ControlPacketPointer = std::unique_ptr<ControlPacket>;
    
    Connection(Socket* parentSocket, HifiSockAddr destination, std::unique_ptr<CongestionControl> congestionControl);
    virtual ~Connection();

    void sendReliablePacket(std::unique_ptr<Packet> packet);
    void sendReliablePacketList(std::unique_ptr<PacketList> packet);

    void sync(); // rate control method, fired by Socket for all connections on SYN interval

    // return indicates if this packet should be processed
    bool processReceivedSequenceNumber(SequenceNumber sequenceNumber, int packetSize, int payloadSize);
    void processControl(ControlPacketPointer controlPacket);

    void queueReceivedMessagePacket(std::unique_ptr<Packet> packet);
    size_t getMessagesInProgress() const { return _pendingReceivedMessages.size(); }
    
    ConnectionStats::Stats sampleStats() { return _stats.sample(); }

    HifiSockAddr getDestination() const { return _destination; }

    void setMaxBandwidth(int maxBandwidth);

    void sendHandshakeRequest();
    bool hasReceivedHandshake() const { return _hasReceivedHandshake; }
    
    void recordSentUnreliablePackets(int wireSize, int payloadSize);
    void recordReceivedUnreliablePackets(int wireSize, int payloadSize);
    void setDestinationAddress(const HifiSockAddr& destination);

signals:
    void packetSent();
    void receiverHandshakeRequestComplete(const HifiSockAddr& sockAddr);
    void destinationAddressChange(HifiSockAddr currentAddress);

private slots:
    void recordSentPackets(int wireSize, int payloadSize, SequenceNumber seqNum, p_high_resolution_clock::time_point timePoint);
    void recordRetransmission(int wireSize, int payloadSize, SequenceNumber sequenceNumber, p_high_resolution_clock::time_point timePoint);

    void queueInactive();
    void queueTimeout();
    
private:
    void sendACK();
    
    void processACK(ControlPacketPointer controlPacket);
    void processHandshake(ControlPacketPointer controlPacket);
    void processHandshakeACK(ControlPacketPointer controlPacket);
    
    void resetReceiveState();
    using ReceivedMessages = std::map<MessageNumber, PendingReceivedMessage>;
    const char* openEntry(MessageNumber messageNumber, ReceivedMessages::iterator& it);   // null = made
    void closeEntry(ReceivedMessages::iterator it);
    void dropReceivedMessage(MessageNumber messageNumber);
    void failReceivedMessage(MessageNumber messageNumber, const char* refusal);
    const char* holdBytes(qint64 bytes);   // null = held; else why not
    void letGoOfHeldBytes(qint64 bytes);
    
    SendQueue& getSendQueue();
    SequenceNumber nextACK() const;
    
    void updateCongestionControlAndSendQueue(std::function<void()> congestionCallback);
    
    void stopSendQueue();
    
    bool _hasReceivedHandshake { false }; // flag for receipt of handshake from server
    bool _hasReceivedHandshakeACK { false }; // flag for receipt of handshake ACK from client
    bool _didRequestHandshake { false }; // flag for request of handshake from server
   
    p_high_resolution_clock::time_point _connectionStart = p_high_resolution_clock::now(); // holds the time_point for creation of this connection
    p_high_resolution_clock::time_point _lastReceiveTime; // holds the last time we received anything from sender

    SequenceNumber _initialSequenceNumber; // Randomized on Connection creation, identifies connection during re-connect requests
    SequenceNumber _initialReceiveSequenceNumber; // Randomized by peer Connection on creation, identifies connection during re-connect requests

    MessageNumber _lastMessageNumber { 0 };

    LossList _lossList; // List of all missing packets
    SequenceNumber _lastReceivedSequenceNumber; // The largest sequence number received from the peer
    SequenceNumber _lastReceivedACK; // The last ACK received
    
    Socket* _parentSocket { nullptr };
    HifiSockAddr _destination;
    int _traceReceived { 0 };   // the trace (TIVOLI_UDT_TRACE)
    int _traceAcks { 0 };
   
    std::unique_ptr<CongestionControl> _congestionControl;
   
    std::unique_ptr<SendQueue> _sendQueue;
    
    std::map<MessageNumber, PendingReceivedMessage> _pendingReceivedMessages;
    qint64 _heldMessageBytes { 0 };   // parts held ahead of a late one and the entries' overhead, across all messages
    qint64 _holdAllowance { -1 };     // the most this sender may have held here (-1 = not asked yet)
    p_high_resolution_clock::time_point _holdAllowanceAskedAt;
    std::set<MessageNumber> _failedMessageNumbers;   // the last few given up: their later parts are dropped
    std::deque<MessageNumber> _failedMessageOrder;

    // Re-used control packets
    ControlPacketPointer _ackPacket;
    ControlPacketPointer _handshakeACK;

    ConnectionStats _stats;
};
    
}

#endif // hifi_Connection_h
