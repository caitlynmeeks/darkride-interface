//
//  ReceivedMessage.cpp
//  libraries/networking/src
//
//  Created by Ryan Huffman on 2015/09/17
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "ReceivedMessage.h"

#include <algorithm>
#include <chrono>

#include "QSharedPointer"

int receivedMessageMetaTypeId = qRegisterMetaType<ReceivedMessage*>("ReceivedMessage*");
int sharedPtrReceivedMessageMetaTypeId = qRegisterMetaType<QSharedPointer<ReceivedMessage>>("QSharedPointer<ReceivedMessage>");

static const int HEAD_DATA_SIZE = 512;

using namespace std::chrono;

ReceivedMessage::ReceivedMessage(const NLPacketList& packetList)
    : _data(packetList.getMessage()),
      _headData(_data.mid(0, HEAD_DATA_SIZE)),
      _numPackets(packetList.getNumPackets()),
      _sourceID(packetList.getSourceID()),
      _packetType(packetList.getType()),
      _packetVersion(packetList.getVersion()),
      _senderSockAddr(packetList.getSenderSockAddr())
{
    _firstPacketReceiveTime = duration_cast<microseconds>(packetList.getFirstPacketReceiveTime().time_since_epoch()).count();
}

ReceivedMessage::ReceivedMessage(NLPacket& packet)
    : _data(packet.readAll()),
      _headData(_data.mid(0, HEAD_DATA_SIZE)),
      _numPackets(1),
      _sourceID(packet.getSourceID()),
      _packetType(packet.getType()),
      _packetVersion(packet.getVersion()),
      _senderSockAddr(packet.getSenderSockAddr()),
      _isComplete(packet.getPacketPosition() == NLPacket::ONLY)
{
    _firstPacketReceiveTime = duration_cast<microseconds>(packet.getReceiveTime().time_since_epoch()).count();
}

ReceivedMessage::ReceivedMessage(QByteArray byteArray, PacketType packetType, PacketVersion packetVersion,
                const HifiSockAddr& senderSockAddr, NLPacket::LocalID sourceID) :
    _data(byteArray),
    _headData(_data.mid(0, HEAD_DATA_SIZE)),
    _numPackets(1),
    _firstPacketReceiveTime(0),
    _sourceID(sourceID),
    _packetType(packetType),
    _packetVersion(packetVersion),
    _senderSockAddr(senderSockAddr),
    _isComplete(true)
{
}

void ReceivedMessage::setFailed() {
    _failed = true;
    _isComplete = true;
    emit completed();
}

void ReceivedMessage::appendPacket(NLPacket& packet) {
    Q_ASSERT_X(!_isComplete, "ReceivedMessage::appendPacket", 
               "We should not be appending to a complete message");

    // Limit progress signal to every X packets
    const int EMIT_PROGRESS_EVERY_X_PACKETS = 50;

    ++_numPackets;

    if (!_discarding) {
        _data.append(packet.getPayload(), packet.getPayloadSize());
    } else if (!_data.isNull()) {
        // nobody reads a message given up: what had arrived is let go here, on the thread that fills it, and is not
        // kept until a last packet that may never come
        _data = QByteArray();
    }

    if (_numPackets % EMIT_PROGRESS_EVERY_X_PACKETS == 0) {
        emit progress(getSize());
    }

    auto packetPosition = packet.getPacketPosition();
    if ((packetPosition == NLPacket::PacketPosition::FIRST) ||
        (packetPosition == NLPacket::PacketPosition::ONLY)) {
        _firstPacketReceiveTime = duration_cast<microseconds>(packet.getReceiveTime().time_since_epoch()).count();
    }

    if (packetPosition == NLPacket::PacketPosition::LAST) {
        _isComplete = true;
        emit completed();
    }
}

// How many of a buffer's bytes are left from a position, never less than none. Sizes and positions can come from the
// packet itself (a string's length, a seek past a field), so every read keeps inside the buffer whatever they say.
static size_t bytesLeftFrom(const QByteArray& buffer, qint64 position) {
    return position >= 0 && position < buffer.size() ? (size_t)(buffer.size() - position) : 0;
}

static size_t boundedSize(qint64 size, size_t bytesLeft) {
    return size > 0 ? std::min((size_t)size, bytesLeft) : 0;
}

qint64 ReceivedMessage::peek(char* data, qint64 size) {
    size_t sizeRead = boundedSize(size, bytesLeftFrom(_data, _position));
    if (sizeRead > 0) {
        memcpy(data, _data.constData() + _position, sizeRead);
    }
    return sizeRead;
}

qint64 ReceivedMessage::read(char* data, qint64 size) {
    size_t sizeRead = boundedSize(size, bytesLeftFrom(_data, _position));
    if (sizeRead > 0) {
        memcpy(data, _data.constData() + _position, sizeRead);
        _position += sizeRead;
    }
    return sizeRead;
}

qint64 ReceivedMessage::readHead(char* data, qint64 size) {
    size_t sizeRead = boundedSize(size, bytesLeftFrom(_headData, _position));
    if (sizeRead > 0) {
        memcpy(data, _headData.constData() + _position, sizeRead);
        _position += sizeRead;
    }
    return sizeRead;
}

QByteArray ReceivedMessage::peek(qint64 size) {
    size_t sizeRead = boundedSize(size, bytesLeftFrom(_data, _position));
    return sizeRead > 0 ? _data.mid(_position, (int)sizeRead) : QByteArray();
}

QByteArray ReceivedMessage::read(qint64 size) {
    auto data = peek(size);
    _position += data.size();
    return data;
}

QByteArray ReceivedMessage::readHead(qint64 size) {
    size_t sizeRead = boundedSize(size, bytesLeftFrom(_headData, _position));
    auto data = sizeRead > 0 ? _headData.mid(_position, (int)sizeRead) : QByteArray();
    _position += data.size();
    return data;
}

QByteArray ReceivedMessage::readAll() {
    return read(getBytesLeftToRead());
}

QString ReceivedMessage::readString() {
    uint32_t size = 0;
    readPrimitive(&size);
    size_t sizeRead = boundedSize(size, bytesLeftFrom(_data, _position));
    if (sizeRead == 0) {
        return QString();
    }
    auto string = QString::fromUtf8(_data.constData() + _position, (int)sizeRead);
    _position += sizeRead;
    return string;
}

QByteArray ReceivedMessage::readWithoutCopy(qint64 size) {
    size_t sizeRead = boundedSize(size, bytesLeftFrom(_data, _position));
    if (sizeRead == 0) {
        return QByteArray();
    }
    QByteArray data { QByteArray::fromRawData(_data.constData() + _position, (int)sizeRead) };
    _position += sizeRead;
    return data;
}

void ReceivedMessage::onComplete() {
    _isComplete = true;
    emit completed();
}
