//
//  WornIdIndex.h
//  assignment-client/src/avatars
//
//  Created by servers on 2026-11-29.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Every id an avatar in the mixer wears now, whoever wears it, so the mixer can tell when an avatar's own parent is
//  something another avatar (or the avatar itself) wears (AvatarMixerClientData::parseData). Each wearer's worker
//  reads only its own trait list, and workers run different wearers at the same time, so the ids go into this one
//  index with its own lock; a worker asks it only about an avatar whose parent isn't none.
//
//  An id is in while a version of it is passed on (never while it is held, refused or kept aside: a world entity's id
//  under a refused worn entity must never unseat the riders parented to that world entity), until it is taken away,
//  deleted or its wearer goes away. Two wearers may send the same id, so the index counts wearers per id. Bounded by
//  what the mixer passes on: at most AVATAR_ENTITY_LIMITS.maxLive ids per wearer (AvatarMixerChecks.h). Each add moves
//  a generation on, so an avatar whose parent was judged before can be judged again (a quiet app sends nothing new).
//
//  It also keeps who OWNS each worn id (security #393): an id belongs to the first wearer whose version of it reaches
//  the mixer, until that wearer deletes it or goes away, through every state in between (passed on, waiting, held,
//  kept aside, refused), so nothing another wearer sends under it is ever passed on. Another wearer's version under an
//  owned id waits for it (WornIdContests, at most 60 s from its first try, a clock its own deletes and re-sends never
//  start again, so nobody can lurk for an id); when the owner lets the id go it is handed
//  straight to ONE waiter, under the lock (nobody else can claim it then): first one whose node's public address equals
//  the leaving owner's (a reconnect from the same network: a reconnect is a new node, the old one lingers until it is
//  killed), else the oldest; that waiter's own worker takes it up at its next poll. Addresses are never logged. Claims
//  per wearer are bounded by avatar_mixer_checks::AVATAR_ENTITY_LIMITS (at most 1,024 listed ids, 256 live).
//

#ifndef hifi_WornIdIndex_h
#define hifi_WornIdIndex_h

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QUuid>
#include <QtNetwork/QHostAddress>

#include <AvatarTraits.h>
#include <UUIDHasher.h>

#include "WornParents.h"

namespace worn_id_index {

// Shared by the mixer's worker threads (each adds and removes its wearers' ids, and asks about parents) and whatever
// thread a wearer's client data goes away on.
class WornIdIndex {
public:
    void add(const QUuid& id) {
        std::lock_guard<std::mutex> lock(_mutex);
        ++_wearers[id];
        _generation.fetch_add(1);
    }

    void remove(const QUuid& id) {
        std::lock_guard<std::mutex> lock(_mutex);
        auto found = _wearers.find(id);
        if (found != _wearers.end() && --found->second <= 0) {
            _wearers.erase(found);
        }
    }

    bool contains(const QUuid& id) const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _wearers.find(id) != _wearers.end();
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _wearers.size();
    }

    // moves on with each add (read with no lock: a parent judged before a reading is judged again after it moves)
    uint64_t generation() const { return _generation.load(); }

    // #393, owners. Each takes the lock once and does only the map's work under it (performance's items 1 and 2).
    // Full: another wearer owns it and MAX_WAITERS already wait for it (the asking one doesn't wait).
    enum class Claim { Mine, Taken, Full };
    // waiters per id, so the work under the lock is bounded: a release walks at most this many per id (+ 1, the
    // place kept for the owner's own address), and a wearer going away lets go of at most its listed ids
    // (AVATAR_ENTITY_LIMITS: 1,024)
    static constexpr size_t MAX_WAITERS = 16;

