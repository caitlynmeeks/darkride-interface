//
//  WornItemNotices.h
//  libraries/entities/src
//
//  Created by avatars on 2026-11-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Why one of the visitor's own worn items didn't go on, for the app's own screens: C++ only, never part of a script
//  API (no invokable, no property, no registration with a script engine or a web channel). The wearer is always this
//  app's own avatar, so one throttle covers every source: a script, the app, Build mode. A refusal is always counted
//  and logged (one line at the first, then at most one counted line a minute); refused() is emitted at most once a
//  minute, whatever the source and however many come at once. The signal carries what the words need and nothing
//  else: no item id, name or owner.
//

#ifndef hifi_WornItemNotices_h
#define hifi_WornItemNotices_h

#include <functional>
#include <mutex>

#include <QtCore/QMetaType>
#include <QtCore/QObject>

class WornItemNotices : public QObject {
    Q_OBJECT
public:
    enum class Action {
        Wear,     // a new worn item (a script, the Avatar panel, a grabbed clone)
        Reparent  // a new parent for one of the visitor's own worn items (a script, Build mode)
    };
    enum class Reason {
        TooMany,     // more worn items than allowed under one worn item
        TooDeep,     // worn items stacked deeper than allowed (also when both limits are broken)
        NotOnWearer  // a parent that is neither the avatar, nothing, nor one of its own worn items (not reported yet)
    };

    static WornItemNotices* instance();

    // one refusal at its source (count: how many in one go); thread-safe
    void report(Action action, Reason reason, int count = 1);

    // the gap between two notices, and between two counted log lines
    static const quint64 GAP_USECS;

    // for tests: the clock (microseconds), and forgetting what was reported
    void setClockForTests(std::function<quint64()> clock);
    void resetForTests();

signals:
    void refused(WornItemNotices::Action action, WornItemNotices::Reason reason, int count);

private:
    WornItemNotices() = default;
    quint64 now() const;

    mutable std::mutex _mutex;
    std::function<quint64()> _clock;
    bool _noticed { false };
    quint64 _lastNoticeUsecs { 0 };
    bool _logged { false };
    quint64 _lastLogUsecs { 0 };
    int _tooDeepSince { 0 };
    int _tooManySince { 0 };
    int _notOnWearerSince { 0 };
};

Q_DECLARE_METATYPE(WornItemNotices::Action)
Q_DECLARE_METATYPE(WornItemNotices::Reason)

#endif // hifi_WornItemNotices_h
