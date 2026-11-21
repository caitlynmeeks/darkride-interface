//
//  MessagesClient.cpp
//  libraries/networking/src
//
//  Created by Brad hefta-Gaub on 11/16/2015.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "MessagesClient.h"

#include <cstdint>

#include <QtCore/QBuffer>
#include <QtCore/QThread>

#include <ThreadHelpers.h>

#include "MessageSendCheck.h"
#include "NetworkLogging.h"
#include "NodeList.h"
#include "PacketReceiver.h"

MessagesClient::MessagesClient() {
    setCustomDeleter([](Dependency* dependency){
        static_cast<MessagesClient*>(dependency)->deleteLater();
    });
    auto nodeList = DependencyManager::get<NodeList>();
    auto& packetReceiver = nodeList->getPacketReceiver();
    // from the messages mixer (scripts' messages, in an app, an agent or a script server), or the entity server (the
    // native editor's entity list)
    packetReceiver.registerListener(PacketType::MessagesData, this, "handleMessagesPacket", false,
                                    MessageLimit::fromNodeTypes({ { NodeType::MessagesMixer, message_limits::MESSAGES_DATA_BYTES },
                                                                  { NodeType::EntityServer, message_limits::ENTITY_LIST_BYTES } },
                                                                message_limits::MESSAGES_FROM_MIXER_SENDER_BYTES));
    connect(nodeList.data(), &LimitedNodeList::nodeActivated, this, &MessagesClient::handleNodeActivated);
}

void MessagesClient::decodeMessagesPacket(QSharedPointer<ReceivedMessage> receivedMessage, QString& channel, 
                                                bool& isText, QString& message, QByteArray& data, QUuid& senderID) {
    quint16 channelLength;
    receivedMessage->readPrimitive(&channelLength);
    auto channelData = receivedMessage->read(channelLength);
    channel = QString::fromUtf8(channelData);

    receivedMessage->readPrimitive(&isText);

    quint32 messageLength;
    receivedMessage->readPrimitive(&messageLength);
    auto messageData = receivedMessage->read(messageLength);
    if (isText) {
        message = QString::fromUtf8(messageData);
    } else {
        data = messageData;
    }

    QByteArray bytesSenderID = receivedMessage->read(NUM_BYTES_RFC4122_UUID);
    if (bytesSenderID.length() == NUM_BYTES_RFC4122_UUID) {
        senderID = QUuid::fromRfc4122(bytesSenderID);
    } else {
        QUuid emptyUUID;
        senderID = emptyUUID; // packet was missing UUID use default instead
    }
}

namespace {

// a MessagesData message from its bytes: the channel's UTF-8, the text mark, the text's UTF-8 or the data, the sender
std::unique_ptr<NLPacketList> encodeMessagesBytes(const QByteArray& channelUtf8, bool isTextMessage,
                                                  const QByteArray& bytes, const QUuid& senderID) {
    auto packetList = NLPacketList::create(PacketType::MessagesData, QByteArray(), true, true);

    quint16 channelLength = channelUtf8.length();
    packetList->writePrimitive(channelLength);
    packetList->write(channelUtf8);

    packetList->writePrimitive(isTextMessage);

    quint32 length = bytes.length();
    packetList->writePrimitive(length);
    packetList->write(bytes);

    packetList->write(senderID.toRfc4122());

    return packetList;
}

// The message for the messages mixer, or none when it is more than the mixer takes: said here, not lost on the way.
// The text is turned into bytes once, for the check and the message.
std::unique_ptr<NLPacketList> checkedMessage(const char* call, const QString& channel, bool isTextMessage,
                                             const QByteArray& bytes, const QUuid& senderID) {
    const QByteArray channelUtf8 = channel.toUtf8();
    const QString problem = message_limits::messagesDataProblem(call, channel, channelUtf8.size(), bytes.size());
    if (!problem.isEmpty()) {
        qCWarning(messages_client).noquote() << problem;
        return nullptr;
    }
    return encodeMessagesBytes(channelUtf8, isTextMessage, bytes, senderID);
}

}

std::unique_ptr<NLPacketList> MessagesClient::encodeMessagesPacket(QString channel, QString message, QUuid senderID) {
    return encodeMessagesBytes(channel.toUtf8(), true, message.toUtf8(), senderID);
}

