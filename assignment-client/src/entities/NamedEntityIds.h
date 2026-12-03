//
//  NamedEntityIds.h
//  assignment-client/src/entities
//
//  Created by servers on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The entity ids the avatar mixer names in its entity query (EntityJSONQueryProperties::NAMED_IDS_PROPERTY; the ids
//  of entities avatars wear, WornWorldIds.h). The entity server's send thread for the mixer answers each id once while
//  it stays named: "found" when its tree holds an entity under the id, "not found" when it doesn't. An answer is a list
//  of ids, never the entity: nothing named enters the mixer's own tree.
//
//  The answers travel in the entity server's erase packet format (flags, sequence, time sent, a count, the ids), marked
//  in the flags byte. Every reader of an erase passes over that byte (EntityTree::processEraseMessage) and the entity
//  server's own erases leave it 0: EntityServer::sendSpecialPackets is their only sender, writing flags 0 into its
//  first packet (EntityServer.cpp:249-250) and the same 0 into each further one (:302); the answers here are the only
//  other erase-format packets. So no protocol version changes: only the avatar
//  mixer is sent answers, it never hands one to the erase reader, an older mixer never names ids, and both programs
//  ship in one server package.
//

#ifndef hifi_NamedEntityIds_h
#define hifi_NamedEntityIds_h

#include <cstring>
#include <deque>
#include <memory>
#include <unordered_set>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QJsonArray>
#include <QtCore/QUuid>

#include <NLPacket.h>
#include <NodeType.h>
#include <OctreePacketData.h>
#include <SharedUtil.h>
#include <UUIDHasher.h>

namespace named_entity_ids {

// the most entries read from one query's list (the avatar mixer names at most 16 at a time)
const int MAX_NAMED_IDS = 1024;

// Who may name ids: the avatar mixer, by the node type the domain server gave the querying node (never anything in
// the query). Anyone else's list is not read, and nobody else is ever sent an answer.
inline bool mayNameIds(NodeType_t type) {
    return type == NodeType::AvatarMixer;
}

// the flags byte of an answer
const OCTREE_PACKET_FLAGS ANSWER_FOUND = 0x01;       // the entity server holds an entity under each id
const OCTREE_PACKET_FLAGS ANSWER_NOT_FOUND = 0x02;   // it holds none under any of them

const int ERASE_HEADER_BYTES =
    (int)(sizeof(OCTREE_PACKET_FLAGS) + sizeof(OCTREE_PACKET_SEQUENCE) + sizeof(OCTREE_PACKET_SENT_TIME));

enum class EraseKind {
    Erase,      // flags 0: an ordinary erase, for the erase reader
    Found,      // an answer: entities under these ids
    NotFound,   // an answer: no entities under these ids
    Dropped     // any other flags (both answer bits, or an unknown bit): nobody reads it
};

struct ReadErase {
    EraseKind kind { EraseKind::Erase };
    std::vector<QUuid> ids;   // an answer's ids only
};

// What an erase-format packet from the entity server is. An answer's ids are read up to the count it gives and never
// past the data's end.
inline ReadErase readErase(const QByteArray& payload) {
    ReadErase read;
    if (payload.isEmpty()) {
        return read;   // no flags byte: left to the erase reader, as before
    }
    const OCTREE_PACKET_FLAGS flags = (OCTREE_PACKET_FLAGS)payload[0];
    if (flags == 0) {
        return read;
    }
    if (flags != ANSWER_FOUND && flags != ANSWER_NOT_FOUND) {
        read.kind = EraseKind::Dropped;
        return read;
    }
    read.kind = flags == ANSWER_FOUND ? EraseKind::Found : EraseKind::NotFound;
    if (payload.size() < ERASE_HEADER_BYTES + (int)sizeof(uint16_t)) {
        return read;
    }
    uint16_t count = 0;
    memcpy(&count, payload.constData() + ERASE_HEADER_BYTES, sizeof(count));
    int at = ERASE_HEADER_BYTES + (int)sizeof(count);
    for (int i = 0; i < count && at + NUM_BYTES_RFC4122_UUID <= payload.size(); ++i, at += NUM_BYTES_RFC4122_UUID) {
        read.ids.push_back(QUuid::fromRfc4122(payload.mid(at, NUM_BYTES_RFC4122_UUID)));
    }
    return read;
}

// The answer packets for `ids`, reliable, as many as the ids need. `answer`: ANSWER_FOUND or ANSWER_NOT_FOUND. The
// sequence number is the viewer's current one, not advanced (the mixer reads answers itself and never looks at it).
inline std::vector<std::unique_ptr<NLPacket>> answerPackets(const std::vector<QUuid>& ids, OCTREE_PACKET_FLAGS answer,
                                                            OCTREE_PACKET_SEQUENCE sequence) {
    std::vector<std::unique_ptr<NLPacket>> packets;
    std::unique_ptr<NLPacket> packet;
    uint16_t count = 0;
    qint64 countAt = 0;
    auto finish = [&] {
        packet->seek(countAt);
        packet->writePrimitive(count);
        packet->seek(packet->getPayloadSize());
        packets.push_back(std::move(packet));
    };
    for (const auto& id : ids) {
        if (packet && packet->bytesAvailableForWrite() < NUM_BYTES_RFC4122_UUID) {
            finish();
        }
        if (!packet) {
            packet = NLPacket::create(PacketType::EntityErase, -1, true);
            packet->writePrimitive(answer);
            packet->writePrimitive(sequence);
            const OCTREE_PACKET_SENT_TIME now = usecTimestampNow();
            packet->writePrimitive(now);
            count = 0;
            countAt = packet->pos();
            packet->writePrimitive(count);
        }
        packet->write(id.toRfc4122());
        ++count;
    }
    if (packet) {
        finish();
    }
    return packets;
}

// The ids the avatar mixer's query names, as its send thread keeps them.
class NamedEntityIds {
public:
    // The query's list now. Returns the ids new to it, to be looked up and answered; the ids no longer in it are
    // forgotten (named again, they are answered again). The same list as last time returns nothing and costs no lookup.
    // Only the first MAX_NAMED_IDS entries are read, and an entry that isn't an id is passed over.
    std::vector<QUuid> update(const QJsonArray& list) {
        std::vector<QUuid> newIds;
        if (list == _lastList) {
            return newIds;
        }
        _lastList = list;

        std::unordered_set<QUuid> named;
        for (int i = 0; i < list.size() && i < MAX_NAMED_IDS; ++i) {
            const QUuid id(list[i].toString());
            if (!id.isNull()) {
                named.insert(id);
            }
        }
        for (auto it = _named.begin(); it != _named.end();) {
            it = named.count(*it) ? std::next(it) : _named.erase(it);
        }
        for (const auto& id : named) {
            if (_named.insert(id).second) {
                newIds.push_back(id);
            }
        }
        return newIds;
    }

