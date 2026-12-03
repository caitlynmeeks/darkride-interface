//
//  WornWorldIds.h
//  assignment-client/src/avatars
//
//  Created by servers on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  What the avatar mixer knows about the ids of the entities avatars wear: whether the world holds an entity under the
//  same id. An app makes a fresh id for each thing it wears, so the mixer asks about an id only the first time it sees
//  it worn: its entity query names the id, and the entity server answers each id named "found" or "not found", as a
//  list of ids (NamedEntityIds.h); nothing named ever enters the mixer's own tree. A worn entity under a world entity's
//  id isn't passed on: it is kept aside (parked, WornIdWaits) and passed on, after the same checks a new one gets, once
//  a fresh "not found" for its id comes. A kept answer changes only from "not found" to "found" (an entity added later
//  under the id, which the entity server reports unasked), never back; answers of both kinds are dropped after
//  ANSWER_AGE_USECS, so the id is asked again, and an entity server coming or going drops the "not found" ones only.
//  What all wearers keep aside together is bounded too (MAX_PARKED_BYTES_ALL), and the mixer logs a counts line at
//  most once a minute (countsDue, countsLine: counts only, never an id).
//  Shared by the mixer's worker threads (they ask and read answers) and its main thread (it names ids in the query and
//  takes the answers); nothing here touches an entity tree.
//

#ifndef hifi_WornWorldIds_h
#define hifi_WornWorldIds_h

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QUuid>
#include <QtCore/QVector>

#include <AvatarTraits.h>
#include <NumericalConstants.h>
#include <UUID.h>
#include <UUIDHasher.h>

#include "../entities/NamedEntityIds.h"

namespace worn_world_ids {

enum class Answer {
    Unknown,      // nobody asks about it now
    Asked,        // asked, no answer yet
    NoAnswer,     // named in a query for NO_ANSWER_USECS and no answer came: a held version is passed on, not checked
    NotInWorld,   // the entity server holds no entity under the id
    InWorld       // it does: a worn entity under the id isn't passed on
};

class WornWorldIds {
public:
    static constexpr int MAX_ASKED_PER_WEARER = 64;
    static constexpr int MAX_ASKED = 1024;
    // the ids one query names: a query is one packet (OctreeQuery::getBroadcastData), and 16 ids are about 650 bytes
    static constexpr int MAX_NAMED = 16;
    static constexpr size_t MAX_ANSWERS = 16384;            // the oldest is forgotten first; a forgotten id is asked again
    static constexpr quint64 NO_ANSWER_USECS = 10 * USECS_PER_SECOND;   // then a held version is passed on
    static constexpr quint64 ASK_AGAIN_USECS = 30 * USECS_PER_SECOND;   // and the id asked about again after this
    // new ids join the query at most this often, together: each join costs the entity server one lookup round (one
    // read-lock take). The first id after a quiet spell joins at once; an arrival's items join in one or two rounds.
    static constexpr quint64 NAMING_INTERVAL_USECS = 250 * USECS_PER_MSEC;
    // an answer of either kind is dropped after this, and every id still worn under it is asked again. "Not found": the
    // entity server reports an entity added later under such an id unasked, but forgets the oldest of them past its
    // bound. "Found": the world entity may be gone since, and a worn entity kept aside under its id may come back.
#ifdef DARKRIDE_TEST_WORN_ID_ANSWER_AGE_SECS
    // test builds only (performance's ageing leg), set on that build's own configure line and never on a release or
    // deploy one (release's build check looks for it); it may only shorten the age, and the mixer logs the age in use
    // at its start
    static_assert(DARKRIDE_TEST_WORN_ID_ANSWER_AGE_SECS > 0 && DARKRIDE_TEST_WORN_ID_ANSWER_AGE_SECS < 10 * 60,
                  "DARKRIDE_TEST_WORN_ID_ANSWER_AGE_SECS only shortens the ten-minute age");
    static constexpr quint64 ANSWER_AGE_USECS = (quint64)DARKRIDE_TEST_WORN_ID_ANSWER_AGE_SECS * USECS_PER_SECOND;
#else
    static constexpr quint64 ANSWER_AGE_USECS = 10 * 60 * USECS_PER_SECOND;
#endif
    static constexpr quint64 AGE_SWEEP_USECS = 60 * USECS_PER_SECOND;   // how often the answers are looked through
    // what all wearers keep aside together (WornIdWaits' parked), in bytes; past it a refused worn entity isn't kept
    // aside, as past a wearer's own bound (WornIdWaits::MAX_PARKED_BYTES): 16 wearers at their own bound fill it
    static constexpr qint64 MAX_PARKED_BYTES_ALL = 16 * 1024 * 1024;
    // the counts line comes at most this often (countsDue)
    static constexpr quint64 COUNTS_INTERVAL_USECS = 60 * USECS_PER_SECOND;
    // the counts line's hold times: under each of these, and longer (the last bucket)
    static constexpr int HOLD_BUCKETS = 6;
    static constexpr quint64 HOLD_BUCKET_MSECS[HOLD_BUCKETS - 1] = { 50, 100, 250, 500, 1000 };

