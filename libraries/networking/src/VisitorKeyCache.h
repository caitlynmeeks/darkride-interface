//
//  VisitorKeyCache.h
//  libraries/networking/src
//
//  A world server's cache of its visitors' public keys as the metaverse gave them, with the door's rules for what the
//  metaverse answers: a key counts for a while after its last good answer; the key route's own "no" forgets it and
//  refuses that name's signatures for a short while; someone already inside is put out only when a second "no" at
//  least a minute later confirms the first; people inside are asked about again in turn. No network and no clock of
//  its own: every call is given the time, so a test can run a day in a moment.
//
//  Created by servers on 2026-11-12.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_VisitorKeyCache_h
#define hifi_VisitorKeyCache_h

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QStringList>

class VisitorKeyCache {
public:
    struct Times {
        quint64 lifetimeUsecs;      // a key counts this long after the metaverse last answered with it
        quint64 refusedUsecs;       // after a "no", that name's signatures are refused this long
        quint64 recheckUsecs;       // someone inside is asked about again this long after their own last answer or ask
        quint64 confirmUsecs;       // someone inside is put out only on a second "no" at least this long after the first
        int maxRefused;             // the most names the refusal table holds
        int maxRechecksPerTick;     // the most people asked about in one recheck
    };
    static Times defaultTimes();    // 24 hours, 2 minutes, 10 minutes, 1 minute, 4096, 20

    explicit VisitorKeyCache(Times times = defaultTimes()) : _times(times) {}

    // The key a signature from this (lower-case) name is checked against: empty when there is none, or when the
    // metaverse hasn't answered with it for longer than its lifetime (pastLifetime is then true).
    QByteArray keyFor(const QString& lowerName, quint64 now, bool* isOptimistic = nullptr, bool* pastLifetime = nullptr) const;

    // The metaverse said "no" to this name a short while ago: its signature gets a refusal, not a silent wait.
    bool isRefused(const QString& lowerName, quint64 now) const;

    // The metaverse answered with a key. True when that clears a first "no" for someone inside.
    bool keyAnswered(const QString& lowerName, const QByteArray& key, bool isOptimistic, quint64 now);

    // The key route's own "no": the key is forgotten and the name refused for a while. With anyone inside under it, the
    // first "no" marks them, and a second at least confirmUsecs later says to put them out.
    enum class Refusal { NobodyInside, FirstNo, WaitingToConfirm, PutOut };
    struct RefusalResult {
        Refusal what;
        bool hadKey;        // a key was forgotten (false for a name with no key on record, such as a made-up one)
        bool remembered;    // the refusal is in the table (false only when the table is full)
    };
    RefusalResult refused(const QString& lowerName, bool anyoneInside, quint64 now);

    // Of the signed-in visitors inside (lower-case names), the ones to ask about now, each stamped as asked: first
    // the first "no"s due a confirmation, then the longest waiting, at most maxRechecksPerTick. Then forgets what has
    // run out: refusals past their while, marks for people who have gone, and the keys of people not inside past their
    // lifetime.
    QStringList recheck(const QSet<QString>& inside, quint64 now);

    int keyCount() const { return _keys.size(); }
    int refusedCount() const { return _refused.size(); }

private:
    struct Entry {
        QByteArray key;
        bool isOptimistic { false };
        quint64 lastGoodAnswerUsecs { 0 };
        quint64 lastAskedUsecs { 0 };
    };

    Times _times;
    QHash<QString, Entry> _keys;
    QHash<QString, quint64> _refused;          // name -> when the metaverse said "no"
    QHash<QString, quint64> _pendingPutOuts;   // someone inside's first "no" -> when
};

#endif // hifi_VisitorKeyCache_h
