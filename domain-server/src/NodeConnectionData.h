//
//  NodeConnectionData.h
//  domain-server/src
//
//  Created by Stephen Birarda on 2015-08-24.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#pragma once

#ifndef hifi_NodeConnectionData_h
#define hifi_NodeConnectionData_h

#include <Node.h>

class NodeConnectionData {
public:
    // the most entries an interest list can hold: one for each kind of node (NodeType.h), with room to spare
    static constexpr quint32 MAX_INTEREST_LIST = 16;

    static NodeConnectionData fromDataStream(QDataStream& dataStream, const HifiSockAddr& senderSockAddr,
                                             bool isConnectRequest = true);

    // counts a request dropped because it didn't read cleanly; one line about them at most once a minute
    static void countUnreadable();

    // the request didn't read cleanly (a length in it can't be true, or it ended early): not acted on, the caller drops it
    bool unreadable { false };
    QUuid connectUUID;
    quint64 lastPingTimestamp{ 0 }; // client-side send time of last connect/domain list request
    NodeType_t nodeType;
    HifiSockAddr publicSockAddr;
    HifiSockAddr localSockAddr;
    HifiSockAddr senderSockAddr;
    QList<NodeType_t> interestList;
    QString placeName;
    QString hardwareAddress;
    QUuid machineFingerprint;
    QString SystemInfo;
    quint32 connectReason;
    quint64 previousConnectionUpTime;
    QByteArray protocolVersion;
};


#endif // hifi_NodeConnectionData_h