    int namedCount() const { return (int)_named.size(); }

private:
    QJsonArray _lastList;
    std::unordered_set<QUuid> _named;   // answered and still named
};

// The ids the mixer was told "not found" for. An entity added later under one of them (an add keeps the id its sender
// chose) is answered "found" at once, unasked, and the add goes through. Kept by the mixer's send thread: it records
// after each lookup round, and the tree's add signal reaches it as a queued call on the same thread, between its
// passes (GenericThread::threadRoutine), so an add after a lookup is always seen after the record. Bounded, the oldest
// forgotten first (the mixer asks a worn id again every so often, WornWorldIds::ANSWER_AGE_USECS, for those).
class NotFoundIds {
public:
    static constexpr size_t MAX_IDS = 16384;

    void record(const std::vector<QUuid>& ids) {
        for (const auto& id : ids) {
            if (_ids.insert(id).second) {
                _order.push_back(id);
            }
        }
        while (_ids.size() > MAX_IDS && !_order.empty()) {
            _ids.erase(_order.front());
            _order.pop_front();
        }
        // ids that left by an add stay in the order until they reach its front; keep it bounded
        if (_order.size() > 2 * MAX_IDS) {
            std::deque<QUuid> order;
            for (const auto& id : _order) {
                if (_ids.count(id)) {
                    order.push_back(id);
                }
            }
            _order.swap(order);
        }
    }

    // an entity was added under `id`: answered "found" at the next pass when it was recorded
    void added(const QUuid& id) {
        if (_ids.erase(id)) {
            _found.push_back(id);
        }
    }

    // the ids to answer "found" now
    std::vector<QUuid> takeFound() {
        std::vector<QUuid> found;
        found.swap(_found);
        return found;
    }

    bool isRecorded(const QUuid& id) const { return _ids.count(id) > 0; }
    int recordedCount() const { return (int)_ids.size(); }

private:
    std::unordered_set<QUuid> _ids;
    std::deque<QUuid> _order;
    std::vector<QUuid> _found;
};

}

#endif // hifi_NamedEntityIds_h