    // What waits now, all wearers together, and what happened since the last counts line: counts only, never an id.
    // The wearers add their changes as they happen (one relaxed add for each count that moved); the mixer's main thread
    // reads them once a minute; nothing is read per frame.
    struct Counts {
        qint64 held { 0 };         // worn versions held for an answer about their id, now
        qint64 toCheck { 0 };      // passed-on worn ids still asked about, now
        qint64 keptAwake { 0 };    // kept aside and asked about (or to be asked again), now
        qint64 keptAsleep { 0 };   // kept aside, waiting for the answers to move on, now
        qint64 keptBytes { 0 };    // the bytes kept aside by all wearers, now (MAX_PARKED_BYTES_ALL's count)
        qint64 turnedAway { 0 };   // since the last line: refused and not kept aside because of MAX_PARKED_BYTES_ALL
        qint64 named { 0 };        // since the last line: ids that joined the query
        qint64 found { 0 };        // since the last line: ids the entity server answered "found"
        qint64 notFound { 0 };     // since the last line: ids it answered "not found"
        qint64 lookups { 0 };      // since the last line: answers looked up by the wearers' frames (WornIdWaits::resolve)
        // since the last line: how long worn versions were held, from the first version held to its pass or refusal
        // (what a visitor can see of the hold: a worn item showing late), by HOLD_BUCKET_MSECS, and the longest
        qint64 holds[HOLD_BUCKETS] {};
        qint64 holdLongestMsecs { 0 };
        bool any() const {
            bool anyHold = holdLongestMsecs != 0;
            for (qint64 bucket : holds) {
                anyHold = anyHold || bucket != 0;
            }
            return held || toCheck || keptAwake || keptAsleep || keptBytes || turnedAway || named || found || notFound ||
                   lookups || anyHold;
        }
    };

    // any thread: what is known about a worn id; `serial`, when given, gets the kept answer's serial (0 with none)
    Answer answerFor(const QUuid& id, uint64_t* serial = nullptr) const {
        std::lock_guard<std::mutex> lock(_mutex);
        auto answer = _answers.find(id);
        if (serial) {
            *serial = answer != _answers.end() ? answer->second.serial : 0;
        }
        if (answer != _answers.end()) {
            return answer->second.kept == Kept::NotInWorld ? Answer::NotInWorld : Answer::InWorld;
        }
        auto asked = _asked.find(id);
        if (asked == _asked.end()) {
            return Answer::Unknown;
        }
        return asked->second.gaveUp ? Answer::NoAnswer : Answer::Asked;
    }

    // a worker: `wearer` waits for an answer about `id`. False when it may not ask now (over the limits): the caller keeps
    // the worn version held and asks again later. Each successful ask is released once (release()).
    bool ask(const QUuid& id, const QUuid& wearer) {
        std::lock_guard<std::mutex> lock(_mutex);
        auto asked = _asked.find(id);
        if (asked != _asked.end()) {
            auto& wearers = asked->second.wearers;
            if (std::find(wearers.begin(), wearers.end(), wearer) != wearers.end()) {
                return true;
            }
            if (askedBy(wearer) >= MAX_ASKED_PER_WEARER) {
                return false;
            }
            wearers.push_back(wearer);
            ++_askedPerWearer[wearer];
            if (asked->second.gaveUp) {
                // asked again after a wait with no answer: named again
                asked->second.gaveUp = false;
                asked->second.namedAt = 0;
                queueForNaming(id, wearer);
            }
            return true;
        }
        if ((int)_asked.size() >= MAX_ASKED || askedBy(wearer) >= MAX_ASKED_PER_WEARER) {
            return false;
        }
        Asked entry;
        entry.wearers.push_back(wearer);
        _asked.emplace(id, std::move(entry));
        ++_askedPerWearer[wearer];
        queueForNaming(id, wearer);
        return true;
    }

    // a worker: `wearer` no longer waits for an answer about `id` (it has one, gave up, or left)
    void release(const QUuid& id, const QUuid& wearer) {
        std::lock_guard<std::mutex> lock(_mutex);
        auto asked = _asked.find(id);
        if (asked == _asked.end()) {
            return;
        }
        auto& wearers = asked->second.wearers;
        auto found = std::find(wearers.begin(), wearers.end(), wearer);
        if (found == wearers.end()) {
            return;
        }
        wearers.erase(found);
        auto count = _askedPerWearer.find(wearer);
        if (count != _askedPerWearer.end() && --count->second <= 0) {
            _askedPerWearer.erase(count);
        }
        if (wearers.empty()) {
            _asked.erase(asked);
            _named.erase(std::remove(_named.begin(), _named.end(), id), _named.end());
        }
    }

