//
//  DomainGatekeeper.cpp
//  domain-server/src
//
//  Created by Stephen Birarda on 2015-08-24.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "DomainGatekeeper.h"

#include <openssl/err.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <algorithm>
#include <random>

#include <QDataStream>

#include <AccountManager.h>
#include <Assignment.h>
#include <RegexCompat.h>

#include "DomainServer.h"
#include "DomainServerNodeData.h"
#include <shared/WireStream.h>

using SharedAssignmentPointer = QSharedPointer<Assignment>;

// What the door does with the metaverse's answers about a visitor's public key (api/v1/users/<name>/public_key):
// a key counts this long after the metaverse last answered with it; no answer since (an outage) doesn't renew it
static const quint64 PUBLIC_KEY_LIFETIME_USECS = 24ULL * 60 * 60 * USECS_PER_SECOND;
// after the metaverse says "no", that name's signatures are refused (LoginError) this long, then held as before
static const quint64 REFUSED_PUBLIC_KEY_USECS = 2ULL * 60 * USECS_PER_SECOND;
static const int MAX_REFUSED_PUBLIC_KEYS = 4096;
// a signed-in visitor already in is asked about again this long after their own last answer, so a "no" (a ban, a
// deleted account) reaches people inside too, not only the next arrival; the recheck looks once a minute
static const quint64 PRESENT_PUBLIC_KEY_RECHECK_USECS = 10ULL * 60 * USECS_PER_SECOND;
static const int PUBLIC_KEY_RECHECK_TICK_MSECS = 60 * MSECS_PER_SECOND;
static const int MAX_PUBLIC_KEY_RECHECKS_PER_TICK = 20;
// someone already in is put out only on a second "no" at least this long after the first, so a real ban lands within
// about two minutes and one stray answer puts nobody out of a world mid-ride
static const quint64 PUT_OUT_CONFIRM_USECS = 60ULL * USECS_PER_SECOND;
// time since a stamp, zero if the clock has gone back past it (a key then counts as fresh, never as run out)
static quint64 usecsSince(quint64 now, quint64 then) {
    return now > then ? now - then : 0;
}

DomainGatekeeper::DomainGatekeeper(DomainServer* server) :
    _server(server)
{
    initLocalIDManagement();

    connect(&_publicKeyRecheckTimer, &QTimer::timeout, this, &DomainGatekeeper::recheckPresentPublicKeys);
    _publicKeyRecheckTimer.start(PUBLIC_KEY_RECHECK_TICK_MSECS);
}

void DomainGatekeeper::addPendingAssignedNode(const QUuid& nodeUUID, const QUuid& assignmentUUID, const QString& nodeVersion) {
    _pendingAssignedNodes.emplace(std::piecewise_construct,
                                  std::forward_as_tuple(nodeUUID),
                                  std::forward_as_tuple(assignmentUUID, nodeVersion));
}

QUuid DomainGatekeeper::assignmentUUIDForPendingAssignment(const QUuid& tempUUID) {
    auto it = _pendingAssignedNodes.find(tempUUID);

    if (it != _pendingAssignedNodes.end()) {
        return it->second.getAssignmentUUID();
    } else {
        return QUuid();
    }
}

const NodeSet STATICALLY_ASSIGNED_NODES = NodeSet() << NodeType::AudioMixer << NodeType::AvatarMixer
        << NodeType::EntityServer << NodeType::AssetServer << NodeType::MessagesMixer
        << NodeType::EntityScriptServer << NodeType::PhysicsServer;

void DomainGatekeeper::processConnectRequestPacket(QSharedPointer<ReceivedMessage> message) {
    if (message->getSize() == 0) {
        return;
    }

    QDataStream packetStream(message->getMessage());
    hifi::stream::pin(packetStream);

    // read a NodeConnectionData object from the packet so we can pass around this data while we're inspecting it
    NodeConnectionData nodeConnection = NodeConnectionData::fromDataStream(packetStream, message->getSenderSockAddr());

    QByteArray myProtocolVersion = protocolVersionsSignature();
    if (nodeConnection.protocolVersion != myProtocolVersion) {
        sendProtocolMismatchConnectionDenial(message->getSenderSockAddr());
        return;
    }

    if (nodeConnection.localSockAddr.isNull() || nodeConnection.publicSockAddr.isNull()) {
        qDebug() << "Unexpected data received for node local socket or public socket. Will not allow connection.";
        return;
    }

    static const NodeSet VALID_NODE_TYPES {
        NodeType::AudioMixer, NodeType::AvatarMixer, NodeType::AssetServer, NodeType::EntityServer, NodeType::Agent, NodeType::MessagesMixer, NodeType::EntityScriptServer,
        NodeType::PhysicsServer
    };

    if (!VALID_NODE_TYPES.contains(nodeConnection.nodeType)) {
        qDebug() << "Received an invalid node type with connect request. Will not allow connection from"
            << nodeConnection.senderSockAddr << ": " << nodeConnection.nodeType;
        return;
    }

    // check if this connect request matches an assignment in the queue
    auto pendingAssignment = _pendingAssignedNodes.find(nodeConnection.connectUUID);

    SharedNodePointer node;
    QString username;
    if (pendingAssignment != _pendingAssignedNodes.end()) {
        node = processAssignmentConnectRequest(nodeConnection, pendingAssignment->second);
    } else if (!STATICALLY_ASSIGNED_NODES.contains(nodeConnection.nodeType)) {
        QByteArray usernameSignature;

        if (message->getBytesLeftToRead() > 0) {
            // read username from packet
            packetStream >> username;

            if (message->getBytesLeftToRead() > 0) {
                // read user signature from packet
                packetStream >> usernameSignature;
            }
        }

        node = processAgentConnectRequest(nodeConnection, username, usernameSignature);
    }

    if (node) {
        // set the sending sock addr and node interest set on this node
        DomainServerNodeData* nodeData = static_cast<DomainServerNodeData*>(node->getLinkedData());
        nodeData->setSendingSockAddr(message->getSenderSockAddr());

        // guard against patched agents asking to hear about other agents
        auto safeInterestSet = QSet<NodeType_t>(
            nodeConnection.interestList.begin(),
            nodeConnection.interestList.end()
        );
        if (nodeConnection.nodeType == NodeType::Agent) {
            safeInterestSet.remove(NodeType::Agent);
        }

        nodeData->setNodeInterestSet(safeInterestSet);
        nodeData->setPlaceName(nodeConnection.placeName);

        QMetaEnum metaEnum = QMetaEnum::fromType<LimitedNodeList::ConnectReason>();
        qDebug() << "Allowed connection from node" << uuidStringWithoutCurlyBraces(node->getUUID()) 
            << "on" << message->getSenderSockAddr() 
            << "with MAC" << nodeConnection.hardwareAddress 
            << "and machine fingerprint" << nodeConnection.machineFingerprint 
            << "user" << username 
            << "reason" << QString(metaEnum.valueToKey(nodeConnection.connectReason))
            << "previous connection uptime" << nodeConnection.previousConnectionUpTime/USECS_PER_MSEC << "msec"
            << "sysinfo" << nodeConnection.SystemInfo;

        // signal that we just connected a node so the DomainServer can get it a list
        // and broadcast its presence right away
        emit connectedNode(node, message->getFirstPacketReceiveTime());
    } else {
        qDebug() << "Refusing connection from node at" << message->getSenderSockAddr()
            << "with hardware address" << nodeConnection.hardwareAddress
            << "and machine fingerprint" << nodeConnection.machineFingerprint
            << "sysinfo" << nodeConnection.SystemInfo;
    }
}

