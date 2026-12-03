//
//  WornParents.h
//  assignment-client/src/avatars
//
//  Created by servers on 2026-11-29.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Which parent a worn entity may have when the avatar mixer passes it on (security #378): its wearer, no parent, or
//  one of the wearer's own worn entities the mixer has passed on now (the rule is avatar_entity_rules::refusalFor, with
//  this wearer's passed entities as its lookup; a Material keeps its stricter rule). Never another wearer's, never a
//  world entity's id.
//
//  An app sends its worn entities in id order after any new mixer, so a child often comes before its parent, and the
//  mixer holds a first version until the entity server answers about its id (WornIdWaits). So a child whose parent may
//  still come waits here (its bytes kept, nothing passed on) and is let go when its parent is passed on; and when a
//  passed parent is taken away (refused, deleted, kept aside because a world entity has its id, or taken away itself as
//  a child), everything passed on under it is taken away too and waits for it again.
//
//  One per wearer, used on that wearer's worker only (the client data owns one); only the bytes waiting for all
//  wearers together, and the counts for the mixer's line, are shared (Shared).
//
//  Bounds: at most MAX_WAITING entries and MAX_WAITING_BYTES per wearer, Shared::MAX_BYTES for all wearers; when any is
//  full the arriving one is refused (never another dropped); one waiting longer than WAIT_USECS is refused (the oldest
//  is looked at, at most once a second). A refused one stays refused until the app's next version of it. No worn entity
//  passes deeper than MAX_DEPTH (one on the wearer = 1), and no more than MAX_UNDER_ONE pass under any one passed worn
//  entity, every level below it counted (#399: the shared rule judgeWornChange, WornChainDepth.h, the same for the
//  wearer's app and every app showing the wearer): a passed one that moves takes what is passed on under it along, so
//  it passes only when all of that fits. One that doesn't fit waits like any other, so it is refused after WAIT_USECS
//  unless room is made; children waiting on one parent are let go oldest first (the order they began to wait), so
//  past the limit the oldest are the ones kept. At most one line a minute per wearer names what went past the limits
//  (limitLineDue: the wearer's id, the last item's id, counts). Walks letting children go at most MAX_DEPTH deep and MAX_WAITING
//  steps (the rest go at the next tick); walks taking children away always finish (no depth bound: at most every entity
//  passed on; past that, every entity on an own item is taken away). Children taken away by a parent go back no sooner
//  than RETAKE_DELAY_USECS later, and within a re-send budget a second (the wearer's own worn-entity upload in the last
//  second, at least RESEND_FLOOR_BYTES).
//

#ifndef hifi_WornParents_h
#define hifi_WornParents_h

#include <algorithm>
#include <atomic>
#include <list>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QUuid>

#include <AvatarEntityRules.h>
#include <AvatarTraits.h>
#include <EntityTypes.h>
#include <NumericalConstants.h>
#include <SharedUtil.h>
#include <UUIDHasher.h>
#include <WornChainDepth.h>

namespace worn_parents {

using Version = AvatarTraits::TraitVersion;
using EntityType = EntityTypes::EntityType;

// the wearer's own avatar, as avatar_entity_rules reads it: AVATAR_SELF_ID, or the wearer's session id the app writes in
// its place
inline bool isTheWearer(const QUuid& id, const QUuid& wearer) {
    return id == AVATAR_SELF_ID || (!wearer.isNull() && id == wearer);
}

// a worn entity's type, read from its data's header (EntityTypes::extractEntityTypeAndID)
inline EntityType typeOf(const QByteArray& data) {
    EntityType type = EntityTypes::Unknown;
    QUuid id;
    EntityTypes::extractEntityTypeAndID(reinterpret_cast<const unsigned char*>(data.constData()), data.size(), type, id);
    return type;
}

// What all wearers share: the bytes waiting, and the counts for the mixer's line (at most once a minute while any of
// it happens; counts only, never an id). Any worker adds.
class Shared {
public:
    // its own pool, apart from what WornIdWaits keeps aside (WornWorldIds::MAX_PARKED_BYTES_ALL, also 16 MB): up to
    // 32 MB the two together. Full, the arriving entry is refused (an honest wearer's reconnect then shows a multi-part
    // item in parts until its app sends the rest again); never another wearer's dropped
    static constexpr qint64 MAX_BYTES = 16 * 1024 * 1024;
    static constexpr quint64 LINE_INTERVAL_USECS = 60 * USECS_PER_SECOND;