    // the main thread, each frame: the ids the query names now, at most MAX_NAMED; `newlyNamed` gets the ones named
    // from this call on (an answered id has already left the list, so the caller compares it with the list it last
    // put in the query, not with this one's previous value). Places in the query go to the waiting wearers
    // in turn, one id each, so one wearer's many ids never hold back another's; new ids join at most once each
    // NAMING_INTERVAL_USECS. An id named for NO_ANSWER_USECS without an answer leaves the list (its wearers pass their
    // held versions on and ask again later).
    void namedIds(quint64 now, QVector<QUuid>& named, std::vector<QUuid>& newlyNamed) {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_lastSweep == 0 || now - _lastSweep >= AGE_SWEEP_USECS) {
            _lastSweep = now;
            dropOldAnswers(now);
        }
        for (auto it = _named.begin(); it != _named.end();) {
            auto asked = _asked.find(*it);
            if (asked == _asked.end()) {
                it = _named.erase(it);
            } else if (now - asked->second.namedAt > NO_ANSWER_USECS) {
                asked->second.gaveUp = true;
                it = _named.erase(it);
            } else {
                ++it;
            }
        }
        const bool mayJoin = _lastJoinAt == 0 || now - _lastJoinAt >= NAMING_INTERVAL_USECS;
        const size_t namedBefore = newlyNamed.size();
        while (mayJoin && _named.size() < MAX_NAMED && !_turns.empty()) {
            const QUuid wearer = _turns.front();
            _turns.pop_front();
            auto waiting = _waiting.find(wearer);
            if (waiting == _waiting.end()) {
                continue;
            }
            // this wearer's next id that still waits for a place
            while (!waiting->second.empty()) {
                const QUuid id = waiting->second.front();
                waiting->second.pop_front();
                auto asked = _asked.find(id);
                if (asked != _asked.end() && asked->second.namedAt == 0 && !asked->second.gaveUp && !_answers.count(id) &&
                    !_named.contains(id)) {
                    asked->second.namedAt = now;
                    _named.push_back(id);
                    newlyNamed.push_back(id);
                    _lastJoinAt = now;
                    break;
                }
            }
            if (waiting->second.empty()) {
                _waiting.erase(waiting);
            } else {
                _turns.push_back(wearer);
            }
        }
        if (newlyNamed.size() > namedBefore) {
            _namedCount.fetch_add((qint64)(newlyNamed.size() - namedBefore), std::memory_order_relaxed);
        }
        named = _named;
    }

    // the main thread: a "found" answer from the entity server. An id named now takes it (a world entity has the id).
    // An id not named now takes it only over a kept "not found" (an entity added under it since: the entity server says
    // so unasked), and then everyone wearing it checks it again; anything else changes nothing.
    void answerFound(const std::vector<QUuid>& ids, quint64 now) {
        std::lock_guard<std::mutex> lock(_mutex);
        _foundCount.fetch_add((qint64)ids.size(), std::memory_order_relaxed);
        for (const auto& id : ids) {
            if (_named.contains(id)) {
                setAnswer(id, Kept::InWorld, now);
            } else {
                auto kept = _answers.find(id);
                if (kept != _answers.end() && kept->second.kept == Kept::NotInWorld) {
                    kept->second = { Kept::InWorld, now, ++_answerSerial };
                    ++_generation;
                }
            }
        }
    }

    // the main thread: a "not found" answer. Only an id named now takes it, and never over a kept "found".
    void answerNotInWorld(const std::vector<QUuid>& ids, quint64 now) {
        std::lock_guard<std::mutex> lock(_mutex);
        _notFoundCount.fetch_add((qint64)ids.size(), std::memory_order_relaxed);
        for (const auto& id : ids) {
            if (_named.contains(id)) {
                setAnswer(id, Kept::NotInWorld, now);
            }
        }
    }

    // the main thread: an entity server came or went. Its 'not in the world' answers are dropped (a world id is briefly
    // absent exactly then; its "found" ones are kept until they age), every id still asked about is named again, and
    // the generation moves on: each wearer asks again about everything it wears.
    void entityServerChanged(bool present) {
        std::lock_guard<std::mutex> lock(_mutex);
        for (auto it = _answers.begin(); it != _answers.end();) {
            it = it->second.kept == Kept::NotInWorld ? _answers.erase(it) : std::next(it);
        }
        _named.clear();
        _waiting.clear();
        _turns.clear();
        for (auto& asked : _asked) {
            asked.second.namedAt = 0;
            asked.second.gaveUp = false;
            if (!asked.second.wearers.empty()) {
                queueForNaming(asked.first, asked.second.wearers.front());
            }
        }
        _present = present;
        ++_generation;
    }

    bool entityServerPresent() const { return _present; }
    uint32_t generation() const { return _generation; }