NodePermissions DomainGatekeeper::setPermissionsForUser(bool isLocalUser, QString verifiedUsername, const QHostAddress& senderAddress,
                                                        const QString& hardwareAddress, const QUuid& machineFingerprint) {
    NodePermissions userPerms;

    userPerms.setAll(false);

    if (isLocalUser) {
        userPerms |= _server->_settingsManager.getStandardPermissionsForName(NodePermissions::standardNameLocalhost);
#ifdef WANT_DEBUG
        qDebug() << "|  user-permissions: is local user, so:" << userPerms;
#endif
    }

    if (verifiedUsername.isEmpty()) {
        userPerms |= _server->_settingsManager.getStandardPermissionsForName(NodePermissions::standardNameAnonymous);
#ifdef WANT_DEBUG
        qDebug() << "|  user-permissions: unverified or no username for" << userPerms.getID() << ", so:" << userPerms;
#endif
        if (!hardwareAddress.isEmpty() && _server->_settingsManager.hasPermissionsForMAC(hardwareAddress)) {
            // this user comes from a MAC we have in our permissions table, apply those permissions
            userPerms = _server->_settingsManager.getPermissionsForMAC(hardwareAddress);

#ifdef WANT_DEBUG
            qDebug() << "|  user-permissions: specific MAC matches, so:" << userPerms;
#endif
        } else if (_server->_settingsManager.hasPermissionsForMachineFingerprint(machineFingerprint)) {
            userPerms = _server->_settingsManager.getPermissionsForMachineFingerprint(machineFingerprint);
#ifdef WANT_DEBUG
            qDebug() << "| user-permissions: specific Machine Fingerprint matches, so: " << userPerms;
#endif
        } else if (_server->_settingsManager.hasPermissionsForIP(senderAddress)) {
            // this user comes from an IP we have in our permissions table, apply those permissions
            userPerms = _server->_settingsManager.getPermissionsForIP(senderAddress);

#ifdef WANT_DEBUG
            qDebug() << "|  user-permissions: specific IP matches, so:" << userPerms;
#endif
        }
    } else {
        if (_server->_settingsManager.havePermissionsForName(verifiedUsername)) {
            userPerms = _server->_settingsManager.getPermissionsForName(verifiedUsername);
#ifdef WANT_DEBUG
            qDebug() << "|  user-permissions: specific user matches, so:" << userPerms;
#endif
        } else if (!hardwareAddress.isEmpty() && _server->_settingsManager.hasPermissionsForMAC(hardwareAddress)) {
            // this user comes from a MAC we have in our permissions table, apply those permissions
            userPerms = _server->_settingsManager.getPermissionsForMAC(hardwareAddress);

#ifdef WANT_DEBUG
            qDebug() << "|  user-permissions: specific MAC matches, so:" << userPerms;
#endif
        } else if (_server->_settingsManager.hasPermissionsForMachineFingerprint(machineFingerprint)) {
            userPerms = _server->_settingsManager.getPermissionsForMachineFingerprint(machineFingerprint);
#ifdef WANT_DEBUG
            qDebug() << "| user-permissions: specific Machine Fingerprint matches, so: " << userPerms;
#endif
        } else if (_server->_settingsManager.hasPermissionsForIP(senderAddress)) {
            // this user comes from an IP we have in our permissions table, apply those permissions
            userPerms = _server->_settingsManager.getPermissionsForIP(senderAddress);

#ifdef WANT_DEBUG
            qDebug() << "|  user-permissions: specific IP matches, so:" << userPerms;
#endif
        } else {
            // they are logged into metaverse, but we don't have specific permissions for them.
            userPerms |= _server->_settingsManager.getStandardPermissionsForName(NodePermissions::standardNameLoggedIn);
#ifdef WANT_DEBUG
            qDebug() << "|  user-permissions: user is logged-into metaverse, so:" << userPerms;
#endif

            // if this user is a friend of the domain-owner, give them friend's permissions
            if (_domainOwnerFriends.contains(verifiedUsername)) {
                userPerms |= _server->_settingsManager.getStandardPermissionsForName(NodePermissions::standardNameFriends);
#ifdef WANT_DEBUG
                qDebug() << "|  user-permissions: user is friends with domain-owner, so:" << userPerms;
#endif
            }

            // if this user is a known member of a group, give them the implied permissions
            foreach (QUuid groupID, _server->_settingsManager.getGroupIDs()) {
                QUuid rankID = _server->_settingsManager.isGroupMember(verifiedUsername, groupID);
                if (rankID != QUuid()) {
                    userPerms |= _server->_settingsManager.getPermissionsForGroup(groupID, rankID);

                    GroupRank rank = _server->_settingsManager.getGroupRank(groupID, rankID);
#ifdef WANT_DEBUG
                    qDebug() << "|  user-permissions: user " << verifiedUsername << "is in group:" << groupID << " rank:"
                             << rank.name << "so:" << userPerms;
#endif
                }
            }

            // if this user is a known member of a blacklist group, remove the implied permissions
            foreach (QUuid groupID, _server->_settingsManager.getBlacklistGroupIDs()) {
                QUuid rankID = _server->_settingsManager.isGroupMember(verifiedUsername, groupID);
                if (rankID != QUuid()) {
                    QUuid rankID = _server->_settingsManager.isGroupMember(verifiedUsername, groupID);
                    if (rankID != QUuid()) {
                        userPerms &= ~_server->_settingsManager.getForbiddensForGroup(groupID, rankID);

                        GroupRank rank = _server->_settingsManager.getGroupRank(groupID, rankID);
#ifdef WANT_DEBUG
                        qDebug() << "|  user-permissions: user is in blacklist group:" << groupID << " rank:" << rank.name
                                 << "so:" << userPerms;
#endif
                    }
                }
            }
        }

        userPerms.setID(verifiedUsername);
        userPerms.setVerifiedUserName(verifiedUsername);
    }

#ifdef WANT_DEBUG
    qDebug() << "|  user-permissions: final:" << userPerms;
#endif
    return userPerms;
}

void DomainGatekeeper::updateNodePermissions() {
    // If the permissions were changed on the domain-server webpage (and nothing else was), a restart isn't required --
    // we reprocess the permissions map and update the nodes here.  The node list is frequently sent out to all
    // the connected nodes, so these changes are propagated to other nodes.

    QList<SharedNodePointer> nodesToKill;

    auto limitedNodeList = DependencyManager::get<LimitedNodeList>();
    QWeakPointer<LimitedNodeList> limitedNodeListWeak = limitedNodeList;
    limitedNodeList->eachNode([this, limitedNodeListWeak, &nodesToKill](const SharedNodePointer& node){
        // the id and the username in NodePermissions will often be the same, but id is set before
        // authentication and verifiedUsername is only set once they user's key has been confirmed.
        QString verifiedUsername = node->getPermissions().getVerifiedUserName();
        NodePermissions userPerms(NodePermissionsKey(verifiedUsername, QUuid()));

        if (node->getPermissions().isAssignment) {
            // this node is an assignment-client
            userPerms.isAssignment = true;
            userPerms.permissions |= NodePermissions::Permission::canConnectToDomain;
            userPerms.permissions |= NodePermissions::Permission::canAdjustLocks;
            userPerms.permissions |= NodePermissions::Permission::canRezPermanentEntities;
            userPerms.permissions |= NodePermissions::Permission::canRezTemporaryEntities;
            userPerms.permissions |= NodePermissions::Permission::canRezPermanentCertifiedEntities;
            userPerms.permissions |= NodePermissions::Permission::canRezTemporaryCertifiedEntities;
            userPerms.permissions |= NodePermissions::Permission::canWriteToAssetServer;
            userPerms.permissions |= NodePermissions::Permission::canReplaceDomainContent;
            userPerms.permissions |= NodePermissions::Permission::canGetAndSetPrivateUserData;
        } else {
            // at this point we don't have a sending socket for packets from this node - assume it is the active socket
            // or the public socket if we haven't activated a socket for the node yet
            HifiSockAddr connectingAddr = node->getActiveSocket() ? *node->getActiveSocket() : node->getPublicSocket();

            QString hardwareAddress;
            QUuid machineFingerprint;
            bool isLocalUser { false };

            DomainServerNodeData* nodeData = static_cast<DomainServerNodeData*>(node->getLinkedData());
            if (nodeData) {
                hardwareAddress = nodeData->getHardwareAddress();
                machineFingerprint = nodeData->getMachineFingerprint();

                auto sendingAddress = nodeData->getSendingSockAddr().getAddress();
                auto nodeList = limitedNodeListWeak.lock();
                isLocalUser = ((nodeList && sendingAddress == nodeList->getLocalSockAddr().getAddress()) ||
                               sendingAddress == QHostAddress::LocalHost);
            }

            userPerms = setPermissionsForUser(isLocalUser, verifiedUsername, connectingAddr.getAddress(), hardwareAddress, machineFingerprint);
        }

        node->setPermissions(userPerms);

        if (!userPerms.can(NodePermissions::Permission::canConnectToDomain)) {
            qDebug() << "node" << node->getUUID() << "no longer has permission to connect.";
            // hang up on this node
            nodesToKill << node;
        }
    });

    foreach (auto node, nodesToKill) {
        emit killNode(node);
    }
}

