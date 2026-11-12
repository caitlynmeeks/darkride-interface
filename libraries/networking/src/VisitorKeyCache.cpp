//
//  VisitorKeyCache.cpp
//  libraries/networking/src
//
//  Created by servers on 2026-11-12.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VisitorKeyCache.h"

#include <algorithm>

#include <QtCore/QPair>
#include <QtCore/QVector>

static const quint64 USECS_PER_SECOND_ = 1000ULL * 1000ULL;

// time since a stamp, zero if the clock has gone back past it (a key then counts as fresh, never as run out)
static quint64 usecsSince(quint64 now, quint64 then) {
    return now > then ? now - then : 0;
}

VisitorKeyCache::Times VisitorKeyCache::defaultTimes() {
    return {
        24ULL * 60 * 60 * USECS_PER_SECOND_,    // lifetime
        2ULL * 60 * USECS_PER_SECOND_,          // refused
        10ULL * 60 * USECS_PER_SECOND_,         // recheck
        60ULL * USECS_PER_SECOND_,              // confirm
        4096,                                   // the refusal table
        20                                      // asks a recheck
    };
}

QByteArray VisitorKeyCache::keyFor(const QString& lowerName, quint64 now, bool* isOptimistic, bool* pastLifetime) const {
    const Entry entry = _keys.value(lowerName);
    const bool past = !entry.key.isEmpty() && usecsSince(now, entry.lastGoodAnswerUsecs) > _times.lifetimeUsecs;
    if (pastLifetime) {
        *pastLifetime = past;
    }
    if (isOptimistic) {
        *isOptimistic = past ? false : entry.isOptimistic;
    }
    return past ? QByteArray() : entry.key;
}

bool VisitorKeyCache::isRefused(const QString& lowerName, quint64 now) const {
    auto it = _refused.constFind(lowerName);
    return it != _refused.constEnd() && usecsSince(now, it.value()) < _times.refusedUsecs;
}

bool VisitorKeyCache::keyAnswered(const QString& lowerName, const QByteArray& key, bool isOptimistic, quint64 now) {
    Entry& entry = _keys[lowerName];
    entry.key = key;
    entry.isOptimistic = isOptimistic;
    entry.lastGoodAnswerUsecs = now;
    _refused.remove(lowerName);
    return _pendingPutOuts.remove(lowerName) > 0;
}

VisitorKeyCache::RefusalResult VisitorKeyCache::refused(const QString& lowerName, bool anyoneInside, quint64 now) {
    const bool hadKey = !_keys.value(lowerName).key.isEmpty();
    _keys.remove(lowerName);

    // a bounded table: written only from the metaverse's answers, and each entry lives a short while
    if (_refused.size() >= _times.maxRefused && !_refused.contains(lowerName)) {
        for (auto it = _refused.begin(); it != _refused.end();) {
            it = usecsSince(now, it.value()) >= _times.refusedUsecs ? _refused.erase(it) : std::next(it);
        }
    }
    const bool remembered = _refused.size() < _times.maxRefused || _refused.contains(lowerName);
    if (remembered) {
        _refused[lowerName] = now;
    }

    if (!anyoneInside) {
        _pendingPutOuts.remove(lowerName);
        return { Refusal::NobodyInside, hadKey, remembered };
    }
    auto pending = _pendingPutOuts.constFind(lowerName);
    if (pending == _pendingPutOuts.constEnd()) {
        _pendingPutOuts[lowerName] = now;
        return { Refusal::FirstNo, hadKey, remembered };
    }
    if (usecsSince(now, pending.value()) < _times.confirmUsecs) {
        return { Refusal::WaitingToConfirm, hadKey, remembered };
    }
    _pendingPutOuts.remove(lowerName);
    return { Refusal::PutOut, hadKey, remembered };
}

QStringList VisitorKeyCache::recheck(const QSet<QString>& inside, quint64 now) {
    QVector<QPair<quint64, QString>> due;  // (last answer or ask, name): 0 for a confirmation, so those go first
    for (const auto& lowerName : inside) {
        auto it = _keys.constFind(lowerName);
        auto pending = _pendingPutOuts.constFind(lowerName);
        if (pending != _pendingPutOuts.constEnd()) {
            const quint64 lastAsked = it != _keys.constEnd() ? it->lastAskedUsecs : 0;
            if (usecsSince(now, pending.value()) >= _times.confirmUsecs && usecsSince(now, lastAsked) >= _times.confirmUsecs) {
                due.append({ 0, lowerName });
            }
            continue;
        }
        const quint64 last = it != _keys.constEnd() ? std::max(it->lastGoodAnswerUsecs, it->lastAskedUsecs) : 0;
        if (usecsSince(now, last) >= _times.recheckUsecs) {
            due.append({ last, lowerName });
        }
    }
    std::sort(due.begin(), due.end());

    QStringList toAsk;
    for (int i = 0; i < due.size() && i < _times.maxRechecksPerTick; ++i) {
        // stamped even with no key on record (an entry with no key is used as none), so the ask isn't repeated each tick
        _keys[due[i].second].lastAskedUsecs = now;
        toAsk << due[i].second;
    }

    for (auto it = _refused.begin(); it != _refused.end();) {
        it = usecsSince(now, it.value()) >= _times.refusedUsecs ? _refused.erase(it) : std::next(it);
    }
    for (auto it = _pendingPutOuts.begin(); it != _pendingPutOuts.end();) {
        it = !inside.contains(it.key()) ? _pendingPutOuts.erase(it) : std::next(it);
    }
    for (auto it = _keys.begin(); it != _keys.end();) {
        const bool stale = !inside.contains(it.key()) && usecsSince(now, it->lastGoodAnswerUsecs) > _times.lifetimeUsecs;
        it = stale ? _keys.erase(it) : std::next(it);
    }
    return toAsk;
}