    // any thread: the serial of the newest answer kept so far. Every answer kept later (a fresh one) has a larger one.
    uint64_t answerSerial() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _answerSerial;
    }

    // counts, for tests and the log
    int askedCount() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return (int)_asked.size();
    }

    // a worker (WornIdWaits::park): room for `bytes` more kept aside by all wearers, taken now; false past
    // MAX_PARKED_BYTES_ALL (counted as turned away), and then nothing is taken. Each true is given back exactly once,
    // with the same bytes, whichever way the item stops being kept aside (giveBackParked). One compare-and-swap, no lock.
    bool reserveParked(int bytes) {
        qint64 current = _parkedBytesAll.load(std::memory_order_relaxed);
        do {
            if (current + bytes > MAX_PARKED_BYTES_ALL) {
                _turnedAway.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        } while (!_parkedBytesAll.compare_exchange_weak(current, current + bytes, std::memory_order_relaxed));
        return true;
    }
    void giveBackParked(int bytes) { _parkedBytesAll.fetch_sub(bytes, std::memory_order_relaxed); }
    qint64 parkedBytesAll() const { return _parkedBytesAll.load(std::memory_order_relaxed); }

    // a worker (WornIdWaits): its changes to what waits now, and the answers its frame looked up
    void addWaiting(int held, int toCheck, int keptAwake, int keptAsleep) {
        addIf(_held, held);
        addIf(_toCheck, toCheck);
        addIf(_keptAwake, keptAwake);
        addIf(_keptAsleep, keptAsleep);
    }
    void addLookups(int lookups) { addIf(_lookups, lookups); }
    // a worker (WornIdWaits::resolve): a held version was passed on or refused after `usecs` held: one relaxed add to
    // its bucket, and the longest kept (a compare-and-swap only when it is longer)
    void addHold(quint64 usecs) {
        const quint64 msecs = usecs / USECS_PER_MSEC;
        int bucket = 0;
        while (bucket < HOLD_BUCKETS - 1 && msecs >= HOLD_BUCKET_MSECS[bucket]) {
            ++bucket;
        }
        _holds[bucket].fetch_add(1, std::memory_order_relaxed);
        qint64 longest = _holdLongestMsecs.load(std::memory_order_relaxed);
        while ((qint64)msecs > longest &&
               !_holdLongestMsecs.compare_exchange_weak(longest, (qint64)msecs, std::memory_order_relaxed)) {
        }
    }

    // the main thread, each frame: true at most once each COUNTS_INTERVAL_USECS (the first call starts the interval),
    // and only when any count isn't zero; `counts` gets them, and the ones since the last line start again from zero
    bool countsDue(quint64 now, Counts& counts) {
        if (_countsAt == 0) {
            _countsAt = now;
            return false;
        }
        if (now - _countsAt < COUNTS_INTERVAL_USECS) {
            return false;
        }
        _countsAt = now;
        counts.held = _held.load(std::memory_order_relaxed);
        counts.toCheck = _toCheck.load(std::memory_order_relaxed);
        counts.keptAwake = _keptAwake.load(std::memory_order_relaxed);
        counts.keptAsleep = _keptAsleep.load(std::memory_order_relaxed);
        counts.keptBytes = _parkedBytesAll.load(std::memory_order_relaxed);
        counts.turnedAway = _turnedAway.exchange(0, std::memory_order_relaxed);
        counts.named = _namedCount.exchange(0, std::memory_order_relaxed);
        counts.found = _foundCount.exchange(0, std::memory_order_relaxed);
        counts.notFound = _notFoundCount.exchange(0, std::memory_order_relaxed);
        counts.lookups = _lookups.exchange(0, std::memory_order_relaxed);
        for (int bucket = 0; bucket < HOLD_BUCKETS; ++bucket) {
            counts.holds[bucket] = _holds[bucket].exchange(0, std::memory_order_relaxed);
        }
        counts.holdLongestMsecs = _holdLongestMsecs.exchange(0, std::memory_order_relaxed);
        return counts.any();
    }

private:
    static void addIf(std::atomic<qint64>& count, int change) {
        if (change != 0) {
            count.fetch_add(change, std::memory_order_relaxed);
        }
    }

    enum class Kept { NotInWorld, InWorld };
    struct KeptAnswer {
        Kept kept;
        quint64 at;       // when it came
        uint64_t serial;  // its place among all answers kept (answerSerial)
    };

    int askedBy(const QUuid& wearer) const {
        auto count = _askedPerWearer.find(wearer);
        return count == _askedPerWearer.end() ? 0 : count->second;
    }

    // answers of both kinds older than ANSWER_AGE_USECS are dropped; when any is, everyone wearing something checks it
    // again (an id with no answer now is asked) and every wearer looks at what it keeps aside (WornIdWaits' parked)
    void dropOldAnswers(quint64 now) {
        bool dropped = false;
        for (auto it = _answers.begin(); it != _answers.end();) {
            if (now - it->second.at > ANSWER_AGE_USECS) {
                it = _answers.erase(it);
                dropped = true;
            } else {
                ++it;
            }
        }
        if (dropped) {
            ++_generation;
        }
    }

    struct Asked {
        std::vector<QUuid> wearers;
        quint64 namedAt { 0 };   // 0: waiting for a place in the query
        bool gaveUp { false };   // named, no answer in time: out of the query until asked again
    };

    void queueForNaming(const QUuid& id, const QUuid& wearer) {
        auto waiting = _waiting.find(wearer);
        if (waiting == _waiting.end()) {
            _waiting[wearer].push_back(id);
            _turns.push_back(wearer);
        } else {
            waiting->second.push_back(id);
        }
    }

    void setAnswer(const QUuid& id, Kept kept, quint64 now) {
        auto existing = _answers.find(id);
        if (existing != _answers.end()) {
            // a kept answer changes only from "not found" to "found"
            if (existing->second.kept == Kept::NotInWorld && kept == Kept::InWorld) {
                existing->second = { kept, now, ++_answerSerial };
            }
            _named.erase(std::remove(_named.begin(), _named.end(), id), _named.end());
            return;
        }
        if (_answers.emplace(id, KeptAnswer { kept, now, ++_answerSerial }).second) {
            _answerOrder.push_back(id);
            // past MAX_ANSWERS the oldest is forgotten, without moving the generation: once the map is full every new
            // answer forgets one, and a move per answer would have every wearer check everything worn each time. A
            // worn entity kept aside under a forgotten "found" still wakes in time: every answer kept is newer than the
            // forgotten one, so one of them ages out within ANSWER_AGE_USECS + AGE_SWEEP_USECS and that sweep moves
            // the generation (its worst wait is the ordinary age-out's)
            while (_answers.size() > MAX_ANSWERS && !_answerOrder.empty()) {
                _answers.erase(_answerOrder.front());
                _answerOrder.pop_front();
            }
        }
        _named.erase(std::remove(_named.begin(), _named.end(), id), _named.end());
        // dropped answers leave stale ids in the order; keep it bounded
        if (_answerOrder.size() > 2 * MAX_ANSWERS) {
            std::deque<QUuid> order;
            for (const auto& answered : _answerOrder) {
                if (_answers.count(answered)) {
                    order.push_back(answered);
                }
            }
            _answerOrder.swap(order);
        }
    }

    mutable std::mutex _mutex;
    std::unordered_map<QUuid, KeptAnswer> _answers;
    std::deque<QUuid> _answerOrder;
    std::unordered_map<QUuid, Asked> _asked;
    std::unordered_map<QUuid, int> _askedPerWearer;
    std::unordered_map<QUuid, std::deque<QUuid>> _waiting;   // per wearer, the ids waiting for a place in the query
    std::deque<QUuid> _turns;                                // the wearers with ids waiting, in turn
    QVector<QUuid> _named;
    quint64 _lastJoinAt { 0 };   // when new ids last joined the query (namedIds)
    quint64 _lastSweep { 0 };    // when the answers were last looked through for old ones
    uint64_t _answerSerial { 0 };   // the serial of the newest answer kept (under _mutex)
    std::atomic<bool> _present { false };
    std::atomic<uint32_t> _generation { 0 };
    // what all wearers keep aside, in bytes (reserveParked, giveBackParked), and the rest of the counts line (Counts)
    std::atomic<qint64> _parkedBytesAll { 0 };
    std::atomic<qint64> _held { 0 };
    std::atomic<qint64> _toCheck { 0 };
    std::atomic<qint64> _keptAwake { 0 };
    std::atomic<qint64> _keptAsleep { 0 };
    std::atomic<qint64> _turnedAway { 0 };
    std::atomic<qint64> _namedCount { 0 };
    std::atomic<qint64> _foundCount { 0 };
    std::atomic<qint64> _notFoundCount { 0 };
    std::atomic<qint64> _lookups { 0 };
    std::atomic<qint64> _holds[HOLD_BUCKETS] {};
    std::atomic<qint64> _holdLongestMsecs { 0 };
    quint64 _countsAt { 0 };   // when the last counts line was due (countsDue: the main thread only)
};