SharedNodePointer DomainGatekeeper::processAssignmentConnectRequest(const NodeConnectionData& nodeConnection,
                                                                    const PendingAssignedNodeData& pendingAssignment) {

    // make sure this matches an assignment the DS told us we sent out
    auto it = _pendingAssignedNodes.find(nodeConnection.connectUUID);

    SharedAssignmentPointer matchingQueuedAssignment = SharedAssignmentPointer();

    if (it != _pendingAssignedNodes.end()) {
        // find the matching queued static assignment in DS queue
        matchingQueuedAssignment = _server->dequeueMatchingAssignment(it->second.getAssignmentUUID(), nodeConnection.nodeType);

        if (matchingQueuedAssignment) {
            qDebug() << "Assignment deployed with" << uuidStringWithoutCurlyBraces(nodeConnection.connectUUID)
                << "matches unfulfilled assignment"
                << uuidStringWithoutCurlyBraces(matchingQueuedAssignment->getUUID());
        } else {
            // this is a node connecting to fulfill an assignment that doesn't exist
            // don't reply back to them so they cycle back and re-request an assignment
            qDebug() << "No match for assignment deployed with" << uuidStringWithoutCurlyBraces(nodeConnection.connectUUID);
            return SharedNodePointer();
        }
    } else {
        qDebug() << "No assignment was deployed with UUID" << uuidStringWithoutCurlyBraces(nodeConnection.connectUUID);
        return SharedNodePointer();
    }

    // add the new node
    SharedNodePointer newNode = addVerifiedNodeFromConnectRequest(nodeConnection);

    DomainServerNodeData* nodeData = static_cast<DomainServerNodeData*>(newNode->getLinkedData());

    // set assignment related data on the linked data for this node
    nodeData->setAssignmentUUID(matchingQueuedAssignment->getUUID());
    nodeData->setNodeVersion(it->second.getNodeVersion());
    nodeData->setHardwareAddress(nodeConnection.hardwareAddress);
    nodeData->setMachineFingerprint(nodeConnection.machineFingerprint);
    // client-side send time of last connect/domain list request
    nodeData->setLastDomainCheckinTimestamp(nodeConnection.lastPingTimestamp);
    nodeData->setWasAssigned(true);

    // cleanup the PendingAssignedNodeData for this assignment now that it's connecting
    _pendingAssignedNodes.erase(it);

    NodePermissions userPerms;
    userPerms.isAssignment = true;
    userPerms.permissions |= NodePermissions::Permission::canConnectToDomain;
    // always allow assignment clients to create and destroy entities
    userPerms.permissions |= NodePermissions::Permission::canAdjustLocks;
    userPerms.permissions |= NodePermissions::Permission::canRezPermanentEntities;
    userPerms.permissions |= NodePermissions::Permission::canRezTemporaryEntities;
    userPerms.permissions |= NodePermissions::Permission::canRezPermanentCertifiedEntities;
    userPerms.permissions |= NodePermissions::Permission::canRezTemporaryCertifiedEntities;
    userPerms.permissions |= NodePermissions::Permission::canWriteToAssetServer;
    userPerms.permissions |= NodePermissions::Permission::canReplaceDomainContent;
    userPerms.permissions |= NodePermissions::Permission::canGetAndSetPrivateUserData;
    newNode->setPermissions(userPerms);
    return newNode;
}

const QString MAXIMUM_USER_CAPACITY = "security.maximum_user_capacity";
const QString MAXIMUM_USER_CAPACITY_REDIRECT_LOCATION = "security.maximum_user_capacity_redirect_location";

