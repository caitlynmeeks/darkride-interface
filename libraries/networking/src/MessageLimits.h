//
//  MessageLimits.h
//  libraries/networking/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MessageLimits_h
#define hifi_MessageLimits_h

#include <functional>
#include <initializer_list>
#include <utility>
#include <vector>

#include <QtCore/QtGlobal>

#include "HifiSockAddr.h"
#include "NodeType.h"

class Node;

// How large a message of several packets may be, and who may send one. A process puts a message together only for a
// type it listens to, and only up to what that listener states; the rest is refused at its first part. The script
// engine checks the same numbers when a script sends, so a script hears "too big" instead of a message lost on the way.
namespace message_limits {

constexpr qint64 KIB = 1024;
constexpr qint64 MIB = 1024 * KIB;

// One sender: how many messages it may have open (arriving) at once, and the bytes it may have pending past the
// largest open message's limit. The bytes are the bound (every open message also counts MESSAGE_OVERHEAD_BYTES); the
// count is a second line, generous because an honest sender on a lossy link has many messages waiting for a resent
// last part while it goes on sending new ones.
constexpr int OPEN_MESSAGES_PER_SENDER = 256;
constexpr qint64 SENDER_EXTRA_BYTES = 1 * MIB;

// One process: every byte pending across all senders (put together, or held while an earlier part is late).
constexpr qint64 PROCESS_PENDING_BYTES = 512 * MIB;

// Messages one connection may be receiving at once: the open ones and those whose first part is late. Each also counts
// MESSAGE_OVERHEAD_BYTES against what its sender may have held; past either a new message is given up at once.
constexpr int MESSAGES_IN_PROGRESS_PER_CONNECTION = 2 * OPEN_MESSAGES_PER_SENDER;

// What a message in progress costs besides its bytes (its objects and its place in the lists), counted against its
// sender's budget and the process's from when it is made until it ends, whichever way it ends.
constexpr qint64 MESSAGE_OVERHEAD_BYTES = 1 * KIB;

// A type that an honest sender sends many of at once has a sender budget of its own: what one honest sender can have
// in progress at once, the larger of MESSAGES_SENT_AT_ONCE at the type's honest largest (a sender's queue interleaves
// that many lists) and OPEN_MESSAGES_PER_SENDER waiting on a resent part at the type's honest largest, each with its
// overhead. Any other type's budget is its limit plus SENDER_EXTRA_BYTES.
constexpr int MESSAGES_SENT_AT_ONCE = 16;   // udt::PacketQueue's MAX_CHANNELS_SENT_CONCURRENTLY

// Parts held while an earlier part of the same message is late: no honest sender is further ahead than its window.
constexpr qint64 MAX_PARTS_AHEAD = 25600;   // udt::MAX_PACKETS_IN_FLIGHT
// A held part counts its bytes and this much more (the packet object, its buffer's header, its place in the list), so
// many tiny parts cost a sender what they cost the process.
constexpr qint64 HELD_PART_OVERHEAD_BYTES = 256;

// MessagesData through the messages mixer (Messages.sendMessage, Messages.sendData), both ways.
constexpr qint64 MESSAGES_DATA_BYTES = 1 * MIB;
// One sender's MessagesData to the messages mixer: scripts' messages are usually under 10 KB (large JSON state tens of
// KB) and residents' at most 16 KiB, so OPEN_MESSAGES_PER_SENDER of 16 KiB. That also holds four messages near the
// limit at once; a fifth near the limit, while those four are in progress, is refused.
constexpr qint64 MESSAGES_DATA_SENDER_BYTES = OPEN_MESSAGES_PER_SENDER * (16 * KIB + MESSAGE_OVERHEAD_BYTES);
// MessagesData from the messages mixer to an app, agent or script server: the mixer passes on every sender's messages
// on the channels listened to, so as many as it sends at once, each at the limit.
constexpr qint64 MESSAGES_FROM_MIXER_SENDER_BYTES = MESSAGES_SENT_AT_ONCE * (MESSAGES_DATA_BYTES + MESSAGE_OVERHEAD_BYTES);
// MessagesData from the entity server: the native editor's entity list (about 40 bytes an entity, compressed).
constexpr qint64 ENTITY_LIST_BYTES = 16 * MIB;
// EntityScriptCallMethod, both ways (Entities.callEntityServerMethod and the answers), and its method name.
constexpr qint64 ENTITY_SCRIPT_CALL_BYTES = 256 * KIB;
constexpr int ENTITY_SCRIPT_METHOD_NAME_BYTES = 256;
// A script may call many at once (one message a call): as many as a sender sends at once, each at the limit.
constexpr qint64 ENTITY_SCRIPT_CALL_SENDER_BYTES = MESSAGES_SENT_AT_ONCE * (ENTITY_SCRIPT_CALL_BYTES + MESSAGE_OVERHEAD_BYTES);
// EntityScriptGetStatusReply (a script's status and error text).
constexpr qint64 ENTITY_SCRIPT_STATUS_REPLY_BYTES = 256 * KIB;
// EntityServerScriptLog to the app (server scripts' log lines).
constexpr qint64 SCRIPT_LOG_BYTES = 1 * MIB;
// The script server to an app is one sender; it pushes every 100 ms, so on a slow link as many as a sender sends at
// once, each at the limit.
constexpr qint64 SCRIPT_LOG_SENDER_BYTES = MESSAGES_SENT_AT_ONCE * (SCRIPT_LOG_BYTES + MESSAGE_OVERHEAD_BYTES);
// AssetMappingOperation (to the asset server) and its reply (a big world's whole mapping list). An honest operation is
// a few paths, so the default budget holds as many as a sender sends at once.
constexpr qint64 ASSET_MAPPING_OPERATION_BYTES = 4 * MIB;
constexpr qint64 ASSET_MAPPING_REPLY_BYTES = 16 * MIB;
// AssetGetReply: one file, up to the largest download kind (ResourceSizeLimit), plus its header.
constexpr qint64 ASSET_GET_REPLY_BYTES = 128 * MIB + 1 * KIB;
// The asset server's downloads at once from one sender (ResourceCache asks ten at a time; scripts ask a few more).
constexpr qint64 ASSET_GET_REPLY_SENDER_BYTES = 4 * ASSET_GET_REPLY_BYTES;
// AssetUpload: the asset server's file size limit plus this much for the message's header.
constexpr qint64 ASSET_UPLOAD_HEADER_BYTES = 1 * KIB;
// A writer's uploads in progress at once: one at the file size limit and, beside it, as many as a sender sends at once
// of a large model or texture (the asset migrator starts an upload for each file it has fetched, and a script may
// upload in a loop). A writer holds a right the world's owner gives; it stays well under the asset server's own budget
// (the file size limit plus PROCESS_PENDING_BYTES), so one writer can't shut out another. More than that in parallel
// gets an upload error in the app.
constexpr qint64 ASSET_UPLOADS_BESIDE_ONE_BYTES = MESSAGES_SENT_AT_ONCE * 16 * MIB;
// NodeJsonStats from an assignment client to its domain server.
constexpr qint64 NODE_JSON_STATS_BYTES = 4 * MIB;
// A world file between the entity server and its domain server (OctreeDataPersist, OctreeDataFileReply), gzipped.
constexpr qint64 WORLD_FILE_BYTES = 64 * MIB;
// DomainSettings from the domain server.
constexpr qint64 DOMAIN_SETTINGS_BYTES = 16 * MIB;
// EntityAdd: one entity a message (OctreeEditPacketSender::queueOctreeEditMessage), at most ten edit packets' room and
// a sequence number and a time: 14,410 bytes in 11 parts (EntityEditPacketSender::queueEditEntityMessage). A paste sends
// one for each entity at once. One holds at most 18 KiB here (its first part late: the other ten parts with their
// overhead, and its place in the connection), so the budget is OPEN_MESSAGES_PER_SENDER of those.
constexpr qint64 ENTITY_ADD_BYTES = 64 * KIB;
constexpr qint64 ENTITY_ADD_SENDER_BYTES = OPEN_MESSAGES_PER_SENDER * 18 * KIB;
// Small lists: a status ask, a channel name, an ignore list, the editor's entity list ask. Honest ones are under 1 KB,
// so the default budget holds as many as a sender sends at once at the limit, and OPEN_MESSAGES_PER_SENDER of them.
constexpr qint64 SMALL_MESSAGE_BYTES = 64 * KIB;

}