// One wearer's worn entities that wait for an answer about their id, used on that wearer's worker only (the mixer's
// client data owns one). What it decides goes back through the caller's functions: pass(id, version, data, unparked)
// passes a version on (unparked: one kept aside until now, which the caller checks again first, as it checks a new
// version, and refuses if it fails), refuse(id, version) takes a worn entity away from everyone else (a world entity
// has its id), stored(id) gives the bytes the mixer passed on for an id (kept aside when a later "found" takes it away).
class WornIdWaits {
public:
    using Version = AvatarTraits::TraitVersion;
    enum class Step {
        Pass,    // passed on now
        Held,    // nobody else gets it until the answer about its id comes (resolve)
        InWorld  // a world entity has its id: not passed on (kept aside: parked)
    };

    // A worn entity refused because a world entity has its id is kept aside (parked), its newest version and bytes,
    // until a fresh "not found" for its id: one kept after it was parked, so never one that came before, never one
    // from before an entity server came or went (those are dropped then), and never just because an answer aged out.
    // Bounded per wearer: at most MAX_PARKED of them (the app wears at most 128, MAX_NUM_AVATAR_ENTITIES) and
    // MAX_PARKED_BYTES all together (each is at most AvatarTraits::MAXIMUM_TRAIT_SIZE, 32,767 bytes:
    // refusalForCarriedEntity); and for all wearers together, WornWorldIds::MAX_PARKED_BYTES_ALL. Past any of them, a
    // refused one is refused all the same and isn't kept aside: nobody else sees it until the wearer's app sends a new
    // version of it (the wearer changes it, wears it again or comes back into the world), and that version is judged
    // as any new one, as before anything was kept aside. The wearer's own app still shows it to the wearer. 16 modified
    // apps at their own bound fill the mixer's; until some of that is given back, nobody's refused item is kept aside,
    // and that is the worst it does. Whatever leaves (passed on, a newer version, a delete or another refusal, the
    // wearer leaving or killed) gives back exactly the bytes it took; an entity server coming or going keeps it all.
    static constexpr int MAX_PARKED = 128;
    static constexpr int MAX_PARKED_BYTES = 1024 * 1024;

    WornIdWaits(std::shared_ptr<WornWorldIds> ids, const QUuid& wearer) :
        _ids(std::move(ids)), _wearer(wearer), _generation(_ids->generation()) {}
    WornIdWaits(const WornIdWaits&) = delete;
    WornIdWaits& operator=(const WornIdWaits&) = delete;
    ~WornIdWaits() {
        // what this wearer still waited for is no longer asked on its behalf
        for (const auto& held : _held) {
            if (held.second.asked) {
                _ids->release(held.first, _wearer);
            }
        }
        for (const auto& check : _toCheck) {
            if (check.second.asking) {
                _ids->release(check.first, _wearer);
            }
        }
        for (const auto& parked : _parked) {
            if (parked.second.state == Parked::Asking) {
                _ids->release(parked.first, _wearer);
            }
            // what it kept aside goes with it: the mixer's count gets back what each took (park)
            _ids->giveBackParked(parked.second.data.size());
        }
        _held.clear();
        _toCheck.clear();
        _parked.clear();
        _parkedBytes = 0;
        _parkedAwake = 0;
        report();
    }