    // BudgetHeld: children held back by the re-send budget, each counted once however many ticks it holds them
    enum Count { Waited, Released, TakenByParent, RefusedFull, RefusedOld, BudgetHeld, NUM_COUNTS };

    bool reserve(int bytes) {
        qint64 now = _bytes.load();
        do {
            if (now + bytes > MAX_BYTES) {
                return false;
            }
        } while (!_bytes.compare_exchange_weak(now, now + bytes));
        return true;
    }
    void giveBack(int bytes) { _bytes -= bytes; }
    qint64 bytes() const { return _bytes.load(); }

    // #393: a version waiting because another wearer owns its id (WornIdContests, WornIdIndex.h) takes its bytes from
    // this pool too, and at most MAX_CONTESTED_BYTES of it for all wearers together, so contested versions can never
    // fill what parent waits use (performance's item 4)
    static constexpr qint64 MAX_CONTESTED_BYTES = 4 * 1024 * 1024;
    bool reserveContested(int bytes) {
        qint64 now = _contestedBytes.load();
        do {
            if (now + bytes > MAX_CONTESTED_BYTES) {
                return false;
            }
        } while (!_contestedBytes.compare_exchange_weak(now, now + bytes));
        if (!reserve(bytes)) {
            _contestedBytes -= bytes;
            return false;
        }
        return true;
    }
    void giveBackContested(int bytes) {
        _contestedBytes -= bytes;
        giveBack(bytes);
    }
    qint64 contestedBytes() const { return _contestedBytes.load(); }

    enum ContestCount { ContestWaited, ContestPassed, ContestRefusedOld, ContestRefusedFull, NUM_CONTEST_COUNTS };

    void addContest(ContestCount count, int n = 1) {
        if (n > 0) {
            _contestCounts[count] += n;
        }
    }

    // the worn ids' line to write now (at most once a minute while any of it happens; counts only, never an id)
    QString contestLineDue(quint64 now) {
        quint64 last = _lastContestLine.load();
        if (last != 0 && now - last < LINE_INTERVAL_USECS) {
            return QString();
        }
        qint64 taken[NUM_CONTEST_COUNTS];
        bool any = false;
        for (int i = 0; i < NUM_CONTEST_COUNTS; i++) {
            taken[i] = _contestCounts[i].load();
            any = any || taken[i] > 0;
        }
        if (!any || !_lastContestLine.compare_exchange_strong(last, now)) {
            return QString();
        }
        for (int i = 0; i < NUM_CONTEST_COUNTS; i++) {
            _contestCounts[i] -= taken[i];
        }
        return QString("Worn ids: %1 waited for an id another avatar wears, %2 passed after the wait, %3 refused (waited "
                       "too long), %4 refused (full), since the last line; %5 bytes waiting now")
            .arg(taken[ContestWaited]).arg(taken[ContestPassed]).arg(taken[ContestRefusedOld])
            .arg(taken[ContestRefusedFull]).arg(contestedBytes());
    }

    void add(Count count, int n = 1) {
        if (n > 0) {
            _counts[count] += n;
        }
    }

