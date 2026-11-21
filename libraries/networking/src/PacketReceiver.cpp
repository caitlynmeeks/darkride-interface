//
//  PacketReceiver.cpp
//  libraries/networking/src
//
//  Created by Stephen Birarda on 1/23/2014.
//  Update by Ryan Huffman on 7/8/2015.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "PacketReceiver.h"

#include <QMutexLocker>

#include "DependencyManager.h"
#include "NetworkLogging.h"
#include "NodeList.h"
#include "SharedUtil.h"

// what an open message counts against its sender's budget and the process's: its bytes and its overhead. Charged in
// openMessage, let go in closeMessage, which every way a message ends goes through.
static qint64 heldBy(const ReceivedMessage& message) {
    return message.getSize() + message_limits::MESSAGE_OVERHEAD_BYTES;
}

PacketReceiver::PacketReceiver(QObject* parent) : QObject(parent) {
    qRegisterMetaType<QSharedPointer<NLPacket>>();
    qRegisterMetaType<QSharedPointer<NLPacketList>>();
    qRegisterMetaType<QSharedPointer<ReceivedMessage>>();
}

bool PacketReceiver::registerListenerForTypes(PacketTypeList types, QObject* listener, const char* slot,
                                              MessageLimit limit) {
    Q_ASSERT_X(!types.empty(), "PacketReceiver::registerListenerForTypes", "No types to register");
    Q_ASSERT_X(listener, "PacketReceiver::registerListenerForTypes", "No object to register");
    Q_ASSERT_X(slot, "PacketReceiver::registerListenerForTypes", "No slot to register");
    
    // Partition types based on whether they are sourced or not (non sourced in front)
    auto middle = std::partition(std::begin(types), std::end(types), [](PacketType type) {
        return PacketTypeEnum::getNonSourcedPackets().contains(type);
    });
    
    QMetaMethod nonSourcedMethod, sourcedMethod;
    
    // Check we have a valid method for non sourced types if any
    if (middle != std::begin(types)) {
        nonSourcedMethod = matchingMethodForListener(*std::begin(types), listener, slot);
        if (!nonSourcedMethod.isValid()) {
            return false;
        }
    }
    
    // Check we have a valid method for sourced types if any
    if (middle != std::end(types)) {
        sourcedMethod = matchingMethodForListener(*middle, listener, slot);
        if (!sourcedMethod.isValid()) {
            return false;
        }
    }
    
    // Register non sourced types
    std::for_each(std::begin(types), middle, [this, &listener, &nonSourcedMethod, &limit](PacketType type) {
        registerVerifiedListener(type, listener, nonSourcedMethod, false, limit);
    });
    
    // Register sourced types
    std::for_each(middle, std::end(types), [this, &listener, &sourcedMethod, &limit](PacketType type) {
        registerVerifiedListener(type, listener, sourcedMethod, false, limit);
    });
    
    return true;
}

void PacketReceiver::registerDirectListener(PacketType type, QObject* listener, const char* slot) {
    Q_ASSERT_X(listener, "PacketReceiver::registerDirectListener", "No object to register");
    Q_ASSERT_X(slot, "PacketReceiver::registerDirectListener", "No slot to register");
    
    bool success = registerListener(type, listener, slot);
    if (success) {
        QMutexLocker locker(&_directConnectSetMutex);
        
        // if we successfully registered, add this object to the set of objects that are directly connected
        _directlyConnectedObjects.insert(listener);
    }
}

void PacketReceiver::registerDirectListenerForTypes(PacketTypeList types,
                                                    QObject* listener, const char* slot) {
    Q_ASSERT_X(listener, "PacketReceiver::registerDirectListenerForTypes", "No object to register");
    Q_ASSERT_X(slot, "PacketReceiver::registerDirectListenerForTypes", "No slot to register");
    
    // just call register listener for types to start
    bool success = registerListenerForTypes(std::move(types), listener, slot);
    if (success) {
        QMutexLocker locker(&_directConnectSetMutex);
        
        // if we successfully registered, add this object to the set of objects that are directly connected
        _directlyConnectedObjects.insert(listener);
    }
}

