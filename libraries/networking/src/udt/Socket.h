//
//  Socket.h
//  libraries/networking/src/udt
//
//  Created by Stephen Birarda on 2015-07-20.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#pragma once

#ifndef hifi_Socket_h
#define hifi_Socket_h

#include <chrono>
#include <functional>
#include <unordered_map>
#include <mutex>
#include <list>

#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtNetwork/QUdpSocket>

#include "../HifiSockAddr.h"
#include "TCPVegasCC.h"
#include "Connection.h"

//#define UDT_CONNECTION_DEBUG

class UDTTest;

namespace udt {

class BasePacket;
class Packet;
class PacketList;
class SequenceNumber;

using PacketFilterOperator = std::function<bool(const Packet&)>;
using ConnectionCreationFilterOperator = std::function<bool(const HifiSockAddr&)>;

using BasePacketHandler = std::function<void(std::unique_ptr<BasePacket>)>;
using PacketHandler = std::function<void(std::unique_ptr<Packet>)>;
// false = the receiver takes no more of this message (refused, or never started): the connection drops its later parts
using MessageHandler = std::function<bool(std::unique_ptr<Packet>)>;
// refusal: why the connection gave the message up (counted and logged by the receiver), or null when it simply failed
using MessageFailureHandler = std::function<void(HifiSockAddr, udt::Packet::MessageNumber, const char* refusal)>;
// parts that arrived ahead of a late one: the most one sender may have held (asked now and then, kept by its
// connection), and the process's budget for them (bytes > 0 asks to hold that many more, false = refused; bytes < 0
// lets them go)
using MessageAllowanceOperator = std::function<qint64(const HifiSockAddr& from)>;
using MessageHoldOperator = std::function<bool(qint64 bytes)>;

class Socket : public QObject {
    Q_OBJECT

    using Mutex = std::mutex;
    using Lock = std::unique_lock<Mutex>;

public:
    using StatsVector = std::vector<std::pair<HifiSockAddr, ConnectionStats::Stats>>;
    
    Socket(QObject* object = 0, bool shouldChangeSocketOptions = true);
    
    quint16 localPort() const { return _udpSocket.localPort(); }
    
    // Simple functions writing to the socket with no processing
    qint64 writeBasePacket(const BasePacket& packet, const HifiSockAddr& sockAddr);
    qint64 writePacket(const Packet& packet, const HifiSockAddr& sockAddr);
    qint64 writePacket(std::unique_ptr<Packet> packet, const HifiSockAddr& sockAddr);
    qint64 writePacketList(std::unique_ptr<PacketList> packetList, const HifiSockAddr& sockAddr);
    qint64 writeDatagram(const char* data, qint64 size, const HifiSockAddr& sockAddr);
    qint64 writeDatagram(const QByteArray& datagram, const HifiSockAddr& sockAddr);
    
    void bind(const QHostAddress& address, quint16 port = 0);
    void rebind(quint16 port);
    void rebind();

    void setPacketFilterOperator(PacketFilterOperator filterOperator) { _packetFilterOperator = filterOperator; }
    void setPacketHandler(PacketHandler handler) { _packetHandler = handler; }
    void setMessageHandler(MessageHandler handler) { _messageHandler = handler; }
    void setMessageFailureHandler(MessageFailureHandler handler) { _messageFailureHandler = handler; }
    void setMessageHoldOperators(MessageAllowanceOperator allowanceOperator, MessageHoldOperator holdOperator)
        { _messageAllowanceOperator = allowanceOperator; _messageHoldOperator = holdOperator; }
    void setConnectionCreationFilterOperator(ConnectionCreationFilterOperator filterOperator)
        { _connectionCreationFilterOperator = filterOperator; }
    
    void addUnfilteredHandler(const HifiSockAddr& senderSockAddr, BasePacketHandler handler)
        { _unfilteredHandlers[senderSockAddr] = handler; }
    
    void setCongestionControlFactory(std::unique_ptr<CongestionControlVirtualFactory> ccFactory);
    void setConnectionMaxBandwidth(int maxBandwidth);

    bool messageReceived(std::unique_ptr<Packet> packet);
    void messageFailed(Connection* connection, Packet::MessageNumber messageNumber, const char* refusal = nullptr);
    qint64 messageAllowance(const HifiSockAddr& from);
    bool holdMessageBytes(qint64 bytes);
    
    StatsVector sampleStatsForAllConnections();

#if (PR_BUILD || DEV_BUILD)
    void sendFakedHandshakeRequest(const HifiSockAddr& sockAddr);
#endif

signals:
    void clientHandshakeRequestComplete(const HifiSockAddr& sockAddr);

public slots:
    void cleanupConnection(HifiSockAddr sockAddr);
    void clearConnections();
    void handleRemoteAddressChange(HifiSockAddr previousAddress, HifiSockAddr currentAddress);

private slots:
    void readPendingDatagrams();
    void checkForReadyReadBackup();

    void handleSocketError(QAbstractSocket::SocketError socketError);
    void handleStateChanged(QAbstractSocket::SocketState socketState);

private:
    void setSystemBufferSizes();
    void dropMalformedDatagram(const HifiSockAddr& senderSockAddr, qint64 size);
    Connection* findOrCreateConnection(const HifiSockAddr& sockAddr, bool filterCreation = false);
   
    // privatized methods used by UDTTest - they are private since they must be called on the Socket thread
    ConnectionStats::Stats sampleStatsForConnection(const HifiSockAddr& destination);
    
    std::vector<HifiSockAddr> getConnectionSockAddrs();
    void connectToSendSignal(const HifiSockAddr& destinationAddr, QObject* receiver, const char* slot);
    
    qint64 writeDatagramNow(const QByteArray& datagram, const HifiSockAddr& sockAddr);
    Q_INVOKABLE void writeReliablePacket(Packet* packet, const HifiSockAddr& sockAddr);
    Q_INVOKABLE void writeReliablePacketList(PacketList* packetList, const HifiSockAddr& sockAddr);
    
    QUdpSocket _udpSocket { this };
    PacketFilterOperator _packetFilterOperator;
    PacketHandler _packetHandler;
    MessageHandler _messageHandler;
    MessageFailureHandler _messageFailureHandler;
    MessageAllowanceOperator _messageAllowanceOperator;
    MessageHoldOperator _messageHoldOperator;
    ConnectionCreationFilterOperator _connectionCreationFilterOperator;

    Mutex _unreliableSequenceNumbersMutex;
    Mutex _connectionsHashMutex;

    std::unordered_map<HifiSockAddr, BasePacketHandler> _unfilteredHandlers;
    std::unordered_map<HifiSockAddr, SequenceNumber> _unreliableSequenceNumbers;
    std::unordered_map<HifiSockAddr, std::unique_ptr<Connection>> _connectionsHash;

    QTimer* _readyReadBackupTimer { nullptr };

    int _maxBandwidth { -1 };

    std::unique_ptr<CongestionControlVirtualFactory> _ccFactory { new CongestionControlFactory<TCPVegasCC>() };

    bool _shouldChangeSocketOptions { true };

    int _lastPacketSizeRead { 0 };
    int _malformedDatagramsDropped { 0 };
    std::chrono::steady_clock::time_point _lastMalformedDatagramLog;
    SequenceNumber _lastReceivedSequenceNumber;
    HifiSockAddr _lastPacketSockAddr;
    
    friend UDTTest;
};
    
} // namespace udt

#endif // hifi_Socket_h
