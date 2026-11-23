//
//  BuildAhead.cpp
//  libraries/gpu/src/gpu
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See BuildAhead.h.
//
#include "BuildAhead.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "Batch.h"
#include "GPULogging.h"
#include "Shader.h"

using namespace gpu;
using namespace gpu::buildahead;

static_assert(CHANNELS == Batch::BUILD_AHEAD_CHANNELS, "a pair carries a stride for each channel of the command");

bool Pair::sameAs(const Pair& other) const {
    return pipeline == other.pipeline && format == other.format && shapeKeyBits == other.shapeKeyBits
        && byShapeKey == other.byShapeKey && primitive == other.primitive && target == other.target
        && memcmp(strides, other.strides, sizeof(strides)) == 0;
}

// ---- the budget ----

void Budget::frameBegan(bool presented, int64_t nowNs) {
    if (!_started) {
        _started = true;
        _lastRefillNs = nowNs;
    }
    if (nowNs > _lastRefillNs) {
        // one token back for every whole REFILL_NS gone by; a full bucket banks nothing
        const int64_t steps = (nowNs - _lastRefillNs) / REFILL_NS;
        if (steps > 0) {
            _lastRefillNs += steps * REFILL_NS;
            _tokens = (uint32_t)std::min<int64_t>((int64_t)BUCKET, (int64_t)_tokens + steps);
        }
    }
    _presented = presented;
    _builtThisFrame = 0;
    _spentMsThisFrame = 0.0;
    _tokensShown.store(_tokens, std::memory_order_relaxed);
}

bool Budget::mayBuild() const {
    if (_presented) {
        return _builtThisFrame == 0 && _tokens > 0;
    }
    return _spentMsThisFrame < LOADING_MS_A_FRAME;
}

void Budget::built(double ms) {
    ++_builtThisFrame;
    _spentMsThisFrame += ms;
    if (_presented && _tokens > 0) {
        --_tokens;
        _tokensShown.store(_tokens, std::memory_order_relaxed);
    }
}

// ---- the list ----

namespace {

// the shader FILE names of a pair's program, for the one line a visit; never an address, a world or an entity
std::string shaderNames(const Pair& pair) {
    if (pair.byShapeKey || !pair.pipeline) {
        return "a model part's pair (by its shape key)";
    }
    const ShaderPointer& program = pair.pipeline->getProgram();
    if (!program) {
        return "a pipeline with no program";
    }
    const auto& shaders = program->getShaders();
    return (shaders.size() > 0 && shaders[0] ? shaders[0]->getSource().name : std::string("?")) + " + "
        + (shaders.size() > 1 && shaders[1] ? shaders[1]->getSource().name : std::string("?"));
}

}

Pair* List::knownLocked(const Pair& pair, bool& open) {
    open = true;
    for (Pair& known : _waiting) {
        if (known.sameAs(pair)) {
            return &known;
        }
    }
    for (HandedEntry& entry : _handed) {
        if (entry.pair.sameAs(pair)) {
            return &entry.pair;
        }
    }
    open = false;
    for (Pair& known : _done) {
        if (known.sameAs(pair)) {
            return &known;
        }
    }
    return nullptr;
}

List::List() {
    _handed.reserve(HANDED_ROOM);
    _done.reserve(DONE_ROOM);
}

std::vector<List::HandedEntry>::iterator List::handedLocked(uint64_t ticket) {
    if (ticket == 0) {
        return _handed.end();
    }
    return std::find_if(_handed.begin(), _handed.end(), [ticket](const HandedEntry& entry) { return entry.ticket == ticket; });
}