    // the line to write now, or empty when none is due or nothing happened since the last one
    QString lineDue(quint64 now) {
        quint64 last = _lastLine.load();
        if (last != 0 && now - last < LINE_INTERVAL_USECS) {
            return QString();
        }
        qint64 taken[NUM_COUNTS];
        bool any = false;
        for (int i = 0; i < NUM_COUNTS; i++) {
            taken[i] = _counts[i].load();
            any = any || taken[i] > 0;
        }
        if (!any || !_lastLine.compare_exchange_strong(last, now)) {
            return QString();
        }
        for (int i = 0; i < NUM_COUNTS; i++) {
            _counts[i] -= taken[i];
        }
        return QString("Worn parents: %1 waited for a parent, %2 let go, %3 taken away with a parent, %4 refused (full), "
                       "%5 refused (waited too long), %6 held back by the re-send budget, since the last line; %7 bytes "
                       "waiting now")
            .arg(taken[Waited]).arg(taken[Released]).arg(taken[TakenByParent]).arg(taken[RefusedFull])
            .arg(taken[RefusedOld]).arg(taken[BudgetHeld]).arg(bytes());
    }

private:
    std::atomic<qint64> _bytes { 0 };
    std::atomic<qint64> _counts[NUM_COUNTS] {};
    std::atomic<quint64> _lastLine { 0 };
    std::atomic<qint64> _contestedBytes { 0 };
    std::atomic<qint64> _contestCounts[NUM_CONTEST_COUNTS] {};
    std::atomic<quint64> _lastContestLine { 0 };
};

enum class Gate {
    Pass,    // its parent is acceptable now
    Wait,    // its parent may still be passed on (or its ancestry doesn't reach the wearer yet): it waits
    Refuse   // never with this parent (a Material on no parent or on a Material, a type change under a passed id)
};

// what admit (the caller's step after a child is let go) did with it
enum class Admitted { Passed, Held, Refused };

class WornParents {
public:
    static constexpr int MAX_WAITING = 256;                  // = avatar_mixer_checks::AVATAR_ENTITY_LIMITS.maxLive
    static constexpr int MAX_WAITING_BYTES = 1024 * 1024;
    static constexpr quint64 WAIT_USECS = 60 * USECS_PER_SECOND;
    static constexpr quint64 RETAKE_DELAY_USECS = USECS_PER_SECOND;
    static constexpr int RESEND_FLOOR_BYTES = 32 * 1024;
    static constexpr int MAX_DEPTH = MAX_WORN_CHAIN_DEPTH;          // the deepest a worn entity passes, one on the wearer = 1
    static constexpr int MAX_UNDER_ONE = MAX_WORN_ITEMS_UNDER_ONE;  // the most passed under one passed worn entity
    static constexpr quint64 TICK_USECS = USECS_PER_SECOND;
    static constexpr quint64 LIMIT_LINE_USECS = 60 * USECS_PER_SECOND;

    WornParents(std::shared_ptr<Shared> shared, const QUuid& wearer) : _shared(std::move(shared)), _wearer(wearer) {
        // the passed ones, as the shared rule reads them (looked up when asked, nothing copied)
        _accepted.parentOf = [this](const QUuid& id, QUuid& parentID) {
            auto found = _passed.find(id);
            if (found == _passed.end()) {
                return false;
            }
            parentID = found->second.parent;
            return true;
        };
        _accepted.under = [this](const QUuid& id, int& countUnder, int& levelsUnder) { under(id, countUnder, levelsUnder); };
    }
    WornParents(const WornParents&) = delete;
    WornParents& operator=(const WornParents&) = delete;
    ~WornParents() { _shared->giveBack(_waitingBytes); }

    // The rule, at both gates (a version's arrival, and wherever it is finally passed on). `type` and `parent` are the
    // version's own (refusalForCarriedEntity reads them).
    Gate judge(const QUuid& id, EntityType type, const QUuid& parent) const {
        auto passed = _passed.find(id);
        if (passed != _passed.end() && !avatar_entity_rules::typeChangeAllowed(passed->second.type, type)) {
            return Gate::Refuse;   // another type under a passed id (security's MUST 3), but a shape's type follows its shape
        }
        const auto lookup = [this](const QUuid& parentID) { return passedType(parentID); };
        const auto refusal = avatar_entity_rules::refusalFor(type, parent, _wearer, lookup);
        if (refusal == avatar_entity_rules::Refusal::None) {
            _heightLooks = 0;
            if (!isOwnPassed(parent)) {
                return Gate::Pass;
            }
            // on an own passed item. A version under the parent it is passed on under now moves nothing: what is under
            // it passed where it is, so it isn't looked at again (the shared rule's 'an unchanged parent always fits').
            // Else the shared rule (#399): within MAX_DEPTH, with what is passed on under this id (a move takes it
            // along), and no more than MAX_UNDER_ONE under any passed one above it; a cycle or a chain too deep is
            // TooDeep (security's MUST 2). One that doesn't fit waits, and the caller takes it away with everything
            // under it: each comes back on its own, judged where it lands
            if (passed != _passed.end() && passed->second.parent == parent) {
                return Gate::Pass;
            }
            const WornFit fit = judgeWornChange(_wearer, id, parent, _accepted, nullptr, MAX_DEPTH, MAX_UNDER_ONE);
            if (fit == WornFit::Fits) {
                return Gate::Pass;
            }
            notePastLimit(id, fit);
            return Gate::Wait;
        }
        if (refusal == avatar_entity_rules::Refusal::Type) {
            return Gate::Refuse;
        }
        // Parent or MaterialParent: a parent not passed on (yet) may still come; one that is passed, or none for a
        // Material, never will
        if (parent.isNull() || isOwnPassed(parent) || isTheWearer(parent, _wearer)) {
            return Gate::Refuse;
        }
        return Gate::Wait;
    }