// What one listener takes as a message of several packets, judged at the message's first part: the largest this sender
// may send in one message, 0 = single packets only. Default: single packets only.
class MessageLimit {
public:
    // the sender's address, and its node when the type is sourced and the node is admitted (else null)
    using BySender = std::function<qint64(const HifiSockAddr& senderAddress, const Node* sourceNode)>;

    MessageLimit() = default;

    // from any admitted node whose source id was verified (a type with no source, or one sent before the sender is
    // verified, gets single packets)
    static MessageLimit upTo(qint64 maxBytes, qint64 senderBytes = 0);

    // decided per sender (who may send it, and how much)
    static MessageLimit bySender(BySender bySender, qint64 senderBytes = 0);

    // only from one address (the domain server, the world's entity server, ...): the six senders that are not verified
    // nodes are judged by the address they send from, which the process knows
    static MessageLimit fromAddress(std::function<HifiSockAddr()> trustedAddress, qint64 maxBytes);

    // only from a node of one kind (the avatar mixer, the asset server, ...), sending from one of its own addresses
    static MessageLimit fromNodeType(NodeType_t nodeType, qint64 maxBytes, qint64 senderBytes = 0);
    static MessageLimit fromNodeTypes(std::initializer_list<std::pair<NodeType_t, qint64>> maxBytesByType,
                                      qint64 senderBytes = 0);

    // only from one of the world's assignment clients (any node but an app), sending from its own address: the domain
    // server's stats, whose source id is claimed, not verified
    static MessageLimit fromAssignmentClient(qint64 maxBytes);

    // an asset upload: only from a node with the right to write to the asset server, up to its file size limit; its
    // sender may have ASSET_UPLOADS_BESIDE_ONE_BYTES more in progress
    static MessageLimit fromAssetWriters(std::function<qint64()> fileSizeLimit);

    // verifiedSource: the type carries a source id that this process checks (sourced, and not on the list of types
    // sent before a sender is verified). The functions given above never call back into PacketReceiver: they read
    // the node, an address or a size, and run under its listener lock.
    qint64 forSender(const HifiSockAddr& senderAddress, const Node* sourceNode, bool verifiedSource) const;

    // the bytes a sender may have pending across its open messages while one of these is open
    qint64 senderBudget(qint64 maxBytes) const;

private:
    qint64 _maxBytes { 0 };
    qint64 _senderBytes { 0 };
    qint64 _senderExtraBytes { message_limits::SENDER_EXTRA_BYTES };
    BySender _bySender;
};

// a node sent this from one of its own addresses (its active one, or the public or local one it was given)
bool sentByNode(const Node* node, const HifiSockAddr& senderAddress);

#endif // hifi_MessageLimits_h