SharedNodePointer DomainGatekeeper::processAgentConnectRequest(const NodeConnectionData& nodeConnection,
                                                               const QString& username,
                                                               const QByteArray& usernameSignature) {

    auto limitedNodeList = DependencyManager::get<LimitedNodeList>();

    // start with empty permissions
    NodePermissions userPerms(NodePermissionsKey(username, QUuid()));
    userPerms.setAll(false);

    // check if this user is on our local machine - if this is true set permissions to those for a "localhost" connection
    QHostAddress senderHostAddress = nodeConnection.senderSockAddr.getAddress();
    bool isLocalUser =
        (senderHostAddress == limitedNodeList->getLocalSockAddr().getAddress() || senderHostAddress == QHostAddress::LocalHost);

    QString verifiedUsername; // if this remains empty, consider this an anonymous connection attempt
    if (!username.isEmpty()) {
        const QUuid connectionToken = liveConnectionToken(username.toLower());

        if (usernameSignature.isEmpty() || connectionToken.isNull()) {
            // user is attempting to prove their identity to us, but we don't have enough information
            sendConnectionTokenPacket(username, nodeConnection.senderSockAddr);

            // ask for their public key right now to make sure we have it
            requestUserPublicKey(username, true);
            getGroupMemberships(username); // optimistically get started on group memberships
#ifdef WANT_DEBUG
            qDebug() << "stalling login because we have no username-signature:" << username;
#endif
            return SharedNodePointer();
        } else if (verifyUserSignature(username, usernameSignature, nodeConnection.senderSockAddr)) {
            // they sent us a username and the signature verifies it
            getGroupMemberships(username);
            verifiedUsername = username.toLower();
        } else {
            // they sent us a username, but it didn't check out
            requestUserPublicKey(username);
#ifdef WANT_DEBUG
            qDebug() << "stalling login because signature verification failed:" << username;
#endif
            return SharedNodePointer();
        }
    }

    userPerms = setPermissionsForUser(isLocalUser, verifiedUsername, nodeConnection.senderSockAddr.getAddress(),
                                      nodeConnection.hardwareAddress, nodeConnection.machineFingerprint);

    if (!userPerms.can(NodePermissions::Permission::canConnectToDomain)) {
        sendConnectionDeniedPacket("You lack the required permissions to connect to this domain.",
                nodeConnection.senderSockAddr, DomainHandler::ConnectionRefusedReason::NotAuthorized);
#ifdef WANT_DEBUG
        qDebug() << "stalling login due to permissions:" << username;
#endif
        return SharedNodePointer();
    }

    if (!userPerms.can(NodePermissions::Permission::canConnectPastMaxCapacity) && !isWithinMaxCapacity()) {
        // we can't allow this user to connect because we are at max capacity
        QString redirectOnMaxCapacity;

        QVariant redirectOnMaxCapacityVariant =
            _server->_settingsManager.valueForKeyPath(MAXIMUM_USER_CAPACITY_REDIRECT_LOCATION);
        if (redirectOnMaxCapacityVariant.canConvert<QString>()) {
            redirectOnMaxCapacity = redirectOnMaxCapacityVariant.toString();
            qDebug() << "Redirection domain:" << redirectOnMaxCapacity;
        }

        sendConnectionDeniedPacket("Too many connected users.", nodeConnection.senderSockAddr,
                DomainHandler::ConnectionRefusedReason::TooManyUsers, redirectOnMaxCapacity);
#ifdef WANT_DEBUG
        qDebug() << "stalling login due to max capacity:" << username;
#endif
        return SharedNodePointer();
    }

    QUuid existingNodeID;

    // in case this is a node that's failing to connect
    // double check we don't have the same node whose sockets match exactly already in the list
    limitedNodeList->eachNodeBreakable([nodeConnection, username, &existingNodeID](const SharedNodePointer& node){

        if (node->getPublicSocket() == nodeConnection.publicSockAddr && node->getLocalSocket() == nodeConnection.localSockAddr) {
            // we have a node that already has these exact sockets
            // this can occur if a node is failing to connect to the domain

            // remove the old node before adding the new node
            qDebug() << "Deleting existing connection from same sockaddr: " << node->getUUID();
            existingNodeID = node->getUUID();
            return false;
        }

        return true;
    });

    if (!existingNodeID.isNull()) {
        limitedNodeList->killNodeWithUUID(existingNodeID);
    }

    // add the connecting node
    SharedNodePointer newNode = addVerifiedNodeFromConnectRequest(nodeConnection);

    // set the edit rights for this user
    newNode->setPermissions(userPerms);

    // grab the linked data for our new node so we can set the username
    DomainServerNodeData* nodeData = static_cast<DomainServerNodeData*>(newNode->getLinkedData());

    // if we have a username from the connect request, set it on the DomainServerNodeData
    nodeData->setUsername(username);

    // set the hardware address passed in the connect request
    nodeData->setHardwareAddress(nodeConnection.hardwareAddress);

    // set the machine fingerprint passed in the connect request
    nodeData->setMachineFingerprint(nodeConnection.machineFingerprint);

    // set client-side send time of last connect/domain list request
    nodeData->setLastDomainCheckinTimestamp(nodeConnection.lastPingTimestamp);

    // also add an interpolation to DomainServerNodeData so that servers can get username in stats
    nodeData->addOverrideForKey(USERNAME_UUID_REPLACEMENT_STATS_KEY,
                                uuidStringWithoutCurlyBraces(newNode->getUUID()), username);

#ifdef WANT_DEBUG
    qDebug() << "accepting login:" << username;
#endif

    return newNode;
}

SharedNodePointer DomainGatekeeper::addVerifiedNodeFromConnectRequest(const NodeConnectionData& nodeConnection) {
    HifiSockAddr discoveredSocket = nodeConnection.senderSockAddr;
    SharedNetworkPeer connectedPeer = _icePeers.value(nodeConnection.connectUUID);

    if (connectedPeer && connectedPeer->getActiveSocket()) {
        // set their discovered socket to whatever the activated socket on the network peer object was
        discoveredSocket = *connectedPeer->getActiveSocket();
    }

    // create a new node ID for the verified connecting node
    auto nodeID = QUuid::createUuid();

    // add a mapping from connection node ID to ICE peer ID
    // so that we can remove the ICE peer once we see this node connect
    _nodeToICEPeerIDs.insert(nodeID, nodeConnection.connectUUID);

    auto limitedNodeList = DependencyManager::get<LimitedNodeList>();

    Node::LocalID newLocalID = findOrCreateLocalID(nodeID);
    SharedNodePointer newNode = limitedNodeList->addOrUpdateNode(nodeID, nodeConnection.nodeType,
                                                                 nodeConnection.publicSockAddr, nodeConnection.localSockAddr,
                                                                 newLocalID);

    // So that we can send messages to this node at will - we need to activate the correct socket on this node now
    newNode->activateMatchingOrNewSymmetricSocket(discoveredSocket);

    return newNode;
}

void DomainGatekeeper::cleanupICEPeerForNode(const QUuid& nodeID) {
    // remove this node ID from our node to ICE peer ID map
    // and the associated ICE peer (if it still exists)
    auto icePeerID = _nodeToICEPeerIDs.take(nodeID);
    if (!icePeerID.isNull()) {
        _icePeers.remove(icePeerID);
    }
}

bool DomainGatekeeper::verifyUserSignature(const QString& username,
                                           const QByteArray& usernameSignature,
                                           const HifiSockAddr& senderSockAddr) {
    // it's possible this user can be allowed to connect, but we need to check their username signature
    auto lowerUsername = username.toLower();
    const quint64 now = usecTimestampNow();
    UserPublicKey publicKey = _userPublicKeys.value(lowerUsername);
    if (!publicKey.key.isEmpty() && usecsSince(now, publicKey.lastGoodAnswerUsecs) > PUBLIC_KEY_LIFETIME_USECS) {
        // the metaverse hasn't vouched for this key for too long (no answer since): it isn't used until it does again
        qDebug() << "The key of" << lowerUsername << "is past its time since the metaverse's last answer - not used.";
        publicKey = UserPublicKey();
    }

    QByteArray publicKeyArray = publicKey.key;
    bool isOptimisticKey = publicKey.isOptimistic;

    const QUuid connectionToken = liveConnectionToken(lowerUsername);

    if (!publicKeyArray.isEmpty() && !connectionToken.isNull()) {
        // if we do have a public key for the user, check for a signature match

        const unsigned char* publicKeyData = reinterpret_cast<const unsigned char*>(publicKeyArray.constData());

        // first load up the public key into an RSA struct
        RSA* rsaPublicKey = d2i_RSA_PUBKEY(NULL, &publicKeyData, publicKeyArray.size());

        QByteArray lowercaseUsernameUTF8 = lowerUsername.toUtf8();
        QByteArray usernameWithToken = QCryptographicHash::hash(lowercaseUsernameUTF8.append(connectionToken.toRfc4122()),
                                                                QCryptographicHash::Sha256);

        if (rsaPublicKey) {
            int decryptResult = RSA_verify(NID_sha256,
                                           reinterpret_cast<const unsigned char*>(usernameWithToken.constData()),
                                           usernameWithToken.size(),
                                           reinterpret_cast<const unsigned char*>(usernameSignature.constData()),
                                           usernameSignature.size(),
                                           rsaPublicKey);

            if (decryptResult == 1) {
                qDebug() << "Username signature matches for" << username;

                // free up the public key and remove connection token before we return
                RSA_free(rsaPublicKey);
                _connectionTokenHash.remove(lowerUsername);

                return true;

            } else {
                // we only send back a LoginError if this wasn't an "optimistic" key
                // (a key that we hoped would work but is probably stale)

                if (!senderSockAddr.isNull() && !isOptimisticKey) {
                    qDebug() << "Error decrypting username signature for" << username << "- denying connection.";
                    sendConnectionDeniedPacket("Error decrypting username signature.", senderSockAddr,
                        DomainHandler::ConnectionRefusedReason::LoginError);
                } else if (!senderSockAddr.isNull()) {
                    qDebug() << "Error decrypting username signature for" << username << "with optimisitic key -"
                        << "re-requesting public key and delaying connection";
                }

                // free up the public key, we don't need it anymore
                RSA_free(rsaPublicKey);
            }

        } else {

            // we can't let this user in since we couldn't convert their public key to an RSA key we could use
            if (!senderSockAddr.isNull()) {
                qDebug() << "Couldn't convert data to RSA key for" << username << "- denying connection.";
                sendConnectionDeniedPacket("Couldn't convert data to RSA key.", senderSockAddr,
                    DomainHandler::ConnectionRefusedReason::LoginError);
            }
        }
    } else if (!senderSockAddr.isNull()) {
        auto refused = _refusedPublicKeys.constFind(lowerUsername);
        if (publicKeyArray.isEmpty() && refused != _refusedPublicKeys.constEnd() &&
            usecsSince(now, refused.value()) < REFUSED_PUBLIC_KEY_USECS) {
            // the metaverse said "no" to this name's key: a refusal, not a silent wait, so the visitor's app makes a new
            // key pair and uploads it after a few (DomainHandler); the fetch below then brings the new key
            qDebug() << "The metaverse refused the key of" << lowerUsername << "- denying connection.";
            sendConnectionDeniedPacket("Your sign-in key wasn't recognized.", senderSockAddr,
                DomainHandler::ConnectionRefusedReason::LoginError);
        } else {
            qDebug() << "Insufficient data to decrypt username signature - delaying connection.";
        }
    }

    requestUserPublicKey(username); // no joy.  maybe next time?
    return false;
}