    bool isOwnPassed(const QUuid& id) const { return !id.isNull() && _passed.count(id) > 0; }
    EntityType passedType(const QUuid& id) const {
        auto found = _passed.find(id);
        return found == _passed.end() ? EntityTypes::Unknown : found->second.type;
    }

    // A version was passed on (the caller judged it Pass and passed it on). Its children waiting are let go by the
    // caller's release(id, ...) after this.
    void passed(const QUuid& id, Version version, EntityType type, const QUuid& parent) {
        dropWaiting(id);
        auto found = _passed.find(id);
        if (found != _passed.end()) {
            if (found->second.parent != parent) {
                unlinkChild(_childrenOf, found->second.parent, id);
                linkChild(_childrenOf, parent, id);
            }
            found->second = Passed { version, type, parent };
            return;
        }
        _passed.emplace(id, Passed { version, type, parent });
        linkChild(_childrenOf, parent, id);
    }

    // It waits for its parent (the caller has taken any passed version of it away first, takenAway). False when the
    // wearer's or the mixer's bounds are full: refused, nothing kept. One that waits on a parent passed on now (or on
    // the wearer) waits for a limit (judge found it too deep or too many under one, or a loop): it is marked, and only
    // the once-a-second tick judges it again, never a new version of its parent (see release)
    bool wait(const QUuid& id, Version version, const QByteArray& data, const QUuid& parent, quint64 now,
              bool takenByParent) {
        dropWaiting(id);
        if ((int)_waiting.size() >= MAX_WAITING || _waitingBytes + data.size() > MAX_WAITING_BYTES ||
            !_shared->reserve(data.size())) {
            _shared->add(Shared::RefusedFull);
            return false;
        }
        _order.push_back(id);
        Waiting waiting { version, data, parent, now, takenByParent ? now + RETAKE_DELAY_USECS : 0, takenByParent,
                          std::prev(_order.end()), ++_waitSequence };
        waiting.pastLimit = !takenByParent && isPassedOrWearer(parent);
        _waiting.emplace(id, std::move(waiting));
        linkChild(_waitingOn, parent, id);
        _waitingBytes += data.size();
        _shared->add(takenByParent ? Shared::TakenByParent : Shared::Waited);
        if (_nextTick == 0) {
            _nextTick = now + TICK_USECS;
        }
        return true;
    }

    // A version passed the arrival gate and is held until the entity server answers about its id (WornIdWaits): its
    // type and parent are kept for the final gate, where it is passed on (at most one per listed id).
    void held(const QUuid& id, Version version, EntityType type, const QUuid& parent) {
        _held[id] = Held { version, type, parent };
    }
    // the kept type and parent of this held version, gone once read; false when none was kept for it
    bool takeHeld(const QUuid& id, Version version, EntityType& type, QUuid& parent) {
        auto found = _held.find(id);
        if (found == _held.end()) {
            return false;
        }
        const bool same = found->second.version == version;
        if (same) {
            type = found->second.type;
            parent = found->second.parent;
        }
        _held.erase(found);
        return same;
    }
    void dropHeld(const QUuid& id) { _held.erase(id); }