    // `wearer` asks for `id` (a version of an id new to it arrived): Mine when nobody owned it (now the wearer's) or the
    // wearer owns it already; Taken when another wearer owns it, and then, with `wait`, the wearer waits for it, its
    // place in line kept by `since`, its first contested try under the id (security's MUST 2)
    Claim claim(const QUuid& id, const QUuid& wearer, const QHostAddress& address, quint64 since, bool wait) {
        auto lock = ownersLock();
        auto found = _owners.find(id);
        if (found == _owners.end()) {
            _owners.emplace(id, Owner { wearer, address, {} });
            return Claim::Mine;
        }
        Owner& owner = found->second;
        if (owner.wearer == wearer) {
            return Claim::Mine;
        }
        if (wait && std::none_of(owner.waiters.begin(), owner.waiters.end(),
                                 [&wearer](const Waiter& waiter) { return waiter.wearer == wearer; })) {
            // one place more, never taken by others, for a waiter from the owner's own address (a reconnect keeps
            // the app's ids): strangers filling the 16 can't keep the person's own new node out (security's MUST 3)
            if (owner.waiters.size() >= MAX_WAITERS &&
                !(owner.waiters.size() == MAX_WAITERS && !owner.address.isNull() && address == owner.address &&
                  std::none_of(owner.waiters.begin(), owner.waiters.end(),
                               [&owner](const Waiter& waiter) { return waiter.address == owner.address; }))) {
                return Claim::Full;
            }
            owner.waiters.push_back(Waiter { wearer, address, since });
        }
        return Claim::Taken;
    }

    // a poll of the ids `wearer` waits for: mine[i] when ids[i] is the wearer's now (handed over); an expired one that
    // isn't stops waiting
    void owned(const QUuid& wearer, const std::vector<QUuid>& ids, const std::vector<char>& expired,
               std::vector<char>& mine) {
        mine.assign(ids.size(), 0);
        auto lock = ownersLock();
        for (size_t i = 0; i < ids.size(); i++) {
            auto found = _owners.find(ids[i]);
            if (found == _owners.end()) {
                continue;   // can't be: a waiter's id always has an owner; it claims again at its app's next version
            }
            if (found->second.wearer == wearer) {
                mine[i] = 1;
            } else if (expired[i]) {
                dropWaiter(found->second, wearer);
            }
        }
    }

    // `wearer` lets go of these ids (deleted, its wait ended, or it is going away): one it owns goes to one waiter, or
    // to nobody; one it waits for stops waiting
    void release(const QUuid& wearer, const std::vector<QUuid>& ids) {
        auto lock = ownersLock();
        for (const QUuid& id : ids) {
            auto found = _owners.find(id);
            if (found == _owners.end()) {
                continue;
            }
            Owner& owner = found->second;
            if (owner.wearer != wearer) {
                dropWaiter(owner, wearer);
                continue;
            }
            if (owner.waiters.empty()) {
                _owners.erase(found);
                continue;
            }
            // handed over (security's MUST 1): a waiter from the leaving owner's address first, else the oldest
            auto next = owner.waiters.end();
            if (!owner.address.isNull()) {
                next = std::find_if(owner.waiters.begin(), owner.waiters.end(),
                                    [&owner](const Waiter& waiter) { return waiter.address == owner.address; });
            }
            if (next == owner.waiters.end()) {
                next = std::min_element(owner.waiters.begin(), owner.waiters.end(),
                                        [](const Waiter& a, const Waiter& b) { return a.since < b.since; });
            }
            owner.wearer = next->wearer;
            owner.address = next->address;
            owner.waiters.erase(next);
        }
    }

    // `wearer` stops waiting for `id` (its newer version had no room): Mine when the id was handed to it meanwhile (it
    // keeps it), else Taken and it waits no more; one lock take
    Claim stopWaiting(const QUuid& id, const QUuid& wearer) {
        auto lock = ownersLock();
        auto found = _owners.find(id);
        if (found == _owners.end()) {
            return Claim::Taken;   // can't be (a waiter's id always has an owner); its next version claims it
        }
        if (found->second.wearer == wearer) {
            return Claim::Mine;
        }
        dropWaiter(found->second, wearer);
        return Claim::Taken;
    }