bool PacketReceiver::registerListener(PacketType type, QObject* listener, const char* slot,
                                             bool deliverPending, MessageLimit limit) {
    Q_ASSERT_X(listener, "PacketReceiver::registerListener", "No object to register");
    Q_ASSERT_X(slot, "PacketReceiver::registerListener", "No slot to register");

    QMetaMethod matchingMethod = matchingMethodForListener(type, listener, slot);

    if (matchingMethod.isValid()) {
        qCDebug(networking) << "Registering a packet listener for packet list type" << type;
        registerVerifiedListener(type, listener, matchingMethod, deliverPending, std::move(limit));
        return true;
    } else {
        qCWarning(networking) << "FAILED to Register a packet listener for packet list type" << type;
        return false;
    }
}

QMetaMethod PacketReceiver::matchingMethodForListener(PacketType type, QObject* object, const char* slot) const {
    Q_ASSERT_X(object, "PacketReceiver::matchingMethodForListener", "No object to call");
    Q_ASSERT_X(slot, "PacketReceiver::matchingMethodForListener", "No slot to call");

    // normalize the slot with the expected parameters
    static const QString SIGNATURE_TEMPLATE("%1(%2)");
    static const QString NON_SOURCED_MESSAGE_LISTENER_PARAMETERS = "QSharedPointer<ReceivedMessage>";

    QSet<QString> possibleSignatures {
        SIGNATURE_TEMPLATE.arg(slot, NON_SOURCED_MESSAGE_LISTENER_PARAMETERS)
    };

    if (!PacketTypeEnum::getNonSourcedPackets().contains(type)) {
        static const QString SOURCED_MESSAGE_LISTENER_PARAMETERS = "QSharedPointer<ReceivedMessage>,QSharedPointer<Node>";
        static const QString TYPEDEF_SOURCED_MESSAGE_LISTENER_PARAMETERS = "QSharedPointer<ReceivedMessage>,SharedNodePointer";

        // a sourced packet must take the shared pointer to the ReceivedMessage but optionally could include
        // a shared pointer to the node
        possibleSignatures << SIGNATURE_TEMPLATE.arg(slot, TYPEDEF_SOURCED_MESSAGE_LISTENER_PARAMETERS);
        possibleSignatures << SIGNATURE_TEMPLATE.arg(slot, SOURCED_MESSAGE_LISTENER_PARAMETERS);
    }

    int methodIndex = -1;

    foreach(const QString& signature, possibleSignatures) {
        QByteArray normalizedSlot =
            QMetaObject::normalizedSignature(signature.toStdString().c_str());
        
        // does the constructed normalized method exist?
        methodIndex = object->metaObject()->indexOfSlot(normalizedSlot.toStdString().c_str());

        if (methodIndex >= 0) {
            break;
        }
    }

    if (methodIndex < 0) {
        qCDebug(networking) << "PacketReceiver::registerListener expected a slot with one of the following signatures:"
                 << possibleSignatures.values() << "- but such a slot was not found."
                 << "Could not complete listener registration for type" << type;
    }

    Q_ASSERT(methodIndex >= 0);

    // return the converted QMetaMethod
    if (methodIndex >= 0) {
        return object->metaObject()->method(methodIndex);
    } else {
        // if somehow (scripting?) something bad gets in here at runtime that doesn't hit the asserts above
        // return a non-valid QMetaMethod
        return QMetaMethod();
    }
}

void PacketReceiver::registerVerifiedListener(PacketType type, QObject* object, const QMetaMethod& slot, bool deliverPending,
                                              MessageLimit limit) {
    Q_ASSERT_X(object, "PacketReceiver::registerVerifiedListener", "No object to register");
    QMutexLocker locker(&_packetListenerLock);

    if (_messageListenerMap.contains(type)) {
        qCWarning(networking) << "Registering a packet listener for packet type" << type
            << "that will remove a previously registered listener";
    }
    
    // add the mapping
    _messageListenerMap[type] = { QPointer<QObject>(object), slot, deliverPending, std::move(limit) };
}

