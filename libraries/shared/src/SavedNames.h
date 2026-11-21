//
//  SavedNames.h
//  libraries/shared/src
//
//  Created by scripting on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#pragma once
#ifndef hifi_SavedNames_h
#define hifi_SavedNames_h

#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVariant>

namespace Setting {

/// The app's own record of the settings names one of its parts saved: that part loads at start only what the record
/// names (a menu loads only the ticks it saved itself). Kept as one setting under "private/", which no script writes.
/// Stored as text: a JSON array of strings, read strictly.
class SavedNames {
public:
    static const int MAX_NAMES = 4096;
    static const int MAX_NAME_LENGTH = 512;

    enum class State {
        Absent,     ///< no record was ever saved (the first start after an update): the part loads as it did before
        Valid,      ///< load the names it holds, and no other
        Malformed   ///< not what the app writes: nothing is loaded this start
    };

    /// The record as stored, read strictly: anything but a JSON array of at most MAX_NAMES strings of at most
    /// MAX_NAME_LENGTH characters each is Malformed; a setting that isn't there (an invalid QVariant) is Absent.
    static SavedNames read(const QVariant& stored);

    /// The value to store for these names, exactly as given, each once. A name longer than MAX_NAME_LENGTH and the
    /// names after the first MAX_NAMES are left out (and so are not loaded at the next start).
    static QVariant stored(const QStringList& names);

    State state() const { return _state; }
    int size() const { return _names.size(); }
    /// The names a valid record holds (none otherwise), in no order.
    QStringList names() const { return _names.values(); }

    /// Whether the part loads the setting of this name: every name while there is no record, the recorded names
    /// (compared exactly) with a valid one, none with a malformed one.
    bool loads(const QString& name) const;

private:
    State _state { State::Absent };
    QSet<QString> _names;
};

}

#endif // hifi_SavedNames_h
