//
//  MessageSendCheck.h
//  libraries/networking/src
//
//  Created by scripting on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MessageSendCheck_h
#define hifi_MessageSendCheck_h

#include <string>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include "MessageLimits.h"

// What a script's send weighs as a message, counted as its receiver counts it (the bytes written into the message,
// MessageLimits.h), and what to tell the script when that is more than the receiver takes: checked before anything is
// sent, so a script hears "too big" instead of a message lost on the way. A size exactly at its limit is sent.
namespace message_limits {

/// The bytes of a MessagesData message (Messages.sendMessage, Messages.sendData): the channel's length and UTF-8, the
/// text mark, the data's length and bytes, the sender's id.
qint64 messagesDataBytes(qint64 channelBytes, qint64 dataBytes);

/// The bytes of an EntityScriptCallMethod message: the entity's id, the method name, the count of parameters, and
/// each parameter, as UTF-8 with its length.
qint64 entityScriptCallBytes(qint64 methodBytes, const QStringList& params);

/// Empty when the message may be sent; otherwise a line for the script's log: what was not sent, why, what to do.
/// `call` is the script's call ("Messages.sendMessage"); sizes are UTF-8 bytes.
QString messagesDataProblem(const QString& call, const QString& channel, qint64 channelBytes, qint64 dataBytes);

/// The same for a call of an entity script's method on the other side ("Entities.callEntityServerMethod").
QString entityScriptCallProblem(const QString& call, const QString& method, const QStringList& params);

/// A script's status text as it fits an EntityScriptGetStatusReply: unchanged, or cut at a whole character with a
/// closing note that says how much was left out.
QString fitScriptStatusText(const QString& text);

/// The newest lines of a buffer of log lines that fit `limit` bytes: the buffer itself when it fits, otherwise its
/// end from the start of a line (from a whole UTF-8 character when the last line alone is longer than `limit`).
/// Adds the count of lines left out, whole or in part, to `linesLeftOut`.
std::string newestLog(const std::string& buffer, size_t limit, size_t& linesLeftOut);

/// One push of server script log to an app: the newest lines that fit one EntityServerScriptLog message, with a first
/// line that says how many earlier lines were left out (`linesLeftOutBefore` counts those dropped before this push).
std::string logPush(const std::string& buffer, size_t linesLeftOutBefore, size_t limit = size_t(SCRIPT_LOG_BYTES));

}

#endif // hifi_MessageSendCheck_h