List::Asked List::ask(const Pair& pair) {
    if (!hasRoom()) {
        // the ceiling of this visit, or closed: no lock (one atomic read above, one count here)
        _noRoom.fetch_add(1, std::memory_order_relaxed);
        if (!_saidNoRoom.exchange(true)) {
            qCDebug(gpulogging).nospace() << "Pipeline build-ahead: no room for more pairs in this world visit ("
                << MAX_PAIRS_A_VISIT << " taken); later ones are built at their first draw. The first one refused: "
                << shaderNames(pair).c_str();
        }
        return Asked::NoRoom;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    if (_closed.load(std::memory_order_relaxed) || _stopped.load(std::memory_order_relaxed) || _added >= MAX_PAIRS_A_VISIT) {
        // (another thread took the last place, or the list was closed or stopped, between the read above and the lock)
        _noRoom.fetch_add(1, std::memory_order_relaxed);
        return Asked::NoRoom;
    }
    ++_counts.asks;
    bool open = false;
    if (Pair* const known = knownLocked(pair, open)) {
        if (open && pair.keptOverVisits) {
            // the mark goes onto the pair the list holds, and the pair was asked again: it may be carried once more
            known->keptOverVisits = true;
            known->carried = false;
        }
        ++_counts.equal;
        return Asked::Equal;
    }
    _waiting.push_back(pair);
    _waiting.back().carried = false;   // the list's own word, never the asker's
    ++_added;
    if (_added >= MAX_PAIRS_A_VISIT) {
        _room.store(false, std::memory_order_relaxed);
    }
    _open.fetch_add(1, std::memory_order_relaxed);
    return Asked::Added;
}

size_t List::take(size_t max, uint64_t drainFrame, int64_t nowNs, std::vector<Handed>& out) {
    std::lock_guard<std::mutex> lock(_mutex);
    _tookThisVisit = true;   // a drain frame ran in this visit: the next world change spends a carry (letGo)
    // handed pairs with no answer go back to the front, in the order they were handed
    if (!_handed.empty()) {
        const int64_t limitNs = NO_ANSWER_NS;
        const uint64_t lastRan = _lastDrainFrameRan;
        const auto noAnswer = [lastRan, nowNs, limitNs](const HandedEntry& entry) {
            return entry.drainFrame < lastRan || nowNs - entry.handedNs >= limitNs;
        };
        if (std::any_of(_handed.begin(), _handed.end(), noAnswer)) {
            std::vector<Pair> goingBack;
            std::vector<HandedEntry> staying;
            staying.reserve(std::max(HANDED_ROOM, _handed.size()));
            for (HandedEntry& entry : _handed) {
                if (noAnswer(entry)) {
                    goingBack.push_back(std::move(entry.pair));
                } else {
                    staying.push_back(std::move(entry));
                }
            }
            _handed.swap(staying);   // (staying now holds moved-from entries: no object is let go by its end)
            _counts.handedAgain += goingBack.size();
            _waiting.insert(_waiting.begin(), std::make_move_iterator(goingBack.begin()), std::make_move_iterator(goingBack.end()));
        }
    }
    size_t handed = 0;
    while (handed < max && !_waiting.empty()) {
        HandedEntry entry;
        entry.ticket = _nextTicket++;
        entry.drainFrame = drainFrame;
        entry.handedNs = nowNs;
        entry.pair = std::move(_waiting.front());
        _waiting.pop_front();
        Handed one;
        one.ticket = entry.ticket;
        one.pair = entry.pair;   // a copy: the list keeps holding the pair's objects while it is handed
        out.push_back(std::move(one));
        _handed.push_back(std::move(entry));
        ++handed;
    }
    return handed;
}

bool List::setDrainOwner(const void* owner) {
    if (!owner) {
        return false;
    }
    const void* none = nullptr;
    // the first owner stays: `none` reads the owner there is when the exchange does not happen
    return _drainOwner.compare_exchange_strong(none, owner) || none == owner;
}

void List::noteHeldForARide() {
    _heldForARide.fetch_add(1, std::memory_order_relaxed);
}

void List::answer(uint64_t ticket, Result result) {
    std::lock_guard<std::mutex> lock(_mutex);
    const auto found = handedLocked(ticket);
    if (found == _handed.end()) {
        ++_counts.unknownTickets;   // a late answer, or none of ours: nothing changes
        return;
    }
    _lastDrainFrameRan = std::max(_lastDrainFrameRan, found->drainFrame);
    if (result == Result::HeldForBudget || result == Result::HeldNoFrame) {
        ++(result == Result::HeldForBudget ? _counts.heldForBudget : _counts.heldNoFrame);
        _waiting.push_front(std::move(found->pair));
    } else {
        switch (result) {
            case Result::Built: ++_counts.built; break;
            case Result::Found: ++_counts.found; break;
            default: ++_counts.refused; break;
        }
        _done.push_back(std::move(found->pair));   // done, and still held (BuildAhead.h: until newVisit or close)
        _open.fetch_sub(1, std::memory_order_relaxed);
    }
    _handed.erase(found);   // (a moved-from entry: nothing is let go here)
}

void List::refuse(uint64_t ticket) {
    std::lock_guard<std::mutex> lock(_mutex);
    const auto found = handedLocked(ticket);
    if (found == _handed.end()) {
        ++_counts.unknownTickets;   // refused or answered already, handed again since, or none of ours: nothing changes
        return;
    }
    // (not a word about _lastDrainFrameRan: the drain refusing says nothing about what the backend ran)
    ++_counts.refusedByTheDrain;
    _done.push_back(std::move(found->pair));   // done as refused, still held and still known: never handed again
    _open.fetch_sub(1, std::memory_order_relaxed);
    _handed.erase(found);
}

void List::letGo(bool closing) {
    std::deque<Pair> waiting;
    std::vector<HandedEntry> handed;
    std::vector<Pair> done;
    std::vector<Pair> kept;   // marked pairs, not done, carried into the next visit (BuildAhead.h, the top)
    uint32_t pastTheCap = 0;
    uint32_t afterACarry = 0;
    if (!closing) {
        // the next visit's tables get their room here, outside the lock (a closed list needs none)
        handed.reserve(HANDED_ROOM);
        done.reserve(DONE_ROOM);
        kept.reserve(MAX_KEPT_OVER_A_VISIT);
    }
    if (closing) {
        _room.store(false, std::memory_order_relaxed);
        _saidNoRoom.store(true, std::memory_order_relaxed);   // a closed list says no line
    }
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!closing && !_closed.load(std::memory_order_relaxed) && !_stopped.load(std::memory_order_relaxed)) {
            // the handed ones first (they were asked first), then the waiting ones, in their order; a pair that
            // was carried before, and every done pair, is let go with the rest. If no drain frame ran since the
            // last world change (take() was never called in this visit), the change spends no carry: a marked
            // pair goes over as it came, carried before or not (BuildAhead.h, the top); the cap holds either way
            const bool spends = _tookThisVisit;
            const auto keep = [&kept, &pastTheCap, &afterACarry, spends](Pair& pair) {
                if (!pair.keptOverVisits) {
                    return;
                }
                if (pair.carried && spends) {
                    ++afterACarry;
                } else if (kept.size() < MAX_KEPT_OVER_A_VISIT) {
                    kept.push_back(std::move(pair));   // (room reserved above: no allocation here)
                    if (spends) {
                        kept.back().carried = true;
                    }
                } else {
                    ++pastTheCap;
                }
            };
            for (HandedEntry& entry : _handed) {
                keep(entry.pair);
            }
            for (Pair& pair : _waiting) {
                keep(pair);
            }
        }
        _tookThisVisit = false;
        waiting.swap(_waiting);
        handed.swap(_handed);
        done.swap(_done);
        // (the new waiting table grows here, under the lock: at most 24 small moves, once a world change, on the
        // main thread; no pipeline, program or format is let go by it)
        for (Pair& pair : kept) {
            _waiting.push_back(std::move(pair));
        }
        _added = (uint32_t)kept.size();
        _open.store((uint32_t)kept.size(), std::memory_order_relaxed);
        _counts.carriedOver = (uint32_t)kept.size();
        _counts.carriedOverEver += kept.size();
        _counts.pastTheKeptCap += pastTheCap;
        _counts.letGoAfterACarry += afterACarry;
        if (closing) {
            _seen.store(0, std::memory_order_relaxed);   // a new visit keeps the kinds seen (BuildAhead.h, Seen)
        }
        if (closing) {
            _closed.store(true, std::memory_order_relaxed);
        } else if (!_closed.load(std::memory_order_relaxed)) {
            ++_counts.visits;
            _visit.fetch_add(1, std::memory_order_relaxed);
            if (!_stopped.load(std::memory_order_relaxed)) {   // a stopped list never has room again
                _saidNoRoom.store(false, std::memory_order_relaxed);
                _room.store(true, std::memory_order_relaxed);
            }
        }
    }
    if (pastTheCap != 0) {
        // one line for this world change, a count only: never a name, an address, a world or an entity
        qCDebug(gpulogging).nospace() << "Pipeline build-ahead: " << pastTheCap << " pair(s) marked to be kept over a "
            << "world change were let go: " << MAX_KEPT_OVER_A_VISIT << " were carried over already; they are built "
            << "at their first draw.";
    }
    if (afterACarry != 0) {
        // one line for this world change too, a count only
        qCDebug(gpulogging).nospace() << "Pipeline build-ahead: " << afterACarry << " pair(s) carried over one world "
            << "change already and still not built were let go at this one; they are built at their first draw.";
    }
    // the three tables end here, outside the lock: every Pipeline, program and format the list held is let go now
    // (the carried pairs were moved out of them: theirs live on in the new visit's waiting table)
}