void PacketReceiver::unregisterListener(QObject* listener) {
    Q_ASSERT_X(listener, "PacketReceiver::unregisterListener", "No listener to unregister");
    
    {
        QMutexLocker packetListenerLocker(&_packetListenerLock);
        
        // clear any registrations for this listener in _messageListenerMap
        auto it = _messageListenerMap.begin();
        
        while (it != _messageListenerMap.end()) {
            if (it.value().object == listener) {
                it = _messageListenerMap.erase(it);
            } else {
                ++it;
            }
        }
    }
    
    QMutexLocker directConnectSetLocker(&_directConnectSetMutex);
    _directlyConnectedObjects.remove(listener);
}

void PacketReceiver::handleVerifiedPacket(std::unique_ptr<udt::Packet> packet) {
    // if we're supposed to drop this packet then break out here
    if (_shouldDropPackets) {
        return;
    }
    
    auto nodeList = DependencyManager::get<LimitedNodeList>();
    
    // setup an NLPacket from the packet we were passed
    auto nlPacket = NLPacket::fromBase(std::move(packet));
    auto receivedMessage = QSharedPointer<ReceivedMessage>::create(*nlPacket);

    handleVerifiedMessage(receivedMessage, true);
}

bool PacketReceiver::handleVerifiedMessagePacket(std::unique_ptr<udt::Packet> packet) {
    auto nlPacket = NLPacket::fromBase(std::move(packet));

    PendingKey key(nlPacket->getSenderSockAddr(), nlPacket->getMessageNumber());
    auto it = _pendingMessages.find(key);

    if (it == _pendingMessages.end()) {
        auto position = nlPacket->getPacketPosition();
        if (position == NLPacket::ONLY) {
            // a message of one packet is taken as a single packet is
            handleVerifiedMessage(QSharedPointer<ReceivedMessage>::create(*nlPacket), true);
            return true;
        } else if (position == NLPacket::FIRST) {
            return openMessage(key, *nlPacket);
        }
        // else a later part with nothing pending: its message was refused or never started, so it is dropped
        return false;
    }

    auto& pending = it->second;
    qint64 size = nlPacket->getPayloadSize();
    if (pending.received + size > pending.maxBytes) {
        refuseMessage(it, "past its limit", "limit %1 bytes", pending.maxBytes);
        return false;
    }
    auto& sender = _senders[pending.sender];
    qint64 senderBudget = sender.budgets.empty() ? pending.senderBudget : *sender.budgets.rbegin();
    if (sender.held + size > senderBudget) {
        refuseMessage(it, "past its sender's budget", "budget %1 bytes", senderBudget);
        return false;
    }
    if (_processPendingBytes + size > _processPendingBytesLimit) {
        refuseMessage(it, "past this program's budget for messages", "budget %1 bytes", _processPendingBytesLimit);
        return false;
    }

    auto message = pending.message;
    message->appendPacket(*nlPacket);
    pending.received += size;

    // what the message keeps now (a listener that gave it up keeps nothing), and its overhead
    qint64 held = heldBy(*message);
    sender.held += held - pending.held;
    _processPendingBytes += held - pending.held;
    pending.held = held;

    if (message->isComplete()) {
        closeMessage(it);
        handleVerifiedMessage(message, false);
    }
    return true;
}

bool PacketReceiver::isVerifiedSource(PacketType type) {
    return !PacketTypeEnum::getNonSourcedPackets().contains(type) &&
        !PacketTypeEnum::getNonVerifiedPackets().contains(type);
}