bool DomainGatekeeper::isWithinMaxCapacity() {
    // find out what our maximum capacity is
    QVariant maximumUserCapacityVariant =
        _server->_settingsManager.valueForKeyPath(MAXIMUM_USER_CAPACITY);
    unsigned int maximumUserCapacity = maximumUserCapacityVariant.isValid() ? maximumUserCapacityVariant.toUInt() : 0;

    if (maximumUserCapacity > 0) {
        unsigned int connectedUsers = _server->countConnectedUsers();

        if (connectedUsers >= maximumUserCapacity) {
            qDebug() << connectedUsers << "/" << maximumUserCapacity << "users connected, denying new connection.";
            return false;
        }

        qDebug() << connectedUsers << "/" << maximumUserCapacity << "users connected, allowing new connection.";
    }

    return true;
}

void DomainGatekeeper::requestUserPublicKey(const QString& username, bool isOptimistic) {
    // don't request public keys for the standard psuedo-account-names
    if (NodePermissions::standardNames.contains(username, Qt::CaseInsensitive)) {
        return;
    }

    QString lowerUsername = username.toLower();
    if (_inFlightPublicKeyRequests.contains(lowerUsername)) {
        // public-key request for this username is already flight, not rerequesting
        return;
    }
    _inFlightPublicKeyRequests.insert(lowerUsername, isOptimistic);

    // even if we have a public key for them right now, request a new one in case it has just changed
    JSONCallbackParameters callbackParams;
    callbackParams.callbackReceiver = this;
    callbackParams.jsonCallbackMethod = "publicKeyJSONCallback";
    callbackParams.errorCallbackMethod = "publicKeyJSONErrorCallback";


    const QString USER_PUBLIC_KEY_PATH = "api/v1/users/%1/public_key";

    qDebug().nospace() << "Requesting " << (isOptimistic ? "optimistic " : " ") << "public key for user " << username;

    DependencyManager::get<AccountManager>()->sendRequest(USER_PUBLIC_KEY_PATH.arg(username),
                                              AccountManagerAuth::None,
                                              QNetworkAccessManager::GetOperation, callbackParams);
}

QString extractUsernameFromPublicKeyRequest(QNetworkReply* requestReply) {
    // extract the username from the request url
    QString username;
    const QString PUBLIC_KEY_URL_REGEX_STRING = "api\\/v1\\/users\\/([A-Za-z0-9_\\.]+)\\/public_key";
    static const QRegularExpression PUBLIC_KEY_URL_REGEX = regex_compat::search(PUBLIC_KEY_URL_REGEX_STRING);
    const QRegularExpressionMatch usernameMatch = PUBLIC_KEY_URL_REGEX.match(requestReply->url().toString());
    if (usernameMatch.hasMatch()) {
        username = usernameMatch.captured(1);
    }
    return username.toLower();
}

// The key route's own answers are JSON objects with a "status": "success" with the key, or "fail" with a 4xx (no
// account, no key on record, an account the metaverse won't vouch for). Anything else (a timeout, no connection, a
// 5xx, 408 or 429, a page from something in between such as a proxy's or a CDN's, a route the metaverse doesn't
// have) is no answer: it never forgets a key or puts anyone out, and never renews a key either.
static QJsonObject keyRouteAnswer(const QByteArray& body) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
    return parseError.error == QJsonParseError::NoError && document.isObject() ? document.object() : QJsonObject();
}

void DomainGatekeeper::publicKeyJSONCallback(QNetworkReply* requestReply) {
    QString username = extractUsernameFromPublicKeyRequest(requestReply);
    bool isOptimisticKey = _inFlightPublicKeyRequests.take(username);
    if (username.isEmpty()) {
        return;
    }

    // pull the public key as a QByteArray from this response
    const QJsonObject jsonObject = keyRouteAnswer(requestReply->readAll());
    const QString JSON_DATA_KEY = "data";
    const QString JSON_PUBLIC_KEY_KEY = "public_key";
    const QByteArray key = jsonObject["status"].toString() == "success"
        ? QByteArray::fromBase64(jsonObject[JSON_DATA_KEY].toObject()[JSON_PUBLIC_KEY_KEY].toString().toUtf8())
        : QByteArray();
    if (key.isEmpty()) {
        qDebug() << "The answer about the key of" << username << "gave no key - taken for no answer.";
        return;
    }

    qDebug().nospace() << "Extracted " << (isOptimisticKey ? "optimistic " : " ") << "public key for " << username;

    UserPublicKey& publicKey = _userPublicKeys[username];
    publicKey.key = key;
    publicKey.isOptimistic = isOptimisticKey;
    publicKey.lastGoodAnswerUsecs = usecTimestampNow();
    _refusedPublicKeys.remove(username);
    if (_pendingPutOuts.remove(username) > 0) {
        qWarning() << "The metaverse gave the key of" << username << "again after a \"no\": nobody is put out.";
    }
}

void DomainGatekeeper::publicKeyJSONErrorCallback(QNetworkReply* requestReply) {
    QString username = extractUsernameFromPublicKeyRequest(requestReply);
    _inFlightPublicKeyRequests.remove(username);
    if (username.isEmpty()) {
        return;
    }

    // "No" is the key route's own refusal: a 4xx (not 408 or 429, which say "later") whose answer says "fail".
    // Anything else is no answer (keyRouteAnswer): a key it gave before stays, and nobody is put out.
    const int status = requestReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 400 && status < 500 && status != 408 && status != 429 &&
        keyRouteAnswer(requestReply->readAll())["status"].toString() == "fail") {
        refusePublicKey(username, status);
    } else {
        qDebug() << "No answer from the metaverse about the key of" << username << "-" << requestReply->error()
                 << "HTTP" << status << "- a key it gave before stays.";
    }
}