    // how many times the owners' lock was taken (claim, owned, release, stopWaiting), for the unit rows
    uint64_t ownerLockTakes() const { return _ownerLockTakes.load(std::memory_order_relaxed); }

    // who owns an id now (null: nobody), for the unit rows
    QUuid ownerOf(const QUuid& id) const {
        std::lock_guard<std::mutex> lock(_mutex);
        auto found = _owners.find(id);
        return found == _owners.end() ? QUuid() : found->second.wearer;
    }

    size_t ownedCount() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _owners.size();
    }

private:
    struct Waiter {
        QUuid wearer;
        QHostAddress address;
        quint64 since;   // its first contested try
    };
    struct Owner {
        QUuid wearer;
        QHostAddress address;
        std::vector<Waiter> waiters;
    };

    std::unique_lock<std::mutex> ownersLock() const {
        _ownerLockTakes.fetch_add(1, std::memory_order_relaxed);
        return std::unique_lock<std::mutex>(_mutex);
    }

    static void dropWaiter(Owner& owner, const QUuid& wearer) {
        owner.waiters.erase(std::remove_if(owner.waiters.begin(), owner.waiters.end(),
                                           [&wearer](const Waiter& waiter) { return waiter.wearer == wearer; }),
                            owner.waiters.end());
    }

    std::atomic<uint64_t> _generation { 0 };
    mutable std::mutex _mutex;
    std::unordered_map<QUuid, int> _wearers;  // how many wearers have each id
    std::unordered_map<QUuid, Owner> _owners;  // #393: who owns each worn id, and who waits for it
    mutable std::atomic<uint64_t> _ownerLockTakes { 0 };
};

// One wearer's ids in the index, used on that wearer's worker only (the mixer's client data owns one): a repeat costs
// no lock, and whatever it put in leaves with it.
class WornIdIndexEntries {
public:
    explicit WornIdIndexEntries(std::shared_ptr<WornIdIndex> index) : _index(std::move(index)) {}
    WornIdIndexEntries(const WornIdIndexEntries&) = delete;
    WornIdIndexEntries& operator=(const WornIdIndexEntries&) = delete;
    ~WornIdIndexEntries() {
        for (const auto& id : _ids) {
            _index->remove(id);
        }
    }

    // a version of a worn entity under this id was passed on
    void worn(const QUuid& id) {
        if (_ids.insert(id).second) {
            _index->add(id);
        }
    }

    // taken away (refused, kept aside) or deleted
    void gone(const QUuid& id) {
        if (_ids.erase(id) > 0) {
            _index->remove(id);
        }
    }

    size_t size() const { return _ids.size(); }

private:
    std::shared_ptr<WornIdIndex> _index;
    std::unordered_set<QUuid> _ids;
};

// #393: one wearer's claims on the ids it wears, and its versions waiting under an id another wearer owns. Used on that
// wearer's worker only (the mixer's client data owns one); whatever it claimed or waited for is let go with it (one
// lock take). A version of an id the wearer owns costs no lock; a newer version of a waiting one replaces its bytes
// with no lock.
//
// The 60 s run from the wearer's FIRST contested try under an id, and nothing the wearer does starts them again: not
// a newer version, not a delete and a re-send, not a version with no room (security's MUST 2, no lurking). Once they
// have run out, its versions under that id are refused at once while another wearer owns it. The clock goes only when
// the wearer claims the id (it was free, or handed to it) or goes away. A try that isn't a wait (refused) takes the
// lock at most once a second per id, so a refused wearer re-sending at its app's rate barely touches it (performance's
// item 1). At most one try's record per id the wearer lists (AVATAR_ENTITY_LIMITS: 1,024).
class WornIdContests {
public:
    using Version = AvatarTraits::TraitVersion;
    static constexpr int MAX_WAITING = 128;                    // the app wears at most 128 (MAX_NUM_AVATAR_ENTITIES)
    static constexpr int MAX_WAITING_BYTES = 1024 * 1024;
    static constexpr quint64 WAIT_USECS = 60 * USECS_PER_SECOND;   // = WornParents::WAIT_USECS
    static constexpr quint64 POLL_USECS = USECS_PER_SECOND;