    // a worn entity's new version, its other checks passed, at `now` (when a first version is held, its hold starts)
    Step step(const QUuid& id, Version version, const QByteArray& data, quint64 now) {
        const Step result = stepOnly(id, version, data, now);
        report();
        return result;
    }

    // the id no longer waits or is kept aside here (deleted, or refused for another reason)
    void drop(const QUuid& id) {
        auto held = _held.find(id);
        if (held != _held.end()) {
            if (held->second.asked) {
                _ids->release(id, _wearer);
            }
            _held.erase(held);
        }
        dropCheck(id);
        unpark(id);
        report();
    }

    // cheap, each frame: whether resolve has anything to do
    bool hasWork() const {
        return !_held.empty() || !_toCheck.empty() || _parkedAwake > 0 || _ids->generation() != _generation;
    }

    // Each frame, on the wearer's worker. `worn`: the wearer's worn entities and their versions as
    // AssociatedTraitValues::getInstanceIDValuePairs lists them (a version > 0 is passed on). Held versions are passed
    // on or refused once their answer comes, or passed on when none comes in time (not taken as checked: asked again
    // later); an entity server coming or going has everything worn asked about again, and a passed-on id a world entity
    // turns out to have is taken away then. Whatever is refused because a world entity has its id is kept aside, and
    // passed on (unparked) once a fresh "not found" for its id comes. True when anything was passed on or refused.
    template <typename Pairs, typename Pass, typename Refuse, typename Stored>
    bool resolve(quint64 now, const Pairs& worn, Pass&& pass, Refuse&& refuse, Stored&& stored) {
        WornWorldIds& ids = *_ids;
        bool changed = false;
        int lookups = 0;   // answerFor calls, for the counts line
        const bool present = ids.entityServerPresent();
        const bool generationMoved = ids.generation() != _generation;

        if (generationMoved) {
            _generation = ids.generation();
            if (present) {
                for (const auto& pair : worn) {
                    if (pair.value > 0 && !_held.count(pair.id)) {
                        _toCheck.emplace(pair.id, Check());
                    }
                }
            }
        }

        for (auto it = _held.begin(); it != _held.end();) {
            const QUuid id = it->first;
            Held& held = it->second;
            Answer answer = Answer::NoAnswer;   // no entity server: passed on
            if (present) {
                if (!held.asked) {
                    // past the limits until now: still held, never passed on unasked
                    held.asked = ids.ask(id, _wearer);
                    if (!held.asked) {
                        ++it;
                        continue;
                    }
                }
                answer = ids.answerFor(id);
                ++lookups;
                if (answer == Answer::Asked || answer == Answer::Unknown) {
                    ++it;
                    continue;
                }
            }
            if (held.asked) {
                ids.release(id, _wearer);
            }
            const Version version = held.version;
            const QByteArray data = held.data;
            // how long it was held, passed on or refused (the counts line)
            ids.addHold(now > held.since ? now - held.since : 0);
            it = _held.erase(it);
            if (answer == Answer::InWorld) {
                refuse(id, version);
                park(id, version, data);
            } else {
                pass(id, version, data, false);
                if (answer != Answer::NotInWorld) {
                    _toCheck[id] = Check { now, false };
                }
            }
            changed = true;
        }

        for (auto it = _toCheck.begin(); it != _toCheck.end();) {
            const QUuid id = it->first;
            Check& check = it->second;
            Version passedVersion = 0;
            for (const auto& pair : worn) {
                if (pair.id == id) {
                    passedVersion = pair.value;
                    break;
                }
            }
            const Answer answer = present ? ids.answerFor(id) : Answer::Unknown;
            lookups += present;
            if (passedVersion <= 0 || answer == Answer::InWorld || answer == Answer::NotInWorld) {
                if (check.asking) {
                    ids.release(id, _wearer);
                }
                it = _toCheck.erase(it);
                if (passedVersion > 0 && answer == Answer::InWorld) {
                    // a world entity has its id: taken away now, not at its next version, and kept aside as it was
                    // passed on (its bytes read before it's taken away)
                    const QByteArray data = stored(id);
                    refuse(id, passedVersion);
                    park(id, passedVersion, data);
                    changed = true;
                }
                continue;
            }
            if (check.asking && answer == Answer::NoAnswer) {
                ids.release(id, _wearer);
                check.asking = false;
                check.askedAt = now;
            } else if (!check.asking && present && (check.askedAt == 0 || now - check.askedAt > WornWorldIds::ASK_AGAIN_USECS)) {
                check.asking = ids.ask(id, _wearer);
                if (check.asking) {
                    check.askedAt = now;
                }
            }
            ++it;
        }

        // what is kept aside: looked at when the answers moved on (an answer aged out, a "found" came unasked, an entity
        // server came or went) and while any of it is asked about
        if (generationMoved || _parkedAwake > 0) {
            for (auto it = _parked.begin(); it != _parked.end();) {
                const QUuid id = it->first;
                Parked& parked = it->second;
                if (!generationMoved &&
                    (parked.state == Parked::Asleep || (parked.state == Parked::Retry && now < parked.retryAt))) {
                    // nothing new for it: what wakes one asleep (an answer aging out, an entity server coming or
                    // going) moves the generation on
                    ++it;
                    continue;
                }
                if (!present) {
                    // nobody to ask: asked again when an entity server comes (the generation moves on then)
                    setState(id, parked, Parked::Asleep, 0);
                    ++it;
                    continue;
                }
                uint64_t serial = 0;
                const Answer answer = ids.answerFor(id, &serial);
                ++lookups;
                if (answer == Answer::NotInWorld && serial > parked.serial) {
                    // a fresh "not found": passed on, after the caller's checks of a new version
                    const Version version = parked.version;
                    const QByteArray data = parked.data;
                    setState(id, parked, Parked::Asleep, 0);
                    _parkedBytes -= data.size();
                    ids.giveBackParked(data.size());
                    it = _parked.erase(it);
                    pass(id, version, data, true);
                    changed = true;
                    continue;
                }
                if (answer == Answer::InWorld || answer == Answer::NotInWorld) {
                    // still a world entity's id (or a "not found" older than the parking, never taken): asked again
                    // once that answer ages out
                    setState(id, parked, Parked::Asleep, 0);
                } else if (parked.state == Parked::Asking && answer == Answer::NoAnswer) {
                    // no answer in time: still kept aside (never passed on without one), asked again later
                    setState(id, parked, Parked::Retry, now + WornWorldIds::ASK_AGAIN_USECS);
                } else if ((parked.state != Parked::Asking || answer == Answer::Unknown) &&
                           (parked.state != Parked::Retry || now >= parked.retryAt)) {
                    // no answer kept: asked (past the limits: tried again next frame)
                    if (ids.ask(id, _wearer)) {
                        setState(id, parked, Parked::Asking, 0, false);
                    } else {
                        setState(id, parked, Parked::Retry, now);
                    }
                }
                ++it;
            }
        }
        ids.addLookups(lookups);
        report();
        return changed;
    }