    // no longer waits (a newer version, a delete, or let go): its bytes given back
    void dropWaiting(const QUuid& id) {
        auto found = _waiting.find(id);
        if (found == _waiting.end()) {
            return;
        }
        unlinkChild(_waitingOn, found->second.parent, id);
        _order.erase(found->second.order);
        _waitingBytes -= found->second.data.size();
        _shared->giveBack(found->second.data.size());
        _waiting.erase(found);
    }

    // `id` was taken away from everyone else (refused, deleted, kept aside, or as a child): it leaves the passed ones,
    // and everything passed on under it is taken away too, each by takeAway(child, version) after stored(child) gave
    // its bytes, and waits for its parent again (or is refused when the bounds are full). The walk always finishes:
    // at most every passed entity; past that (it can't, as nothing passed is in a cycle), every passed entity on an own
    // item is taken away (security's MUST 1). Returns how many children were taken away.
    template <typename TakeAway, typename Stored>
    int takenAway(const QUuid& id, quint64 now, TakeAway&& takeAway, Stored&& stored) {
        auto found = _passed.find(id);
        if (found == _passed.end()) {
            return 0;
        }
        unlinkChild(_childrenOf, found->second.parent, id);
        _passed.erase(found);
        int taken = 0;
        std::vector<QUuid> stack { id };
        size_t steps = 0;
        const size_t maxSteps = _passed.size() + 1;
        while (!stack.empty()) {
            if (++steps > maxSteps) {
                takeAwayEveryOnOwnItems(now, takeAway, stored, taken);
                break;
            }
            const QUuid parent = stack.back();
            stack.pop_back();
            auto children = _childrenOf.find(parent);
            if (children == _childrenOf.end()) {
                continue;
            }
            const std::vector<QUuid> ids(children->second.begin(), children->second.end());
            _childrenOf.erase(children);
            for (const QUuid& child : ids) {
                auto passedChild = _passed.find(child);
                if (passedChild == _passed.end()) {
                    continue;
                }
                const Passed was = passedChild->second;
                _passed.erase(passedChild);
                const QByteArray data = stored(child);
                takeAway(child, was.version);
                wait(child, was.version, data, was.parent, now, true);
                taken++;
                stack.push_back(child);
            }
        }
        return taken;
    }

    // A wearer's delete: it no longer waits, and if passed, it is taken away as above.
    template <typename TakeAway, typename Stored>
    int deleted(const QUuid& id, quint64 now, TakeAway&& takeAway, Stored&& stored) {
        dropWaiting(id);
        dropHeld(id);
        return takenAway(id, now, std::forward<TakeAway>(takeAway), std::forward<Stored>(stored));
    }

    // Lets go of the children waiting on `parent`, now passed on: each due one (not within RETAKE_DELAY_USECS of being
    // taken away) is judged again and, if it passes and fits the re-send budget (only one taken away by a parent spends
    // it, and only when it passes: one that still waits sends nothing and spends nothing), given to
    // admit(id, version, data, type, parent), the caller's step: Passed (passed on now: its own children go next, at most
    // MAX_DEPTH deep), Held (the caller passes it on later, and calls release then) or Refused. One the rule refuses
    // goes to refuse(id, version). The children of one parent go oldest first (the order they began to wait), so when
    // only some fit under it (MAX_UNDER_ONE), the oldest pass. At most MAX_WAITING steps; the rest go at a later tick.
    // Children marked as waiting for a limit (pastLimit) are left to the tick: a new version of their parent, however
    // often it comes, never judges them again (performance's ask: a full parent with 256 waiting, sent 45 times a
    // second, would otherwise cost 45 x 256 judgments a second).
    template <typename Admit, typename Refuse>
    void release(const QUuid& parent, quint64 now, Admit&& admit, Refuse&& refuse) {
        releaseWalk(parent, now, admit, refuse, false);
    }

