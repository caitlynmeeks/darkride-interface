//
//  NodeConnectionData.cpp
//  domain-server/src
//
//  Created by Stephen Birarda on 2015-08-24.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "NodeConnectionData.h"

#include <mutex>

#include <QtCore/QDataStream>
#include <QtCore/QElapsedTimer>
#include <QtCore/QLoggingCategory>

Q_LOGGING_CATEGORY(connect_requests, "hifi.domain_server.connect_requests")

void NodeConnectionData::countUnreadable() {
    static const qint64 MSECS_BETWEEN_LINES = 60 * 1000;
    static std::mutex mutex;
    static quint64 dropped = 0;
    static QElapsedTimer sinceLine;
    std::lock_guard<std::mutex> lock(mutex);
    dropped++;
    if (!sinceLine.isValid() || sinceLine.elapsed() >= MSECS_BETWEEN_LINES) {
        qCInfo(connect_requests) << "Dropped" << dropped
                                 << "connect or check-in request(s) that didn't read cleanly, since the last line like this";
        dropped = 0;
        sinceLine.start();
    }
}

NodeConnectionData NodeConnectionData::fromDataStream(QDataStream& dataStream, const HifiSockAddr& senderSockAddr,
                                                      bool isConnectRequest) {
    NodeConnectionData newHeader;
    
    if (isConnectRequest) {
        dataStream >> newHeader.connectUUID;

        // Read out the protocol version signature from the connect message
        char* rawBytes;
        uint length;

        dataStream.readBytes(rawBytes, length);
        newHeader.protocolVersion = QByteArray(rawBytes, length);

        // NOTE: QDataStream::readBytes() - The buffer is allocated using new []. Destroy it with the delete [] operator.
        delete[] rawBytes;

        // read the hardware address sent by the client
        dataStream >> newHeader.hardwareAddress;

        // now the machine fingerprint
        dataStream >> newHeader.machineFingerprint;

        // and the operating system type
        QByteArray compressedSystemInfo;
        dataStream >> compressedSystemInfo;
        if (!compressedSystemInfo.isEmpty()) {
            newHeader.SystemInfo = qUncompress(compressedSystemInfo);
        }

        dataStream >> newHeader.connectReason;

        dataStream >> newHeader.previousConnectionUpTime;
    }

    dataStream >> newHeader.lastPingTimestamp;
    
    dataStream >> newHeader.nodeType
        >> newHeader.publicSockAddr >> newHeader.localSockAddr;

    // the interest list holds at most one entry for each kind of node; its count is checked against that and against
    // the bytes there
    quint32 count = 0;
    dataStream >> count;
    const qint64 bytesLeft = dataStream.device() ? dataStream.device()->bytesAvailable() : 0;
    if (dataStream.status() == QDataStream::Ok && (count > MAX_INTEREST_LIST || (qint64)count > bytesLeft)) {
        dataStream.setStatus(QDataStream::ReadCorruptData);
    }
    for (quint32 i = 0; i < count && dataStream.status() == QDataStream::Ok; i++) {
        NodeType_t interest;
        dataStream >> interest;
        if (dataStream.status() == QDataStream::Ok) {
            newHeader.interestList.append(interest);
        }
    }
    if (dataStream.status() != QDataStream::Ok) {
        newHeader.interestList.clear();
    }

    if (dataStream.status() == QDataStream::Ok) {
        dataStream >> newHeader.placeName;
    }

    // a request that didn't read to its end cleanly isn't acted on
    newHeader.unreadable = dataStream.status() != QDataStream::Ok;

    newHeader.senderSockAddr = senderSockAddr;
    
    if (newHeader.publicSockAddr.getAddress().isNull()) {
        // this node wants to use us its STUN server
        // so set the node public address to whatever we perceive the public address to be
        
        // if the sender is on our box then leave its public address to 0 so that
        // other users attempt to reach it on the same address they have for the domain-server
        if (senderSockAddr.getAddress().isLoopback()) {
            newHeader.publicSockAddr.setAddress(QHostAddress());
        } else {
            newHeader.publicSockAddr.setAddress(senderSockAddr.getAddress());
        }
    }
    
    return newHeader;
}
