//
//  PacketReceiver.h
//  libraries/networking/src
//
//  Created by Stephen Birarda on 1/23/2014.
//  Update by Ryan Huffman on 7/8/2015.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_PacketReceiver_h
#define hifi_PacketReceiver_h

#include <atomic>
#include <chrono>
#include <functional>
#include <set>
#include <vector>
#include <unordered_map>

#include <QtCore/QMap>
#include <QtCore/QMetaMethod>
#include <QtCore/QMutex>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>

#include "MessageLimits.h"
#include "NLPacket.h"
#include "NLPacketList.h"
#include "ReceivedMessage.h"
#include "udt/PacketHeaders.h"

class EntityEditPacketSender;
class Node;
class OctreePacketProcessor;

namespace std {
    template <>
    struct hash<std::pair<HifiSockAddr, udt::Packet::MessageNumber>> {
        size_t operator()(const std::pair<HifiSockAddr, udt::Packet::MessageNumber>& pair) const {
            return hash<HifiSockAddr>()(pair.first) ^ hash<udt::Packet::MessageNumber>()(pair.second);
        }
    };
}

class PacketReceiver : public QObject {
    Q_OBJECT
public:
    using PacketTypeList = std::vector<PacketType>;
    
    PacketReceiver(QObject* parent = 0);
    PacketReceiver(const PacketReceiver&) = delete;

    PacketReceiver& operator=(const PacketReceiver&) = delete;

    void setShouldDropPackets(bool shouldDropPackets) { _shouldDropPackets = shouldDropPackets; }

    // If deliverPending is false, ReceivedMessage will only be delivered once all packets for the message have
    // been received. If deliverPending is true, ReceivedMessage will be delivered as soon as the first packet
    // for the message is received. The limit says how large a message of several packets this listener takes, and
    // from whom (MessageLimits.h); without one, its type comes in single packets only.
    bool registerListener(PacketType type, QObject* listener, const char* slot, bool deliverPending = false,
                          MessageLimit limit = MessageLimit());
    bool registerListenerForTypes(PacketTypeList types, QObject* listener, const char* slot,
                                  MessageLimit limit = MessageLimit());
    void unregisterListener(QObject* listener);
    
    void handleVerifiedPacket(std::unique_ptr<udt::Packet> packet);
    // false = this message is not being put together here (refused now or before, or never started): its connection
    // drops its later parts
    bool handleVerifiedMessagePacket(std::unique_ptr<udt::Packet> message);
    // refusal: why the connection gave it up (counted and logged here), or null when it simply failed
    void handleMessageFailure(HifiSockAddr from, udt::Packet::MessageNumber messageNumber, const char* refusal = nullptr);

    // Parts udt::Connection holds while an earlier part of their message is late: the most one sender may have held
    // (the largest budget of anything it may send here; its connection keeps the answer a while), and the process's
    // budget (bytes > 0 asks to hold that many more, false = refused; bytes < 0 lets them go).
    qint64 messageAllowance(const HifiSockAddr& from);
    bool holdMessageBytes(qint64 bytes);

    // every byte pending across all senders (put together + held out of order), and the most there may be
    void setProcessPendingBytesLimit(qint64 bytes) { _processPendingBytesLimit = bytes; }
    qint64 getPendingMessageBytes() const { return _processPendingBytes; }
    size_t getPendingMessageCount() const { return _pendingMessages.size(); }
    quint64 getRefusedMessageCount() const { return _refusedMessages; }

    // who sent a part: by default the node list's nodes; tests give their own
    using NodeByLocalID = std::function<QSharedPointer<Node>(NLPacket::LocalID)>;
    using NodeByAddress = std::function<QSharedPointer<Node>(const HifiSockAddr&)>;
    void setNodeLookups(NodeByLocalID byLocalID, NodeByAddress byAddress);
    
private:
    struct Listener {
        QPointer<QObject> object;
        QMetaMethod method;
        bool deliverPending;
        MessageLimit limit;
    };