void DomainGatekeeper::refusePublicKey(const QString& lowerUsername, int httpStatus) {
    const quint64 now = usecTimestampNow();
    const bool hadKey = !_userPublicKeys.value(lowerUsername).key.isEmpty();
    _userPublicKeys.remove(lowerUsername);

    // a bounded table: written only from the metaverse's answers, and each entry lives a short while
    if (_refusedPublicKeys.size() >= MAX_REFUSED_PUBLIC_KEYS && !_refusedPublicKeys.contains(lowerUsername)) {
        for (auto it = _refusedPublicKeys.begin(); it != _refusedPublicKeys.end();) {
            it = (usecsSince(now, it.value()) >= REFUSED_PUBLIC_KEY_USECS) ? _refusedPublicKeys.erase(it) : std::next(it);
        }
    }
    const bool remembered = _refusedPublicKeys.size() < MAX_REFUSED_PUBLIC_KEYS || _refusedPublicKeys.contains(lowerUsername);
    if (remembered) {
        _refusedPublicKeys[lowerUsername] = now;
    }

    // anyone in under that name (put out outside eachNode: putting a node out takes the node list's lock)
    QList<SharedNodePointer> present;
    DependencyManager::get<LimitedNodeList>()->eachNode([&lowerUsername, &present](const SharedNodePointer& node) {
        if (!node->getPermissions().isAssignment &&
            node->getPermissions().getVerifiedUserName().compare(lowerUsername, Qt::CaseInsensitive) == 0) {
            present << node;
        }
    });

    if (present.isEmpty()) {
        _pendingPutOuts.remove(lowerUsername);
        if (hadKey) {
            qWarning() << "The metaverse refused the key of" << lowerUsername << "( HTTP" << httpStatus << "): key forgotten,"
                       << (remembered ? "signatures refused for a while." : "refusal table full, not remembered.");
        } else {
            // any made-up name in a connect request gets here: not at warning level, so nobody outside fills the log
            qDebug() << "The metaverse refused the key of" << lowerUsername << "( HTTP" << httpStatus << "): no key on record,"
                     << "nobody in under it.";
        }
        return;
    }

    // someone already in is put out only when a second "no" confirms the first at least PUT_OUT_CONFIRM_USECS later
    auto pending = _pendingPutOuts.constFind(lowerUsername);
    if (pending == _pendingPutOuts.constEnd()) {
        _pendingPutOuts[lowerUsername] = now;
        qWarning() << "The metaverse refused the key of" << lowerUsername << "( HTTP" << httpStatus << ") with"
                   << present.size() << "in under it: key forgotten; they are put out if it says no again a minute from now.";
        return;
    }
    if (usecsSince(now, pending.value()) < PUT_OUT_CONFIRM_USECS) {
        qDebug() << "The metaverse refused the key of" << lowerUsername << "again within a minute of the first:"
                 << "the confirming answer comes from the next recheck.";
        return;
    }
    _pendingPutOuts.remove(lowerUsername);
    qWarning() << "The metaverse refused the key of" << lowerUsername << "again ( HTTP" << httpStatus << "):"
               << present.size() << "in under it put out.";
    foreach (auto node, present) {
        emit killNode(node);
    }
}

void DomainGatekeeper::recheckPresentPublicKeys() {
    const quint64 now = usecTimestampNow();

    // signed-in visitors already in whose turn has come: PRESENT_PUBLIC_KEY_RECHECK_USECS after their own last answer
    // (or last ask), so they are asked about one by one rather than all at once; a crowd that came in together is
    // asked about at most MAX_PUBLIC_KEY_RECHECKS_PER_TICK a tick, the longest waiting first; a first "no" waiting for
    // its confirmation goes ahead of everyone, once a minute has passed since the "no" and since the last ask
    QSet<QString> present;
    QVector<QPair<quint64, QString>> due;  // (last answer or ask, name): 0 for a confirmation
    DependencyManager::get<LimitedNodeList>()->eachNode([this, now, &present, &due](const SharedNodePointer& node) {
        if (node->getPermissions().isAssignment) {
            return;
        }
        const QString lowerUsername = node->getPermissions().getVerifiedUserName().toLower();
        if (lowerUsername.isEmpty() || present.contains(lowerUsername)) {
            return;
        }
        present.insert(lowerUsername);
        auto it = _userPublicKeys.constFind(lowerUsername);
        auto pending = _pendingPutOuts.constFind(lowerUsername);
        if (pending != _pendingPutOuts.constEnd()) {
            const quint64 lastAsked = it != _userPublicKeys.constEnd() ? it->lastAskedUsecs : 0;
            if (usecsSince(now, pending.value()) >= PUT_OUT_CONFIRM_USECS &&
                usecsSince(now, lastAsked) >= PUT_OUT_CONFIRM_USECS) {
                due.append({ 0, lowerUsername });
            }
            return;
        }
        const quint64 last = it != _userPublicKeys.constEnd() ? qMax(it->lastGoodAnswerUsecs, it->lastAskedUsecs) : 0;
        if (usecsSince(now, last) >= PRESENT_PUBLIC_KEY_RECHECK_USECS) {
            due.append({ last, lowerUsername });
        }
    });
    std::sort(due.begin(), due.end());
    for (int i = 0; i < due.size() && i < MAX_PUBLIC_KEY_RECHECKS_PER_TICK; ++i) {
        // stamped even with no key on record (an entry with no key is used as none), so the ask isn't repeated each tick
        _userPublicKeys[due[i].second].lastAskedUsecs = now;
        requestUserPublicKey(due[i].second);
    }

    // forget what has run out: refusals after their while, confirmations for people who have gone, and the keys of
    // people not here that the metaverse hasn't vouched for in PUBLIC_KEY_LIFETIME_USECS
    for (auto it = _refusedPublicKeys.begin(); it != _refusedPublicKeys.end();) {
        it = (usecsSince(now, it.value()) >= REFUSED_PUBLIC_KEY_USECS) ? _refusedPublicKeys.erase(it) : std::next(it);
    }
    for (auto it = _pendingPutOuts.begin(); it != _pendingPutOuts.end();) {
        it = !present.contains(it.key()) ? _pendingPutOuts.erase(it) : std::next(it);
    }
    for (auto it = _userPublicKeys.begin(); it != _userPublicKeys.end();) {
        const bool stale = !present.contains(it.key()) && usecsSince(now, it->lastGoodAnswerUsecs) > PUBLIC_KEY_LIFETIME_USECS;
        it = stale ? _userPublicKeys.erase(it) : std::next(it);
    }
}

void DomainGatekeeper::sendProtocolMismatchConnectionDenial(const HifiSockAddr& senderSockAddr) {
    // Only a 1.0 app shows this text (it puts it under "Unable to connect to the location you are visiting."); 1.1 and
    // later show their own sentence for a mismatch. A 1.0 app is always the older side, so the text says to update.
    QString protocolVersionError = "This world runs a newer version of Darkride. Download it at darkride.ai/download";

    qDebug() << "Protocol Version mismatch - denying connection. Domain version:" << QCoreApplication::applicationVersion();

    sendConnectionDeniedPacket(protocolVersionError, senderSockAddr,
                               DomainHandler::ConnectionRefusedReason::ProtocolMismatch);
}