bool PacketReceiver::openMessage(const PendingKey& key, NLPacket& firstPart) {
    auto type = firstPart.getType();
    bool sourcedType = !PacketTypeEnum::getNonSourcedPackets().contains(type);
    QSharedPointer<Node> node = sourcedType ? nodeWithLocalID(firstPart.getSourceID()) : QSharedPointer<Node>();

    SenderKey senderKey;
    if (node) {
        senderKey.localID = firstPart.getSourceID();
    } else {
        senderKey.address = key.first;
    }

    bool listened = false;
    qint64 maxBytes = 0;
    qint64 limitSenderBudget = 0;
    {
        // the limit's functions read a node, an address or a size; none calls back into this class
        QMutexLocker locker(&_packetListenerLock);
        auto listener = _messageListenerMap.find(type);
        if (listener != _messageListenerMap.end() && listener->method.isValid()) {
            listened = true;
            maxBytes = listener->limit.forSender(key.first, node.data(), isVerifiedSource(type));
            limitSenderBudget = listener->limit.senderBudget(maxBytes);
        }
    }

    qint64 size = firstPart.getPayloadSize();
    const char* reason = nullptr;
    const char* boundName = "limit %1 bytes";
    qint64 bound = maxBytes;
    auto& sender = _senders[senderKey];
    qint64 senderBudget = limitSenderBudget;
    if (!sender.budgets.empty()) {
        senderBudget = std::max(senderBudget, *sender.budgets.rbegin());
    }

    if (!listened) {
        reason = "with no listener here";
    } else if (maxBytes <= 0) {
        reason = "in several packets, taken only in one from this sender";
    } else if (size > maxBytes) {
        reason = "past its limit";
    } else if (sender.open >= message_limits::OPEN_MESSAGES_PER_SENDER) {
        reason = "past its sender's messages open at once";
        boundName = "%1 open at once";
        bound = message_limits::OPEN_MESSAGES_PER_SENDER;
    } else if (sender.held + size + message_limits::MESSAGE_OVERHEAD_BYTES > senderBudget) {
        reason = "past its sender's budget";
        boundName = "budget %1 bytes";
        bound = senderBudget;
    } else if (_processPendingBytes + size + message_limits::MESSAGE_OVERHEAD_BYTES > _processPendingBytesLimit) {
        reason = "past this program's budget for messages";
        boundName = "budget %1 bytes";
        bound = _processPendingBytesLimit;
    }

    if (reason) {
        if (sender.open == 0) {
            _senders.erase(senderKey);
        }
        if (countRefusal(senderKey)) {
            sayRefusal(node, type, reason, boundName, bound);
        }
        return false;
    }

    auto message = QSharedPointer<ReceivedMessage>::create(firstPart);
    PendingMessage pending;
    pending.message = message;
    pending.sender = senderKey;
    pending.maxBytes = maxBytes;
    pending.senderBudget = limitSenderBudget;
    pending.received = size;
    pending.held = heldBy(*message);

    sender.open++;
    sender.budgets.insert(pending.senderBudget);
    sender.held += pending.held;
    _processPendingBytes += pending.held;
    _pendingMessages.emplace(key, std::move(pending));

    handleVerifiedMessage(message, true);
    return true;
}

void PacketReceiver::closeMessage(std::unordered_map<PendingKey, PendingMessage>::iterator it) {
    auto& pending = it->second;
    auto sender = _senders.find(pending.sender);
    if (sender != _senders.end()) {
        sender->second.held -= pending.held;
        auto budget = sender->second.budgets.find(pending.senderBudget);
        if (budget != sender->second.budgets.end()) {
            sender->second.budgets.erase(budget);
        }
        if (--sender->second.open <= 0) {
            _senders.erase(sender);
        }
    }
    _processPendingBytes -= pending.held;
    _pendingMessages.erase(it);
}

void PacketReceiver::refuseMessage(std::unordered_map<PendingKey, PendingMessage>::iterator it, const char* reason,
                                   const char* boundName, qint64 bound) {
    auto message = it->second.message;
    auto sender = it->second.sender;
    closeMessage(it);
    // its listener is never called (a listener given the first part hears it failed); what it held goes with it
    message->discardFurtherData();
    message->setFailed();
    if (countRefusal(sender)) {
        sayRefusal(sender.localID != 0 ? nodeWithLocalID(sender.localID) : QSharedPointer<Node>(), message->getType(),
                   reason, boundName, bound);
    }
}