    // counts, for tests
    int heldCount() const { return (int)_held.size(); }
    int toCheckCount() const { return (int)_toCheck.size(); }
    int parkedCount() const { return (int)_parked.size(); }
    int parkedBytes() const { return _parkedBytes; }
    int notParkedCount() const { return _notParked; }

private:
    struct Held {
        Version version;
        QByteArray data;
        bool asked;   // false while the limits keep it from being asked: held, and asked again each frame
        quint64 since;   // when its first version was held (a newer one takes its place, not its time)
    };
    struct Check {
        quint64 askedAt { 0 };   // 0: not asked yet
        bool asking { false };
    };
    struct Parked {
        enum State {
            Asleep,   // its answer is kept ("found"), or nobody to ask: looked at when the generation moves on
            Asking,   // asked, waiting for the answer
            Retry     // asked again at retryAt (no answer in time, or past the limits)
        };
        Version version;
        QByteArray data;
        uint64_t serial;   // WornWorldIds::answerSerial when it was parked: only a later "not found" passes it on
        State state { Asleep };
        quint64 retryAt { 0 };
    };

    Step stepOnly(const QUuid& id, Version version, const QByteArray& data, quint64 now) {
        // the app's newest version takes the place of one kept aside, and is judged as any new version
        unpark(id);
        auto held = _held.find(id);
        if (held != _held.end()) {
            // a newer version while one waits takes its place
            if (version > held->second.version) {
                held->second.version = version;
                held->second.data = data;
            }
            return Step::Held;
        }
        switch (_ids->answerFor(id)) {
            case Answer::InWorld:
                // refused by the caller; no longer checked as a passed-on one, kept aside instead
                dropCheck(id);
                park(id, version, data);
                return Step::InWorld;
            case Answer::NotInWorld:
                return Step::Pass;
            default:
                break;
        }
        if (!_ids->entityServerPresent() || _toCheck.count(id)) {
            // no entity server to ask (when one comes, everything worn is asked about), or passed on already without an
            // answer and still asked about: later versions pass too, and it's taken away if the answer says so
            return Step::Pass;
        }
        const bool asked = _ids->ask(id, _wearer);
        _held.emplace(id, Held { version, data, asked, now });
        return Step::Held;
    }

    // keeps a refused worn entity aside, in place of one kept before under its id; not past the wearer's bounds, then
    // not past the mixer's (its bytes are taken from the mixer's count only when everything else lets it be kept)
    void park(const QUuid& id, Version version, const QByteArray& data) {
        unpark(id);
        if (data.isEmpty() || (int)_parked.size() >= MAX_PARKED || _parkedBytes + data.size() > MAX_PARKED_BYTES ||
            !_ids->reserveParked(data.size())) {
            ++_notParked;
            return;
        }
        _parked.emplace(id, Parked { version, data, _ids->answerSerial() });
        _parkedBytes += data.size();
    }

    // no longer kept aside (a newer version, a delete or another refusal, or kept again in its place): its ask ends,
    // and the wearer's and the mixer's counts get back its bytes
    void unpark(const QUuid& id) {
        auto parked = _parked.find(id);
        if (parked == _parked.end()) {
            return;
        }
        setState(id, parked->second, Parked::Asleep, 0);
        _parkedBytes -= parked->second.data.size();
        _ids->giveBackParked(parked->second.data.size());
        _parked.erase(parked);
    }