void DomainGatekeeper::sendConnectionDeniedPacket(const QString& reason, const HifiSockAddr& senderSockAddr,
                                                  DomainHandler::ConnectionRefusedReason reasonCode,
                                                  QString extraInfo) {
    // this is an agent and we've decided we won't let them connect - send them a packet to deny connection
    QByteArray utfReasonString = reason.toUtf8();
    quint16 reasonSize = utfReasonString.size();

    QByteArray utfExtraInfo = extraInfo.toUtf8();
    quint16 extraInfoSize = utfExtraInfo.size();

    // setup the DomainConnectionDenied packet
    auto connectionDeniedPacket = NLPacket::create(PacketType::DomainConnectionDenied,
                                            sizeof(uint8_t) + // reasonCode
                                            reasonSize + sizeof(reasonSize) +
                                            extraInfoSize + sizeof(extraInfoSize));

    // pack in the reason the connection was denied (the client displays this)
    uint8_t reasonCodeWire = (uint8_t)reasonCode;
    connectionDeniedPacket->writePrimitive(reasonCodeWire);
    connectionDeniedPacket->writePrimitive(reasonSize);
    connectionDeniedPacket->write(utfReasonString);

    // write the extra info as well
    connectionDeniedPacket->writePrimitive(extraInfoSize);
    connectionDeniedPacket->write(utfExtraInfo);

    // send the packet off
    DependencyManager::get<LimitedNodeList>()->sendPacket(std::move(connectionDeniedPacket), senderSockAddr);
}

// A sign-in challenge is good for this long: time for a client to sign it and retry while its public key comes from the
// metaverse. A client that's too late is sent a new one.
static const quint64 CONNECTION_TOKEN_LIFETIME_USECS = 30 * USECS_PER_SECOND;

QUuid DomainGatekeeper::liveConnectionToken(const QString& lowerUsername) {
    auto it = _connectionTokenHash.find(lowerUsername);
    if (it == _connectionTokenHash.end()) {
        return QUuid();
    }
    if (usecTimestampNow() - it->issuedUsecs > CONNECTION_TOKEN_LIFETIME_USECS) {
        _connectionTokenHash.erase(it);
        return QUuid();
    }
    return it->token;
}

void DomainGatekeeper::sendConnectionTokenPacket(const QString& username, const HifiSockAddr& senderSockAddr) {
    const quint64 now = usecTimestampNow();

    // challenges nobody answered, so names sent once and never again don't pile up
    if (now - _lastConnectionTokenSweepUsecs > CONNECTION_TOKEN_LIFETIME_USECS) {
        _lastConnectionTokenSweepUsecs = now;
        for (auto it = _connectionTokenHash.begin(); it != _connectionTokenHash.end();) {
            it = now - it->issuedUsecs > CONNECTION_TOKEN_LIFETIME_USECS ? _connectionTokenHash.erase(it) : std::next(it);
        }
    }

    // get the existing connection token or create a new one
    const QString lowerUsername = username.toLower();
    QUuid connectionToken = liveConnectionToken(lowerUsername);

    if (connectionToken.isNull()) {
        connectionToken = QUuid::createUuid();
        _connectionTokenHash.insert(lowerUsername, { connectionToken, now });
    }

    // setup a static connection token packet
    static auto connectionTokenPacket = NLPacket::create(PacketType::DomainServerConnectionToken, NUM_BYTES_RFC4122_UUID);

    // reset the packet before each time we send
    connectionTokenPacket->reset();

    // write the connection token
    connectionTokenPacket->write(connectionToken.toRfc4122());

    // send off the packet unreliably
    DependencyManager::get<LimitedNodeList>()->sendUnreliablePacket(*connectionTokenPacket, senderSockAddr);
}

const int NUM_PEER_PINGS_BEFORE_DELETE = 2000 / UDP_PUNCH_PING_INTERVAL_MS;

void DomainGatekeeper::pingPunchForConnectingPeer(const SharedNetworkPeer& peer) {

    if (peer->getConnectionAttempts() >= NUM_PEER_PINGS_BEFORE_DELETE) {
        // we've reached the maximum number of ping attempts
        qDebug() << "Maximum number of ping attempts reached for peer with ID" << peer->getUUID();
        qDebug() << "Removing from list of connecting peers.";

        _icePeers.remove(peer->getUUID());
    } else {
        auto limitedNodeList = DependencyManager::get<LimitedNodeList>();

        // send the ping packet to the local and public sockets for this node
        auto localPingPacket = limitedNodeList->constructICEPingPacket(PingType::Local, limitedNodeList->getSessionUUID());
        limitedNodeList->sendPacket(std::move(localPingPacket), peer->getLocalSocket());

        auto publicPingPacket = limitedNodeList->constructICEPingPacket(PingType::Public, limitedNodeList->getSessionUUID());
        limitedNodeList->sendPacket(std::move(publicPingPacket), peer->getPublicSocket());

        peer->incrementConnectionAttempts();
    }
}

void DomainGatekeeper::handlePeerPingTimeout() {
    NetworkPeer* senderPeer = qobject_cast<NetworkPeer*>(sender());

    if (senderPeer) {
        SharedNetworkPeer sharedPeer = _icePeers.value(senderPeer->getUUID());

        if (sharedPeer && !sharedPeer->getActiveSocket()) {
            pingPunchForConnectingPeer(sharedPeer);
        }
    }
}

void DomainGatekeeper::processICEPeerInformationPacket(QSharedPointer<ReceivedMessage> message) {
    // loop through the packet and pull out network peers
    // any peer we don't have we add to the hash, otherwise we update
    QDataStream iceResponseStream(message->getMessage());
    hifi::stream::pin(iceResponseStream);

    auto receivedPeer = SharedNetworkPeer::create();
    iceResponseStream >> *receivedPeer;

    if (!_icePeers.contains(receivedPeer->getUUID())) {
        qCDebug(domain_server_ice) << "New peer requesting ICE connection being added to hash -" << *receivedPeer;
        _icePeers[receivedPeer->getUUID()] = receivedPeer;

        // make sure we know when we should ping this peer
        connect(receivedPeer.data(), &NetworkPeer::pingTimerTimeout, this, &DomainGatekeeper::handlePeerPingTimeout);

        // immediately ping the new peer, and start a timer to continue pinging it until we connect to it
        receivedPeer->startPingTimer();

        qCDebug(domain_server_ice) << "Sending ping packets to establish connectivity with ICE peer with ID"
            << receivedPeer->getUUID();

        pingPunchForConnectingPeer(receivedPeer);
    }
}

void DomainGatekeeper::processICEPingPacket(QSharedPointer<ReceivedMessage> message) {
    auto limitedNodeList = DependencyManager::get<LimitedNodeList>();

    // before we respond to this ICE ping packet, make sure we have a peer in the list that matches
    QUuid icePeerID = QUuid::fromRfc4122({ message->getRawMessage(), NUM_BYTES_RFC4122_UUID });

    if (_icePeers.contains(icePeerID)) {
        auto pingReplyPacket = limitedNodeList->constructICEPingReplyPacket(*message, limitedNodeList->getSessionUUID());

        limitedNodeList->sendPacket(std::move(pingReplyPacket), message->getSenderSockAddr());
    }
}

void DomainGatekeeper::processICEPingReplyPacket(QSharedPointer<ReceivedMessage> message) {
    QDataStream packetStream(message->getMessage());
    hifi::stream::pin(packetStream);

    QUuid nodeUUID;
    packetStream >> nodeUUID;

    SharedNetworkPeer sendingPeer = _icePeers.value(nodeUUID);

    if (sendingPeer) {
        // we had this NetworkPeer in our connecting list - add the right sock addr to our connected list
        sendingPeer->activateMatchingOrNewSymmetricSocket(message->getSenderSockAddr());
    }
}