    // release's walk; `atTick` (the tick's walk) judges the marked children too
    template <typename Admit, typename Refuse>
    void releaseWalk(const QUuid& parent, quint64 now, Admit& admit, Refuse& refuse, bool atTick) {
        if (_waiting.empty() || !isPassedOrWearer(parent)) {
            return;
        }
        std::vector<std::pair<QUuid, int>> stack { { parent, 0 } };
        int steps = 0;
        while (!stack.empty() && steps < MAX_WAITING) {
            const QUuid on = stack.back().first;
            const int depth = stack.back().second;
            stack.pop_back();
            auto children = _waitingOn.find(on);
            if (children == _waitingOn.end()) {
                continue;
            }
            // oldest first; the marked ones are left out before any sort unless this is the tick's walk, and one alone
            // needs no sort
            std::vector<std::pair<quint64, QUuid>> oldestFirst;
            oldestFirst.reserve(children->second.size());
            for (const QUuid& child : children->second) {
                auto waiting = _waiting.find(child);
                if (waiting == _waiting.end() || (waiting->second.pastLimit && !atTick)) {
                    continue;
                }
                oldestFirst.push_back({ waiting->second.sequence, child });
            }
            if (oldestFirst.size() > 1) {
                std::sort(oldestFirst.begin(), oldestFirst.end());
            }
            for (const auto& entry : oldestFirst) {
                const QUuid& child = entry.second;
                if (++steps > MAX_WAITING) {
                    break;
                }
                auto waiting = _waiting.find(child);
                if (waiting == _waiting.end()) {
                    continue;
                }
                if (waiting->second.notBefore > now) {
                    continue;   // taken away by a parent less than RETAKE_DELAY_USECS ago: a later tick
                }
                const Version version = waiting->second.version;
                const QByteArray data = waiting->second.data;
                const EntityType type = typeOf(data);
                const Gate gate = judge(child, type, on);
                if (gate == Gate::Wait) {
                    // its parent is passed on (or the wearer), so it waits for a limit: left to the tick from now on.
                    // Nothing sent, so nothing of the budget spent
                    waiting->second.pastLimit = true;
                    continue;
                }
                if (gate == Gate::Pass && waiting->second.takenByParent && !takeBudget(data.size(), now)) {
                    // sent again only within the budget: a later tick (counted once a child, not once a look)
                    if (!waiting->second.budgetHeld) {
                        waiting->second.budgetHeld = true;
                        _shared->add(Shared::BudgetHeld);
                    }
                    continue;
                }
                dropWaiting(child);
                if (gate == Gate::Refuse) {
                    refuse(child, version);
                    continue;
                }
                _shared->add(Shared::Released);
                if (admit(child, version, data, type, on) == Admitted::Passed && depth + 1 < MAX_DEPTH) {
                    stack.push_back({ child, depth + 1 });
                }
            }
        }
    }

    // Once a TICK_USECS at most while anything waits (hasWork): the oldest that waited longer than WAIT_USECS are
    // refused (refuse(id, version)), and children due again (taken away by a parent a second ago, a deep chain, the
    // budget) are let go as release does.
    template <typename Admit, typename Refuse>
    void tick(quint64 now, Admit&& admit, Refuse&& refuse) {
        _nextTick = _waiting.empty() ? 0 : now + TICK_USECS;
        while (!_order.empty()) {
            auto oldest = _waiting.find(_order.front());
            if (oldest == _waiting.end() || now - oldest->second.since <= WAIT_USECS) {
                break;
            }
            const QUuid id = oldest->first;
            const Version version = oldest->second.version;
            dropWaiting(id);
            _shared->add(Shared::RefusedOld);
            refuse(id, version);
        }
        std::vector<QUuid> parents;
        for (const auto& on : _waitingOn) {
            if (isPassedOrWearer(on.first)) {
                parents.push_back(on.first);
            }
        }
        for (const QUuid& parent : parents) {
            releaseWalk(parent, now, admit, refuse, true);   // the tick judges the marked ones too
        }
        if (_waiting.empty()) {
            _nextTick = 0;
        }
    }

    bool hasWork(quint64 now) const { return _nextTick != 0 && now >= _nextTick; }

    // the wearer's own worn-entity upload, for the re-send budget
    void noteUpload(int bytes, quint64 now) {
        rollBudget(now);
        _uploadThisSecond += bytes;
    }