bool PacketReceiver::countRefusal(const SenderKey& sender) {
    ++_refusedMessages;
    ++_refusalsUnsaid;

    using namespace std::chrono;
    static const auto MINUTE = minutes(1);
    static const int LINES_A_MINUTE = 5;
    auto now = steady_clock::now();
    if (now - _refusalMinuteStart >= MINUTE) {
        _refusalMinuteStart = now;
        _refusalLinesThisMinute = 0;
    }
    auto last = _lastRefusalLine.find(sender);
    if (_refusalLinesThisMinute >= LINES_A_MINUTE || (last != _lastRefusalLine.end() && now - last->second < MINUTE)) {
        return false;
    }
    if (_lastRefusalLine.size() > 256) {
        // forget senders not said for a minute, so the list stays small
        for (auto line = _lastRefusalLine.begin(); line != _lastRefusalLine.end();) {
            line = now - line->second >= MINUTE ? _lastRefusalLine.erase(line) : std::next(line);
        }
    }
    _lastRefusalLine[sender] = now;
    ++_refusalLinesThisMinute;
    return true;
}

void PacketReceiver::sayRefusal(const QSharedPointer<Node>& node, PacketType type, const char* reason,
                                const char* boundName, qint64 bound) {
    // no address and no content: the sender's kind and its id on this server
    QString from = node ? QString("%1 %2").arg(NodeType::getNodeTypeName(node->getType())).arg(node->getLocalID())
                        : QString("a sender that is not a node here");
    QString what = QString("a message");
    if (type != PacketType::Unknown) {
        QString typeText;
        QDebug(&typeText).noquote() << type;
        what = QString("a %1 message").arg(typeText.trimmed());
    }
    // the bound it was refused at: the message's limit, its sender's or this program's budget, or a count
    QString limitText = boundName && bound >= 0 ? QString(" (%1)").arg(QString(boundName).arg(bound)) : QString();
    qCWarning(networking).noquote() << QString("Refused %1 from %2: %3%4; %5 refused since the last line, %6 in all")
                                           .arg(what, from, reason, limitText).arg(_refusalsUnsaid)
                                           .arg((quint64)_refusedMessages);
    _refusalsUnsaid = 0;
}

bool PacketReceiver::holdMessageBytes(qint64 bytes) {
    if (bytes > 0 && _processPendingBytes + bytes > _processPendingBytesLimit) {
        return false;
    }
    _processPendingBytes += bytes;
    return true;
}

qint64 PacketReceiver::messageAllowance(const HifiSockAddr& from) {
    // the most this sender may have pending: the largest budget of anything it may send here
    auto node = nodeWithAddress(from);
    qint64 allowance = message_limits::SENDER_EXTRA_BYTES;
    QMutexLocker locker(&_packetListenerLock);
    for (auto it = _messageListenerMap.cbegin(); it != _messageListenerMap.cend(); ++it) {
        if (!it->method.isValid()) {
            continue;
        }
        qint64 maxBytes = it->limit.forSender(from, node.data(), isVerifiedSource(it.key()));
        if (maxBytes > 0) {
            allowance = std::max(allowance, it->limit.senderBudget(maxBytes));
        }
    }
    return allowance;
}

void PacketReceiver::setNodeLookups(NodeByLocalID byLocalID, NodeByAddress byAddress) {
    _nodeByLocalID = std::move(byLocalID);
    _nodeByAddress = std::move(byAddress);
}

QSharedPointer<Node> PacketReceiver::nodeWithLocalID(NLPacket::LocalID localID) const {
    if (_nodeByLocalID) {
        return _nodeByLocalID(localID);
    }
    auto nodeList = DependencyManager::get<LimitedNodeList>();
    return nodeList && localID != Node::NULL_LOCAL_ID ? nodeList->nodeWithLocalID(localID) : SharedNodePointer();
}

QSharedPointer<Node> PacketReceiver::nodeWithAddress(const HifiSockAddr& address) const {
    if (_nodeByAddress) {
        return _nodeByAddress(address);
    }
    auto nodeList = DependencyManager::get<LimitedNodeList>();
    return nodeList ? nodeList->findNodeWithAddr(address) : SharedNodePointer();
}