void List::stopHanding() {
    _stopped.store(true, std::memory_order_relaxed);
    _saidNoRoom.store(true, std::memory_order_relaxed);   // a stopped list says no line
    _room.store(false, std::memory_order_relaxed);
}

void List::newVisit() {
    letGo(false);
}

void List::close() {
    letGo(true);
}

Counts List::counts() const {
    std::lock_guard<std::mutex> lock(_mutex);
    Counts counts = _counts;
    counts.added = _added;
    counts.waiting = (uint32_t)_waiting.size();
    counts.handed = (uint32_t)_handed.size();
    counts.done = (uint32_t)_done.size();
    counts.noRoom = _noRoom.load(std::memory_order_relaxed);
    counts.heldForARide = _heldForARide.load(std::memory_order_relaxed);
    counts.twinsAsked = _twinsAsked.load(std::memory_order_relaxed);
    counts.tokens = _budget.tokens();
    counts.rideInView = rideInView();
    counts.presented = presented();
    counts.drainSeen = _drainSeen.load(std::memory_order_relaxed);
    counts.stopped = stopped();
    counts.drainOwner = hasDrainOwner();
    return counts;
}

std::string gpu::buildahead::text(const Counts& c) {
    const auto n = [](uint64_t value) { return std::to_string(value); };
    return "asked " + n(c.asks) + " (equal " + n(c.equal) + ", no room " + n(c.noRoom) + "), in this visit added "
        + n(c.added) + ": waiting " + n(c.waiting) + ", handed " + n(c.handed) + ", done " + n(c.done)
        + "; answers: built " + n(c.built) + ", found kept " + n(c.found) + ", refused " + n(c.refused)
        + ", refused by the drain " + n(c.refusedByTheDrain) + ", held for the budget " + n(c.heldForBudget)
        + ", held with no frame recorded " + n(c.heldNoFrame) + ", for no ticket of the list " + n(c.unknownTickets)
        + "; handed again after no answer " + n(c.handedAgain) + ", drain frames held for a ride " + n(c.heldForARide)
        + ", visits " + n(c.visits) + " (pairs carried over unbuilt: into this visit " + n(c.carriedOver)
        + ", since the start " + n(c.carriedOverEver) + ", let go past the cap of " + n(MAX_KEPT_OVER_A_VISIT) + ": "
        + n(c.pastTheKeptCap) + ", let go after one carry " + n(c.letGoAfterACarry)
        + "; own content's translucent twins asked " + n(c.twinsAsked) + "), tokens " + n(c.tokens) + ", a ride in view " + (c.rideInView ? "yes" : "no")
        + ", the world presented " + (c.presented ? "yes" : "no") + ", the main view's drain job named "
        + (c.drainOwner ? "yes" : "NO") + " and ran "
        + (c.drainSeen ? "yes" : "NO") + (c.stopped ? ", STOPPED (the device was lost)" : "");
}