    enum class Arrival {
        Mine,    // the wearer's id: judged as any version
        Waits,   // another wearer's: kept here, nobody gets it
        Refused  // another wearer's, and no room to wait (full) or its 60 s ran out: nobody gets it
    };

    WornIdContests(std::shared_ptr<WornIdIndex> index, std::shared_ptr<worn_parents::Shared> shared,
                   const QUuid& wearer) :
        _index(std::move(index)), _shared(std::move(shared)), _wearer(wearer) {}
    WornIdContests(const WornIdContests&) = delete;
    WornIdContests& operator=(const WornIdContests&) = delete;
    ~WornIdContests() {
        std::vector<QUuid> ids(_claimed.begin(), _claimed.end());
        for (const auto& waiting : _waiting) {
            ids.push_back(waiting.first);
            _shared->giveBackContested(waiting.second.data.size());
        }
        if (!ids.empty()) {
            _index->release(_wearer, ids);
        }
    }

    // a new version of a worn entity under `id` from this wearer, at `now`, from its node's public `address`
    Arrival arrive(const QUuid& id, Version version, const QByteArray& data, const QHostAddress& address,
                   quint64 now) {
        if (_claimed.count(id)) {
            return Arrival::Mine;
        }
        auto waiting = _waiting.find(id);
        if (waiting != _waiting.end()) {
            const int grow = data.size() - waiting->second.data.size();
            if (grow > 0 && (_waitingBytes + grow > MAX_WAITING_BYTES || !_shared->reserveContested(grow))) {
                // no room for the newer version: it stops waiting (its first try's time stays), unless the id was
                // handed to this wearer since the last poll: then it is the wearer's, judged as any version
                dropWaiting(waiting);
                if (_index->stopWaiting(id, _wearer) == WornIdIndex::Claim::Mine) {
                    takeUp(id);
                    _shared->addContest(worn_parents::Shared::ContestPassed);
                    return Arrival::Mine;
                }
                _shared->addContest(worn_parents::Shared::ContestRefusedFull);
                return Arrival::Refused;
            }
            if (grow < 0) {
                _shared->giveBackContested(-grow);
            }
            _waitingBytes += grow;
            waiting->second.version = version;
            waiting->second.data = data;
            return Arrival::Waits;
        }
        auto tried = _tries.find(id);
        if (tried != _tries.end() && !atLeast(now, tried->second.last, POLL_USECS)) {
            // tried within the last second and refused (a wait would be in _waiting): refused again, no lock
            _shared->addContest(atLeast(now, tried->second.since, WAIT_USECS)
                                ? worn_parents::Shared::ContestRefusedOld : worn_parents::Shared::ContestRefusedFull);
            return Arrival::Refused;
        }
        const quint64 since = tried != _tries.end() ? tried->second.since : now;
        const bool old = atLeast(now, since, WAIT_USECS);
        const bool room = !old && !data.isEmpty() && (int)_waiting.size() < MAX_WAITING &&
                          _waitingBytes + data.size() <= MAX_WAITING_BYTES;
        const bool reserved = room && _shared->reserveContested(data.size());
        const WornIdIndex::Claim claim = _index->claim(id, _wearer, address, since, reserved);
        if (claim == WornIdIndex::Claim::Mine) {
            if (reserved) {
                _shared->giveBackContested(data.size());
            }
            takeUp(id);
            return Arrival::Mine;
        }
        if (tried == _tries.end()) {
            _tries.emplace(id, Try { now, now });
        } else {
            tried->second.last = now;
        }
        if (!reserved || claim == WornIdIndex::Claim::Full) {
            // no room here, in the pool, or among the id's waiters: refused, its reservation given back
            if (reserved) {
                _shared->giveBackContested(data.size());
            }
            _shared->addContest(old ? worn_parents::Shared::ContestRefusedOld : worn_parents::Shared::ContestRefusedFull);
            return Arrival::Refused;
        }
        _waiting.emplace(id, Waiting { version, data, since });
        _waitingBytes += data.size();
        _shared->addContest(worn_parents::Shared::ContestWaited);
        return Arrival::Waits;
    }