void PacketReceiver::handleMessageFailure(HifiSockAddr from, udt::Packet::MessageNumber messageNumber,
                                          const char* refusal) {
    PacketType type = PacketType::Unknown;
    auto it = _pendingMessages.find(PendingKey(from, messageNumber));
    if (it != _pendingMessages.end()) {
        auto message = it->second.message;
        type = message->getType();
        closeMessage(it);
        if (refusal) {
            message->discardFurtherData();
        }
        message->setFailed();
    }
    if (refusal) {
        // the connection refused it: counted by the address it came from; the node is looked up only to say it
        SenderKey sender;
        sender.address = from;
        if (countRefusal(sender)) {
            sayRefusal(nodeWithAddress(from), type, refusal, nullptr, -1);
        }
    }
}

void PacketReceiver::handleVerifiedMessage(QSharedPointer<ReceivedMessage> receivedMessage, bool justReceived) {
    SharedNodePointer matchingNode;
    
    if (receivedMessage->getSourceID() != Node::NULL_LOCAL_ID) {
        matchingNode = nodeWithLocalID(receivedMessage->getSourceID());
    }
    QMutexLocker packetListenerLocker(&_packetListenerLock);
    
    auto it = _messageListenerMap.find(receivedMessage->getType());
    if (it != _messageListenerMap.end() && it->method.isValid()) {
         
        // not the limit: a copy of its function would cost every packet
        struct {
            QPointer<QObject> object;
            QMetaMethod method;
            bool deliverPending;
        } listener { it->object, it->method, it->deliverPending };

        if ((listener.deliverPending && !justReceived) || (!listener.deliverPending && !receivedMessage->isComplete())) {
            return;
        }
            
        bool success = false;

        Qt::ConnectionType connectionType;
        // check if this is a directly connected listener
        {
            QMutexLocker directConnectLocker(&_directConnectSetMutex);
            connectionType = _directlyConnectedObjects.contains(listener.object) ? Qt::DirectConnection : Qt::AutoConnection;
        }

        QMetaMethod metaMethod = listener.method;

        static const QByteArray QSHAREDPOINTER_NODE_NORMALIZED = QMetaObject::normalizedType("QSharedPointer<Node>");
        static const QByteArray SHARED_NODE_NORMALIZED = QMetaObject::normalizedType("SharedNodePointer");

        // one final check on the QPointer before we go to invoke
        if (listener.object) {
            if (metaMethod.parameterTypes().contains(SHARED_NODE_NORMALIZED)) {
                success = metaMethod.invoke(listener.object,
                                            connectionType,
                                            Q_ARG(QSharedPointer<ReceivedMessage>, receivedMessage),
                                            Q_ARG(SharedNodePointer, matchingNode));

            } else if (metaMethod.parameterTypes().contains(QSHAREDPOINTER_NODE_NORMALIZED)) {
                success = metaMethod.invoke(listener.object,
                                            connectionType,
                                            Q_ARG(QSharedPointer<ReceivedMessage>, receivedMessage),
                                            Q_ARG(QSharedPointer<Node>, matchingNode));

            } else {
                success = metaMethod.invoke(listener.object,
                                            connectionType,
                                            Q_ARG(QSharedPointer<ReceivedMessage>, receivedMessage));
            }
        } else {
            qCDebug(networking).nospace() << "Listener for packet " << receivedMessage->getType()
                << " has been destroyed. Removing from listener map.";
            it = _messageListenerMap.erase(it);

            // if it exists, remove the listener from _directlyConnectedObjects
            {
                QMutexLocker directConnectLocker(&_directConnectSetMutex);
                _directlyConnectedObjects.remove(listener.object);
            }
        }

        if (!success) {
            qCDebug(networking).nospace() << "Error delivering packet " << receivedMessage->getType() << " to listener "
                << listener.object << "::" << qPrintable(listener.method.methodSignature());
        }

    } else if (it == _messageListenerMap.end()) {
        qCWarning(networking) << "No listener found for packet type" << receivedMessage->getType();
        
        // insert a dummy listener so we don't print this again
        _messageListenerMap.insert(receivedMessage->getType(), { nullptr, QMetaMethod(), false, MessageLimit() });
    }
}
