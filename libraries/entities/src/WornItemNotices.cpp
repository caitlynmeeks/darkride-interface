//
//  WornItemNotices.cpp
//  libraries/entities/src
//
//  Created by avatars on 2026-11-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornItemNotices.h"

#include <QtCore/QStringList>

#include <NumericalConstants.h>
#include <SharedUtil.h>

#include "EntitiesLogging.h"
#include "WornChainDepth.h"

const quint64 WornItemNotices::GAP_USECS = 60 * USECS_PER_SECOND;

WornItemNotices* WornItemNotices::instance() {
    static WornItemNotices* notices = [] {
        qRegisterMetaType<WornItemNotices::Action>();
        qRegisterMetaType<WornItemNotices::Reason>();
        return new WornItemNotices();
    }();
    return notices;
}

quint64 WornItemNotices::now() const {
    return _clock ? _clock() : usecTimestampNow();
}

void WornItemNotices::report(Action action, Reason reason, int count) {
    if (count < 1) {
        return;
    }
    bool notify = false;
    QString line;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        const quint64 at = now();
        switch (reason) {
            case Reason::TooDeep: _tooDeepSince += count; break;
            case Reason::TooMany: _tooManySince += count; break;
            case Reason::NotOnWearer: _notOnWearerSince += count; break;
        }
        if (!_logged || at - _lastLogUsecs >= GAP_USECS) {
            // mary's log form: what didn't go on and why, counted, never an item's id or name
            QStringList parts;
            if (_tooDeepSince > 0) {
                parts << QString("%1 past %2 deep").arg(_tooDeepSince).arg(MAX_WORN_CHAIN_DEPTH);
            }
            if (_tooManySince > 0) {
                parts << QString("%1 past %2 on one item").arg(_tooManySince).arg(MAX_WORN_ITEMS_UNDER_ONE);
            }
            if (_notOnWearerSince > 0) {
                parts << QString("%1 not on its wearer").arg(_notOnWearerSince);
            }
            line = QString("Worn items that didn't go on%1: %2.")
                       .arg(_logged ? " since the last line" : "")
                       .arg(parts.join(", "));
            _logged = true;
            _lastLogUsecs = at;
            _tooDeepSince = 0;
            _tooManySince = 0;
            _notOnWearerSince = 0;
        }
        if (!_noticed || at - _lastNoticeUsecs >= GAP_USECS) {
            _noticed = true;
            _lastNoticeUsecs = at;
            notify = true;
        }
    }
    if (!line.isEmpty()) {
        qCWarning(entities).noquote() << line;
    }
    if (notify) {
        emit refused(action, reason, count);
    }
}

void WornItemNotices::setClockForTests(std::function<quint64()> clock) {
    std::lock_guard<std::mutex> lock(_mutex);
    _clock = clock;
}

void WornItemNotices::resetForTests() {
    std::lock_guard<std::mutex> lock(_mutex);
    _noticed = false;
    _lastNoticeUsecs = 0;
    _logged = false;
    _lastLogUsecs = 0;
    _tooDeepSince = 0;
    _tooManySince = 0;
    _notOnWearerSince = 0;
}