Drain gpu::buildahead::drainStep(const List& list, size_t& max) {
    max = 0;
    if (list.stopped()) {
        return Drain::Nothing;
    }
    const bool presented = list.presented();
    if (presented && list.rideInView()) {
        return list.anythingOpen() ? Drain::HeldForARide : Drain::Nothing;
    }
    if (!list.anythingOpen()) {
        return Drain::Nothing;
    }
    max = presented ? (list.tokens() > 0 ? TAKE_WHEN_PRESENTED : 0) : TAKE_WHILE_LOADING;
    return Drain::Take;
}

// ---- the hold ----

bool ArrivalHold::ready(const List& list, bool gateCeilingPassed, int64_t nowNs) {
    if (_ended) {
        return true;
    }
    if (!_began) {
        if (!list.anythingOpen() || list.stopped() || !list.drainSeen() || gateCeilingPassed) {
            return true;   // nothing to wait for, or nothing that would ever end the wait: no hold begins
        }
        const Counts counts = list.counts();
        _began = true;
        _beganNs = nowNs;
        _target = counts.done + counts.waiting + counts.handed;   // every pair added in this visit so far
        _addedAtBegin = counts.added;
        _builtAtBegin = counts.built;
        _summary = Summary();
        _summary.held = true;
        return false;
    }
    const Counts counts = list.counts();
    const uint32_t left = counts.done < _target ? _target - counts.done : 0;
    const bool ceiling = gateCeilingPassed || nowNs - _beganNs >= OWN_CEILING_NS || list.stopped();
    if (left != 0 && !ceiling) {
        return false;
    }
    _ended = true;
    _summary.atCeiling = left != 0;
    _summary.ms = (double)(nowNs - _beganNs) / 1000000.0;
    _summary.built = counts.built >= _builtAtBegin ? counts.built - _builtAtBegin : 0;
    _summary.left = left;
    _summary.askedAfter = counts.added >= _addedAtBegin ? counts.added - _addedAtBegin : 0;
    return true;
}

// ---- the process's one list ----

namespace {
std::atomic<List*> theList { nullptr };
}

List* gpu::buildahead::list() {
    return theList.load(std::memory_order_acquire);
}

List* gpu::buildahead::start() {
    List* now = theList.load(std::memory_order_acquire);
    if (!now) {
        now = new List();   // never deleted (BuildAhead.h, "The end"): closed by end()
        theList.store(now, std::memory_order_release);
    }
    return now;
}

void gpu::buildahead::end() {
    if (List* now = theList.load(std::memory_order_acquire)) {
        now->close();
    }
}