std::unique_ptr<NLPacketList> MessagesClient::encodeMessagesDataPacket(QString channel, QByteArray data, QUuid senderID) {
    return encodeMessagesBytes(channel.toUtf8(), false, data, senderID);
}


void MessagesClient::handleMessagesPacket(QSharedPointer<ReceivedMessage> receivedMessage, SharedNodePointer senderNode) {
    QString channel, message;
    QByteArray data;
    bool isText { false };
    QUuid senderID;
    decodeMessagesPacket(receivedMessage, channel, isText, message, data, senderID);
    if (isText) {
        emit messageReceived(channel, message, senderID, false, false);
    } else {
        emit dataReceived(channel, data, senderID, false, false);
    }
}

void MessagesClient::sendMessage(QString channel, QString message, bool localOnly) {
    send(channel, message, localOnly, true);
}

void MessagesClient::sendMessageFromWorld(QString channel, QString message, bool localOnly) {
    send(channel, message, localOnly, false);
}

void MessagesClient::send(const QString& channel, const QString& message, bool localOnly, bool fromOwnScripts) {
    auto nodeList = DependencyManager::get<NodeList>();
    QUuid senderID = nodeList->getSessionUUID();
    if (localOnly) {
        emit messageReceived(channel, message, senderID, true, fromOwnScripts);
    } else {
        SharedNodePointer messagesMixer = nodeList->soloNodeOfType(NodeType::MessagesMixer);
        if (messagesMixer) {
            if (auto packetList = checkedMessage("Messages.sendMessage", channel, true, message.toUtf8(), senderID)) {
                nodeList->sendPacketList(std::move(packetList), *messagesMixer);
            }
        } else {
            emit messageReceived(channel, message, senderID, true, fromOwnScripts);
        }
    }
}

void MessagesClient::sendData(QString channel, QByteArray data, bool localOnly) {
    sendBytes(channel, data, localOnly, true);
}

void MessagesClient::sendDataFromWorld(QString channel, QByteArray data, bool localOnly) {
    sendBytes(channel, data, localOnly, false);
}

void MessagesClient::sendBytes(const QString& channel, const QByteArray& data, bool localOnly, bool fromOwnScripts) {
    auto nodeList = DependencyManager::get<NodeList>();
    QUuid senderID = nodeList->getSessionUUID();
    if (localOnly) {
        emit dataReceived(channel, data, senderID, true, fromOwnScripts);
    } else {
        SharedNodePointer messagesMixer = nodeList->soloNodeOfType(NodeType::MessagesMixer);
        if (messagesMixer) {
            if (auto packetList = checkedMessage("Messages.sendData", channel, false, data, senderID)) {
                nodeList->sendPacketList(std::move(packetList), *messagesMixer);
            }
        } else {
            emit dataReceived(channel, data, senderID, true, fromOwnScripts);
        }
    }
}

void MessagesClient::sendLocalMessage(QString channel, QString message) {
    sendMessage(channel, message, true);
}

void MessagesClient::subscribe(QString channel) {
    _subscribedChannels << channel;
    auto nodeList = DependencyManager::get<NodeList>();
    SharedNodePointer messagesMixer = nodeList->soloNodeOfType(NodeType::MessagesMixer);

    if (messagesMixer) {
        auto packetList = NLPacketList::create(PacketType::MessagesSubscribe, QByteArray(), true, true);
        packetList->write(channel.toUtf8());
        nodeList->sendPacketList(std::move(packetList), *messagesMixer);
    }
}

void MessagesClient::unsubscribe(QString channel) {
    _subscribedChannels.remove(channel);
    auto nodeList = DependencyManager::get<NodeList>();
    SharedNodePointer messagesMixer = nodeList->soloNodeOfType(NodeType::MessagesMixer);

    if (messagesMixer) {
        auto packetList = NLPacketList::create(PacketType::MessagesUnsubscribe, QByteArray(), true, true);
        packetList->write(channel.toUtf8());
        nodeList->sendPacketList(std::move(packetList), *messagesMixer);
    }
}

void MessagesClient::handleNodeActivated(SharedNodePointer node) {
    if (node->getType() == NodeType::MessagesMixer) {
        for (const auto& channel : _subscribedChannels) {
            subscribe(channel);
        }
    }
}

void MessagesClient::startThread() {
    moveToNewNamedThread(this, "Messages Client Thread");
}