    // the mixer's counts line gets this wearer's changes since it last reported (one relaxed add for each that moved)
    void report() {
        const int held = (int)_held.size();
        const int toCheck = (int)_toCheck.size();
        const int awake = _parkedAwake;
        const int asleep = (int)_parked.size() - _parkedAwake;
        if (held != _reportedHeld || toCheck != _reportedToCheck || awake != _reportedAwake || asleep != _reportedAsleep) {
            _ids->addWaiting(held - _reportedHeld, toCheck - _reportedToCheck, awake - _reportedAwake,
                             asleep - _reportedAsleep);
            _reportedHeld = held;
            _reportedToCheck = toCheck;
            _reportedAwake = awake;
            _reportedAsleep = asleep;
        }
    }

    // `release`: an ask of this wearer's ends when it leaves Asking (false only when it has just been asked again)
    void setState(const QUuid& id, Parked& parked, Parked::State state, quint64 retryAt, bool release = true) {
        if (parked.state == Parked::Asking && state != Parked::Asking && release) {
            _ids->release(id, _wearer);
        }
        _parkedAwake += (state != Parked::Asleep) - (parked.state != Parked::Asleep);
        parked.state = state;
        parked.retryAt = retryAt;
    }

    void dropCheck(const QUuid& id) {
        auto check = _toCheck.find(id);
        if (check != _toCheck.end()) {
            if (check->second.asking) {
                _ids->release(id, _wearer);
            }
            _toCheck.erase(check);
        }
    }

    std::shared_ptr<WornWorldIds> _ids;
    QUuid _wearer;
    uint32_t _generation;
    // the newest held version of each worn entity waiting for an answer
    std::unordered_map<QUuid, Held> _held;
    // worn ids passed on without an answer (none came in time, or no entity server), or worn when an entity server came
    // or went: asked about until answered, and taken away if a world entity has the id
    std::unordered_map<QUuid, Check> _toCheck;
    // worn entities refused because a world entity has their id, kept aside (see MAX_PARKED)
    std::unordered_map<QUuid, Parked> _parked;
    int _parkedBytes { 0 };
    int _parkedAwake { 0 };   // how many of them aren't Asleep (resolve looks at them each frame then)
    int _notParked { 0 };     // refused past the bounds, not kept aside (for tests)
    // what the mixer's counts last got from this wearer (report)
    int _reportedHeld { 0 };
    int _reportedToCheck { 0 };
    int _reportedAwake { 0 };
    int _reportedAsleep { 0 };
};

// the mixer's counts line (WornWorldIds::countsDue): numbers and words only, never an id, a name or an address
inline QString countsLine(const WornWorldIds::Counts& counts) {
    return QString("Worn ids: held %1, to check %2, kept aside %3 awake %4 asleep, %5 bytes of %6 (all wearers); "
                   "last minute: %7 turned away at that bound, %8 named in the query, answers %9 found %10 not found, "
                   "%11 looked up; holds under 50 ms %12, under 100 %13, under 250 %14, under 500 %15, under 1000 %16, "
                   "longer %17, longest %18 ms")
        .arg(counts.held)
        .arg(counts.toCheck)
        .arg(counts.keptAwake)
        .arg(counts.keptAsleep)
        .arg(counts.keptBytes)
        .arg(WornWorldIds::MAX_PARKED_BYTES_ALL)
        .arg(counts.turnedAway)
        .arg(counts.named)
        .arg(counts.found)
        .arg(counts.notFound)
        .arg(counts.lookups)
        .arg(counts.holds[0])
        .arg(counts.holds[1])
        .arg(counts.holds[2])
        .arg(counts.holds[3])
        .arg(counts.holds[4])
        .arg(counts.holds[5])
        .arg(counts.holdLongestMsecs);
}

// The mixer's entity query: its zones query, naming `named` under `key`. The zones view never waits on the ids: ids
// leave the end until the query's JSON fits `maxBytes` (an id left out passes on no answer, as with a missing entity
// server; 16 ids always fit), and with none left the zones query goes as it is.
inline QJsonObject queryNaming(const QJsonObject& zonesQuery, const QVector<QUuid>& named, const QString& key,
                               int maxBytes) {
    QJsonArray ids;
    for (const auto& id : named) {
        ids.append(uuidStringWithoutCurlyBraces(id));
    }
    QJsonObject query = zonesQuery;
    while (!ids.isEmpty()) {
        query[key] = ids;
        if (QJsonDocument(query).toJson(QJsonDocument::Compact).size() <= maxBytes) {
            return query;
        }
        ids.removeLast();
    }
    return zonesQuery;
}

// An erase-format packet from the entity server (the caller takes it from the entity server's node only). An answer
// about named ids is taken here and goes no further; an ordinary erase (flags 0) is handed to `processErase`, the
// mixer's erase reader; anything else is dropped whole. An ordinary erase is never taken as an answer.
template <typename ProcessErase>
named_entity_ids::EraseKind takeEntityServerErase(const QByteArray& payload, WornWorldIds& ids, quint64 now,
                                                  ProcessErase&& processErase) {
    named_entity_ids::ReadErase read = named_entity_ids::readErase(payload);
    switch (read.kind) {
        case named_entity_ids::EraseKind::Erase:
            processErase();
            break;
        case named_entity_ids::EraseKind::Found:
            ids.answerFound(read.ids, now);
            break;
        case named_entity_ids::EraseKind::NotFound:
            ids.answerNotInWorld(read.ids, now);
            break;
        case named_entity_ids::EraseKind::Dropped:
            break;
    }
    return read.kind;
}

}

#endif // hifi_WornWorldIds_h