void DomainGatekeeper::getGroupMemberships(const QString& username) {
    // loop through the groups mentioned on the settings page and ask if this user is in each.  The replies
    // will be received asynchronously and permissions will be updated as the answers come in.

    QJsonObject json;
    QSet<QString> groupIDSet;
    foreach (QUuid groupID, _server->_settingsManager.getGroupIDs() + _server->_settingsManager.getBlacklistGroupIDs()) {
        groupIDSet += groupID.toString().mid(1,36);
    }

    if (groupIDSet.isEmpty()) {
        // if no groups are in the permissions settings, don't ask who is in which groups.
        return;
    }

    QJsonArray groupIDs = QJsonArray::fromStringList(groupIDSet.values());
    json["groups"] = groupIDs;

    // if we've already asked, wait for the answer before asking again
    QString lowerUsername = username.toLower();
    if (_inFlightGroupMembershipsRequests.contains(lowerUsername)) {
        // public-key request for this username is already flight, not rerequesting
        return;
    }
    _inFlightGroupMembershipsRequests += lowerUsername;


    JSONCallbackParameters callbackParams;
    callbackParams.callbackReceiver = this;
    callbackParams.jsonCallbackMethod = "getIsGroupMemberJSONCallback";
    callbackParams.errorCallbackMethod = "getIsGroupMemberErrorCallback";

    const QString GET_IS_GROUP_MEMBER_PATH = "api/v1/groups/members/%2";
    DependencyManager::get<AccountManager>()->sendRequest(GET_IS_GROUP_MEMBER_PATH.arg(username),
                                                          AccountManagerAuth::Required,
                                                          QNetworkAccessManager::PostOperation, callbackParams,
                                                          QJsonDocument(json).toJson());

}

QString extractUsernameFromGroupMembershipsReply(QNetworkReply* requestReply) {
    // extract the username from the request url
    QString username;
    const QString GROUP_MEMBERSHIPS_URL_REGEX_STRING = "api\\/v1\\/groups\\/members\\/([A-Za-z0-9_\\.]+)";
    static const QRegularExpression GROUP_MEMBERSHIPS_URL_REGEX = regex_compat::search(GROUP_MEMBERSHIPS_URL_REGEX_STRING);
    const QRegularExpressionMatch usernameMatch = GROUP_MEMBERSHIPS_URL_REGEX.match(requestReply->url().toString());
    if (usernameMatch.hasMatch()) {
        username = usernameMatch.captured(1);
    }
    return username.toLower();
}

void DomainGatekeeper::getIsGroupMemberJSONCallback(QNetworkReply* requestReply) {
    // {
    //     "data":{
    //         "username":"sethalves",
    //         "groups":{
    //             "fd55479a-265d-4990-854e-3d04214ad1b0":{
    //                 "name":"Blerg Blah",
    //                 "rank":{
    //                     "name":"admin",
    //                     "order":1
    //                 }
    //             }
    //         }
    //     },
    //     "status":"success"
    // }

    QJsonObject jsonObject = QJsonDocument::fromJson(requestReply->readAll()).object();
    if (jsonObject["status"].toString() == "success") {
        QJsonObject data = jsonObject["data"].toObject();
        QJsonObject groups = data["groups"].toObject();
        QString username = data["username"].toString();
        _server->_settingsManager.clearGroupMemberships(username);
        foreach (auto groupID, groups.keys()) {
            QJsonObject group = groups[groupID].toObject();
            QJsonObject rank = group["rank"].toObject();
            QUuid rankID = QUuid(rank["id"].toString());
            _server->_settingsManager.recordGroupMembership(username, QUuid(groupID), rankID);
        }
    } else {
        qDebug() << "getIsGroupMember api call returned:" << QJsonDocument(jsonObject).toJson(QJsonDocument::Compact);
    }

    _inFlightGroupMembershipsRequests.remove(extractUsernameFromGroupMembershipsReply(requestReply));
}

void DomainGatekeeper::getIsGroupMemberErrorCallback(QNetworkReply* requestReply) {
    qDebug() << "getIsGroupMember api call failed:" << requestReply->error();
    _inFlightGroupMembershipsRequests.remove(extractUsernameFromGroupMembershipsReply(requestReply));
}

void DomainGatekeeper::getDomainOwnerFriendsList() {
    JSONCallbackParameters callbackParams;
    callbackParams.callbackReceiver = this;
    callbackParams.jsonCallbackMethod = "getDomainOwnerFriendsListJSONCallback";
    callbackParams.errorCallbackMethod = "getDomainOwnerFriendsListErrorCallback";

    const QString GET_FRIENDS_LIST_PATH = "api/v1/user/friends";
    if (DependencyManager::get<AccountManager>()->hasValidAccessToken()) {
        DependencyManager::get<AccountManager>()->sendRequest(GET_FRIENDS_LIST_PATH, AccountManagerAuth::Required,
                                                              QNetworkAccessManager::GetOperation, callbackParams, QByteArray(),
                                                              NULL, QVariantMap());
    }

}

void DomainGatekeeper::getDomainOwnerFriendsListJSONCallback(QNetworkReply* requestReply) {
    // {
    //     status: "success",
    //     data: {
    //         friends: [
    //             "chris",
    //             "freidrica",
    //             "G",
    //             "huffman",
    //             "leo",
    //             "philip",
    //             "ryan",
    //             "sam",
    //             "ZappoMan"
    //         ]
    //     }
    // }
    QJsonObject jsonObject = QJsonDocument::fromJson(requestReply->readAll()).object();
    if (jsonObject["status"].toString() == "success") {
        _domainOwnerFriends.clear();
        QJsonArray friends = jsonObject["data"].toObject()["friends"].toArray();
        for (int i = 0; i < friends.size(); i++) {
            _domainOwnerFriends += friends.at(i).toString().toLower();
        }
    } else {
        qDebug() << "getDomainOwnerFriendsList api call returned:" << QJsonDocument(jsonObject).toJson(QJsonDocument::Compact);
    }
}

void DomainGatekeeper::getDomainOwnerFriendsListErrorCallback(QNetworkReply* requestReply) {
    qDebug() << "getDomainOwnerFriendsList api call failed:" << requestReply->error();
}

void DomainGatekeeper::refreshGroupsCache() {
    // if agents are connected to this domain, refresh our cached information about groups and memberships in such.
    getDomainOwnerFriendsList();

    auto nodeList = DependencyManager::get<LimitedNodeList>();
    nodeList->eachNode([this](const SharedNodePointer& node) {
        if (!node->getPermissions().isAssignment) {
            // this node is an agent
            QString verifiedUserName = node->getPermissions().getVerifiedUserName();
            if (!verifiedUserName.isEmpty()) {
                getGroupMemberships(verifiedUserName);
            }
        }
    });

    _server->_settingsManager.apiRefreshGroupInformation();

    updateNodePermissions();

#if WANT_DEBUG
    _server->_settingsManager.debugDumpGroupsState();
#endif
}

void DomainGatekeeper::initLocalIDManagement() {
    std::uniform_int_distribution<quint16> sixteenBitRand;
    std::random_device randomDevice;
    std::default_random_engine engine { randomDevice() };
    _currentLocalID = sixteenBitRand(engine);
    // Ensure increment is odd.
    _idIncrement = sixteenBitRand(engine) | 1;
}

Node::LocalID DomainGatekeeper::findOrCreateLocalID(const QUuid& uuid) {
    auto existingLocalIDIt = _uuidToLocalID.find(uuid);
    if (existingLocalIDIt != _uuidToLocalID.end()) {
        return existingLocalIDIt->second;
    }

    assert(_localIDs.size() < std::numeric_limits<LocalIDs::value_type>::max() - 2);

    Node::LocalID newLocalID;
    do {
        newLocalID = _currentLocalID;
        _currentLocalID += _idIncrement;
    } while (newLocalID == Node::NULL_LOCAL_ID || _localIDs.find(newLocalID) != _localIDs.end());

    _uuidToLocalID.emplace(uuid, newLocalID);
    _localIDs.insert(newLocalID);
    return newLocalID;
}
