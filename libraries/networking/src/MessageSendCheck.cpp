//
//  MessageSendCheck.cpp
//  libraries/networking/src
//
//  Created by scripting on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MessageSendCheck.h"

#include <limits>

namespace {

const qint64 UUID_BYTES = 16;               // an id as it is written (RFC 4122)
const qint64 STRING_LENGTH_BYTES = 4;       // PacketList::writeString's length
const qint64 MAX_COUNT_16 = std::numeric_limits<quint16>::max();
const int NAME_SHOWN = 80;                  // of a channel or method name, in a refusal line

// room in a status reply for what comes before the text (the request's number, the found mark, the status, the
// text's length), with a margin
const qint64 STATUS_REPLY_HEAD_BYTES = 64;

// a name as a refusal line shows it: its start, on one line (a control character shows as '?')
QString shown(const QString& name) {
    QString result = name.size() > NAME_SHOWN ? name.left(NAME_SHOWN) + QStringLiteral("...") : name;
    for (QChar& character : result) {
        if (character.unicode() < 0x20 || character.unicode() == 0x7F) {
            character = QLatin1Char('?');
        }
    }
    return result;
}

QString sizeWords(qint64 bytes) {
    if (bytes >= message_limits::MIB && bytes % message_limits::MIB == 0) {
        return QStringLiteral("%1 MiB").arg(bytes / message_limits::MIB);
    }
    if (bytes >= message_limits::KIB && bytes % message_limits::KIB == 0) {
        return QStringLiteral("%1 KiB").arg(bytes / message_limits::KIB);
    }
    return QStringLiteral("%1 bytes").arg(bytes);
}

}

qint64 message_limits::messagesDataBytes(qint64 channelBytes, qint64 dataBytes) {
    return qint64(sizeof(quint16)) + channelBytes + qint64(sizeof(bool)) + qint64(sizeof(quint32)) + dataBytes + UUID_BYTES;
}

qint64 message_limits::entityScriptCallBytes(qint64 methodBytes, const QStringList& params) {
    qint64 bytes = UUID_BYTES + STRING_LENGTH_BYTES + methodBytes + qint64(sizeof(quint16));
    for (const QString& param : params) {
        bytes += STRING_LENGTH_BYTES + param.toUtf8().size();
    }
    return bytes;
}

QString message_limits::messagesDataProblem(const QString& call, const QString& channel, qint64 channelBytes,
                                            qint64 dataBytes) {
    if (channelBytes > MAX_COUNT_16) {
        return QStringLiteral("%1 was not sent: the channel name \"%2\" is %3 bytes long and the longest a channel name "
                              "may be is %4. Use a shorter channel name.")
            .arg(call, shown(channel)).arg(channelBytes).arg(MAX_COUNT_16);
    }
    const qint64 bytes = messagesDataBytes(channelBytes, dataBytes);
    if (bytes > MESSAGES_DATA_BYTES) {
        return QStringLiteral("%1 on \"%2\" was not sent: the message is %3 bytes with its channel name, and the most one "
                              "message may be is %4 (%5 bytes). Send it in smaller parts, or put the data in a file and "
                              "send its address.")
            .arg(call, shown(channel)).arg(bytes).arg(sizeWords(MESSAGES_DATA_BYTES)).arg(MESSAGES_DATA_BYTES);
    }
    return QString();
}

QString message_limits::entityScriptCallProblem(const QString& call, const QString& method, const QStringList& params) {
    const qint64 methodBytes = method.toUtf8().size();
    if (methodBytes > ENTITY_SCRIPT_METHOD_NAME_BYTES) {
        return QStringLiteral("%1 \"%2\" was not sent: the method name is %3 bytes long and the longest a method name may "
                              "be is %4. Use a shorter method name.")
            .arg(call, shown(method)).arg(methodBytes).arg(ENTITY_SCRIPT_METHOD_NAME_BYTES);
    }
    if (params.size() > MAX_COUNT_16) {
        return QStringLiteral("%1 \"%2\" was not sent: it has %3 parameters and the most a call may have is %4. Put them "
                              "into fewer parameters (one JSON text, for one).")
            .arg(call, shown(method)).arg(params.size()).arg(MAX_COUNT_16);
    }
    const qint64 bytes = entityScriptCallBytes(methodBytes, params);
    if (bytes > ENTITY_SCRIPT_CALL_BYTES) {
        return QStringLiteral("%1 \"%2\" was not sent: the call is %3 bytes with its parameters, and the most one call may "
                              "be is %4 (%5 bytes). Send less in one call, or put the data in a file and send its "
                              "address.")
            .arg(call, shown(method)).arg(bytes).arg(sizeWords(ENTITY_SCRIPT_CALL_BYTES)).arg(ENTITY_SCRIPT_CALL_BYTES);
    }
    return QString();
}

QString message_limits::fitScriptStatusText(const QString& text) {
    const qint64 room = ENTITY_SCRIPT_STATUS_REPLY_BYTES - STATUS_REPLY_HEAD_BYTES;
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= room) {
        return text;
    }
    const QString note = QStringLiteral("\n[cut here: the text is %1 bytes, more than a status reply holds]").arg(utf8.size());
    qint64 keep = room - note.toUtf8().size();
    // back to the start of a character: never the middle of one
    while (keep > 0 && (static_cast<unsigned char>(utf8.at(int(keep))) & 0xC0) == 0x80) {
        --keep;
    }
    return QString::fromUtf8(utf8.constData(), int(keep)) + note;
}

std::string message_limits::newestLog(const std::string& buffer, size_t limit, size_t& linesLeftOut) {
    if (buffer.size() <= limit) {
        return buffer;
    }
    size_t start = buffer.size() - limit;
    // forward to the start of a line; with no line end in reach, to the start of a character
    const size_t lineEnd = buffer.find('\n', start > 0 ? start - 1 : 0);
    if (lineEnd != std::string::npos && lineEnd + 1 < buffer.size()) {
        start = lineEnd + 1;
    } else {
        while (start < buffer.size() && (static_cast<unsigned char>(buffer[start]) & 0xC0) == 0x80) {
            ++start;
        }
    }
    // the lines before the start, and the one the start cuts into
    size_t lines = 0;
    for (size_t i = 0; i < start; i++) {
        if (buffer[i] == '\n') {
            ++lines;
        }
    }
    if (start > 0 && buffer[start - 1] != '\n') {
        ++lines;
    }
    linesLeftOut += lines;
    return buffer.substr(start);
}

std::string message_limits::logPush(const std::string& buffer, size_t linesLeftOutBefore, size_t limit) {
    static const size_t NOTE_ROOM = 128;
    size_t leftOut = linesLeftOutBefore;
    if (leftOut == 0 && buffer.size() <= limit) {
        return buffer;
    }
    std::string newest = newestLog(buffer, limit > NOTE_ROOM ? limit - NOTE_ROOM : 0, leftOut);
    if (leftOut == 0) {
        return newest;
    }
    return "[" + std::to_string(leftOut) + " earlier log lines left out: more log than one message holds]\n" + newest;
}