    // counts, for tests and the line
    int waitingCount() const { return (int)_waiting.size(); }
    int waitingBytes() const { return _waitingBytes; }
    int passedCount() const { return (int)_passed.size(); }
    int heightLooks() const { return _heightLooks; }   // entities the last judge looked at under passed ones (0: none)

    // #399: the wearer's line on changes past the limits, at most one a LIMIT_LINE_USECS, or empty when none is due or
    // nothing went past them since the last one. Ids (the wearer's, the last item's) and counts only
    QString limitLineDue(quint64 now) {
        if (_tooDeepSince == 0 && _tooManySince == 0) {
            return QString();
        }
        if (_lastLimitLine != 0 && now - _lastLimitLine < LIMIT_LINE_USECS) {
            return QString();
        }
        const QString line = QString("Worn parents: wearer %1: %2 judgments too deep (past %3), %4 judgments too many "
                                     "under one item (past %5) since the last line (one waiting is judged again each "
                                     "second), the last %6; they wait, and are refused after %7 s unless room is made")
            .arg(_wearer.toString()).arg(_tooDeepSince).arg(MAX_DEPTH).arg(_tooManySince).arg(MAX_UNDER_ONE)
            .arg(_lastPastLimit.toString()).arg(WAIT_USECS / USECS_PER_SECOND);
        _lastLimitLine = now;
        _tooDeepSince = 0;
        _tooManySince = 0;
        ++_limitLines;
        return line;
    }
    int limitLines() const { return _limitLines; }    // lines limitLineDue gave, for tests
    bool isWaiting(const QUuid& id) const { return _waiting.count(id) > 0; }
    Shared& shared() { return *_shared; }

private:
    struct Passed {
        Version version;
        EntityType type;
        QUuid parent;
    };
    struct Held {
        Version version;
        EntityType type;
        QUuid parent;
    };
    struct Waiting {
        Version version;
        QByteArray data;
        QUuid parent;
        quint64 since;
        quint64 notBefore;
        bool takenByParent;
        std::list<QUuid>::iterator order;
        quint64 sequence;            // when it began to wait, in this wearer's order (release lets go oldest first)
        bool budgetHeld { false };   // held back by the re-send budget at least once (counted once)
        // waits for a limit, on a parent passed on now: judged again only at the tick. Set when it begins to wait on
        // such a parent, or when release judges it Wait; it goes only with the entry (it passes or is refused at a
        // tick, the wearer sends a new version or deletes it, it is refused after WAIT_USECS, the wearer leaves). Its
        // parent taken away and passed on again doesn't clear it either: it comes at the next tick, up to a second after
        // its parent, so a parent sent away and back on every version can't have its waiting children judged each time
        bool pastLimit { false };
    };
    using Links = std::unordered_map<QUuid, std::unordered_set<QUuid>>;

    static void linkChild(Links& links, const QUuid& parent, const QUuid& child) {
        if (!parent.isNull()) {
            links[parent].insert(child);
        }
    }
    static void unlinkChild(Links& links, const QUuid& parent, const QUuid& child) {
        auto found = links.find(parent);
        if (found != links.end()) {
            found->second.erase(child);
            if (found->second.empty()) {
                links.erase(found);
            }
        }
    }

    bool isPassedOrWearer(const QUuid& id) const {
        return isOwnPassed(id) || isTheWearer(id, _wearer);
    }

    // the shared rule's 'under' (AcceptedWornItems): how many passed entities are under `id`, every level counted, and
    // how many levels below it the deepest sits. Only reads, level by level down the passed children (_childrenOf,
    // kept as each passes, moves or is taken away, so never stale). Everything passed kept to the limits, so this is at
    // most MAX_UNDER_ONE entities; it stops anyway once past MAX_UNDER_ONE counted or MAX_DEPTH levels, which already
    // decides the rule's answer
    void under(const QUuid& id, int& countUnder, int& levelsUnder) const {
        countUnder = 0;
        levelsUnder = 0;
        std::vector<QUuid> level { id };
        std::vector<QUuid> next;
        while (!level.empty() && countUnder <= MAX_UNDER_ONE && levelsUnder <= MAX_DEPTH) {
            next.clear();
            for (const QUuid& on : level) {
                ++_heightLooks;
                auto children = _childrenOf.find(on);
                if (children != _childrenOf.end()) {
                    next.insert(next.end(), children->second.begin(), children->second.end());
                }
            }
            if (!next.empty()) {
                ++levelsUnder;
                countUnder += (int)next.size();
            }
            level.swap(next);
        }
    }