    // the wearer deleted `id`: its claim is let go (handed to a waiter), or its wait ends; a first try's time stays
    void deleted(const QUuid& id) {
        bool let = _claimed.erase(id) > 0;
        auto waiting = _waiting.find(id);
        if (waiting != _waiting.end()) {
            dropWaiting(waiting);
            let = true;
        }
        if (let) {
            _index->release(_wearer, { id });
        }
    }

    bool owns(const QUuid& id) const { return _claimed.count(id) > 0; }
    bool isWaiting(const QUuid& id) const { return _waiting.count(id) > 0; }

    // each frame: an empty test, no lock, no clock (performance's item 3)
    bool hasWaiting() const { return !_waiting.empty(); }

    // at most once a second while any wait (one lock take for them all): one handed over is given to admit(id,
    // version, data), now the wearer's, to be judged in full as a new version; one whose 60 s ran out goes to
    // refuse(id, version), and the wearer's next versions under it are refused at once while another wearer owns it
    template <typename Admit, typename Refuse>
    void poll(quint64 now, Admit&& admit, Refuse&& refuse) {
        if (_waiting.empty() || (_lastPoll != 0 && !atLeast(now, _lastPoll, POLL_USECS))) {
            return;
        }
        _lastPoll = now;
        std::vector<QUuid> ids;
        std::vector<char> expired;
        ids.reserve(_waiting.size());
        expired.reserve(_waiting.size());
        for (const auto& waiting : _waiting) {
            ids.push_back(waiting.first);
            expired.push_back(atLeast(now, waiting.second.since, WAIT_USECS) ? 1 : 0);
        }
        std::vector<char> mine;
        _index->owned(_wearer, ids, expired, mine);
        for (size_t i = 0; i < ids.size(); i++) {
            if (!mine[i] && !expired[i]) {
                continue;
            }
            auto waiting = _waiting.find(ids[i]);
            const Version version = waiting->second.version;
            const QByteArray data = waiting->second.data;
            dropWaiting(waiting);
            if (mine[i]) {
                takeUp(ids[i]);
                _shared->addContest(worn_parents::Shared::ContestPassed);
                admit(ids[i], version, data);
            } else {
                _shared->addContest(worn_parents::Shared::ContestRefusedOld);
                refuse(ids[i], version);
            }
        }
    }

    size_t waitingCount() const { return _waiting.size(); }
    int waitingBytes() const { return _waitingBytes; }
    size_t triesCount() const { return _tries.size(); }

private:
    struct Waiting {
        Version version;
        QByteArray data;
        quint64 since;   // its first contested try (never moved by a newer version)
    };
    struct Try {
        quint64 since;   // the first contested try under the id
        quint64 last;    // the last one that asked the index
    };

    // `now` is at least `span` after `then` (a clock read as earlier than `then` is not)
    static bool atLeast(quint64 now, quint64 then, quint64 span) { return now >= then && now - then >= span; }

    // the id is the wearer's now: its tries are over
    void takeUp(const QUuid& id) {
        _tries.erase(id);
        _claimed.insert(id);
    }

    void dropWaiting(std::unordered_map<QUuid, Waiting>::iterator waiting) {
        _waitingBytes -= waiting->second.data.size();
        _shared->giveBackContested(waiting->second.data.size());
        _waiting.erase(waiting);
    }

    std::shared_ptr<WornIdIndex> _index;
    std::shared_ptr<worn_parents::Shared> _shared;
    QUuid _wearer;
    std::unordered_set<QUuid> _claimed;
    std::unordered_map<QUuid, Waiting> _waiting;
    std::unordered_map<QUuid, Try> _tries;
    int _waitingBytes { 0 };
    quint64 _lastPoll { 0 };
};

}

#endif // hifi_WornIdIndex_h