    // a sender's open messages are counted by its verified node, or by its address when it is not a node
    struct SenderKey {
        NLPacket::LocalID localID { 0 };
        HifiSockAddr address;
        bool operator==(const SenderKey& other) const { return localID == other.localID && address == other.address; }
    };
    struct SenderKeyHash {
        size_t operator()(const SenderKey& key) const {
            return std::hash<HifiSockAddr>()(key.address) ^ (std::hash<NLPacket::LocalID>()(key.localID) << 1);
        }
    };
    struct PendingMessage {
        QSharedPointer<ReceivedMessage> message;
        SenderKey sender;
        qint64 maxBytes { 0 };       // this message's limit
        qint64 senderBudget { 0 };   // what its sender may have pending while it is open
        qint64 received { 0 };       // every payload byte so far
        qint64 held { 0 };           // what the message keeps now
    };
    struct SenderTotals {
        int open { 0 };
        qint64 held { 0 };
        std::multiset<qint64> budgets;
    };
    using PendingKey = std::pair<HifiSockAddr, udt::Packet::MessageNumber>;

    bool openMessage(const PendingKey& key, NLPacket& firstPart);   // false = refused
    void closeMessage(std::unordered_map<PendingKey, PendingMessage>::iterator it);
    void refuseMessage(std::unordered_map<PendingKey, PendingMessage>::iterator it, const char* reason,
                       const char* boundName, qint64 bound);
    // counts a refusal; true = say it in the log now (at most once a sender a minute, and a few lines a minute)
    bool countRefusal(const SenderKey& sender);
    // limit < 0: none to say
    // boundName: what it was refused at, with %1 for the number ("limit %1 bytes"); null for none
    void sayRefusal(const QSharedPointer<Node>& node, PacketType type, const char* reason, const char* boundName,
                    qint64 bound);
    static bool isVerifiedSource(PacketType type);
    QSharedPointer<Node> nodeWithLocalID(NLPacket::LocalID localID) const;
    QSharedPointer<Node> nodeWithAddress(const HifiSockAddr& address) const;

    void handleVerifiedMessage(QSharedPointer<ReceivedMessage> message, bool justReceived);

    // these are brutal hacks for now - ideally GenericThread / ReceivedPacketProcessor
    // should be changed to have a true event loop and be able to handle our QMetaMethod::invoke
    void registerDirectListenerForTypes(PacketTypeList types, QObject* listener, const char* slot);
    void registerDirectListener(PacketType type, QObject* listener, const char* slot);

    QMetaMethod matchingMethodForListener(PacketType type, QObject* object, const char* slot) const;
    void registerVerifiedListener(PacketType type, QObject* listener, const QMetaMethod& slot, bool deliverPending = false,
                                  MessageLimit limit = MessageLimit());

    QMutex _packetListenerLock;
    QHash<PacketType, Listener> _messageListenerMap;

    bool _shouldDropPackets = false;
    QMutex _directConnectSetMutex;
    QSet<QObject*> _directlyConnectedObjects;

    std::unordered_map<PendingKey, PendingMessage> _pendingMessages;
    std::unordered_map<SenderKey, SenderTotals, SenderKeyHash> _senders;
    std::atomic<qint64> _processPendingBytes { 0 };
    qint64 _processPendingBytesLimit { message_limits::PROCESS_PENDING_BYTES };
    std::atomic<quint64> _refusedMessages { 0 };
    NodeByLocalID _nodeByLocalID;
    NodeByAddress _nodeByAddress;

    // refusals are said once a sender a minute, and a few lines a minute in all
    std::unordered_map<SenderKey, std::chrono::steady_clock::time_point, SenderKeyHash> _lastRefusalLine;
    std::chrono::steady_clock::time_point _refusalMinuteStart;
    int _refusalLinesThisMinute { 0 };
    quint64 _refusalsUnsaid { 0 };
    
    friend class EntityEditPacketSender;
    friend class OctreePacketProcessor;
};

#endif // hifi_PacketReceiver_h