    // a change the shared rule found past a limit, for the wearer's line (judge is const: the counts are mutable)
    void notePastLimit(const QUuid& id, WornFit fit) const {
        if (fit == WornFit::TooDeep) {
            ++_tooDeepSince;
        } else if (fit == WornFit::TooMany) {
            ++_tooManySince;
        } else {
            return;
        }
        _lastPastLimit = id;
    }

    template <typename TakeAway, typename Stored>
    void takeAwayEveryOnOwnItems(quint64 now, TakeAway& takeAway, Stored& stored, int& taken) {
        std::vector<QUuid> onOwn;
        for (const auto& passed : _passed) {
            if (!passed.second.parent.isNull() && !isTheWearer(passed.second.parent, _wearer)) {
                onOwn.push_back(passed.first);
            }
        }
        for (const QUuid& child : onOwn) {
            auto found = _passed.find(child);
            const Passed was = found->second;
            unlinkChild(_childrenOf, was.parent, child);
            _passed.erase(found);
            const QByteArray data = stored(child);
            takeAway(child, was.version);
            wait(child, was.version, data, was.parent, now, true);
            taken++;
        }
    }

    void rollBudget(quint64 now) {
        if (_budgetSecond == 0 || now - _budgetSecond >= USECS_PER_SECOND) {
            const bool nextSecond = _budgetSecond != 0 && now - _budgetSecond < 2 * USECS_PER_SECOND;
            _budget = std::max(nextSecond ? _uploadThisSecond : 0, RESEND_FLOOR_BYTES);
            _uploadThisSecond = 0;
            _budgetSecond = now;
        }
    }
    bool takeBudget(int bytes, quint64 now) {
        rollBudget(now);
        if (bytes > _budget) {
            return false;
        }
        _budget -= bytes;
        return true;
    }

    std::shared_ptr<Shared> _shared;
    QUuid _wearer;
    std::unordered_map<QUuid, Passed> _passed;     // passed on now
    Links _childrenOf;                              // parent -> its passed children
    AcceptedWornItems _accepted;                    // the shared rule's lookups over _passed and _childrenOf
    mutable int _heightLooks { 0 };
    mutable int _tooDeepSince { 0 };                // changes judged past MAX_DEPTH since the last limit line
    mutable int _tooManySince { 0 };                // changes judged past MAX_UNDER_ONE since the last limit line
    mutable QUuid _lastPastLimit;                   // the last item judged past a limit
    quint64 _lastLimitLine { 0 };
    int _limitLines { 0 };
    quint64 _waitSequence { 0 };
    std::unordered_map<QUuid, Waiting> _waiting;   // waiting for their parent
    Links _waitingOn;                               // parent -> its waiting children
    std::list<QUuid> _order;                        // the waiting ones, oldest first
    // held versions' type and parent, for the final gate: one entry per id at most, so no more than the ids the mixer
    // lists for this wearer (AVATAR_ENTITY_LIMITS.maxAll, 1,024). Each goes with its hold: WornIdWaits lets a held
    // version go only through its pass or refuse callback (takeHeld, refuseWornEntity's dropHeld), and every drop of the
    // mixer's own (a newer version, a delete, another refusal, the arrival gate's wait) drops it here too; a stale one
    // would be dropped by the id's next version (takeHeld matches the version)
    std::unordered_map<QUuid, Held> _held;
    int _waitingBytes { 0 };
    quint64 _nextTick { 0 };
    quint64 _budgetSecond { 0 };
    int _budget { RESEND_FLOOR_BYTES };
    int _uploadThisSecond { 0 };
};

}

#endif // hifi_WornParents_h
