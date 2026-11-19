//
//  ActionDataCheck.h
//  libraries/entities/src
//
//  Created by physics on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ActionDataCheck_h
#define hifi_ActionDataCheck_h

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QVector>

/// The one rule for an entity's actionData, held by every program that takes it: the client's actions and constraints
/// before they read their bytes, and a server before it keeps or passes them on. It needs no action object, only the
/// bytes: each type's fields are walked by its type and version.
///
/// One entry (the bytes of one action or constraint) is sound when:
///   - its type and its serialization version are ones this code reads;
///   - every field of that type and version is there, and nothing comes after the last one;
///   - every number in it is finite as the float an action keeps (a value too large for a float is not);
///   - a rotation has unit length;
///   - no component of a vector (a point, a pivot, a target, an axis, a direction), and no length, is larger either
///     way than MAX_ACTION_DATA_LENGTH: what an action's step works out from them stays finite;
///   - a time scale of an offset, tractor, far grab, hold or travel-oriented action is not under the limit their own
///     argument readers hold it to (an action's step divides by its time scale).
/// Everything a client's own actions write is sound (tests/entity-actions).
///
/// why, when given, is set for an entry that is not sound to the part of the rule it failed (one of the texts in
/// ActionDataNotSound); it is left as it was for a sound one. When more than one part fails, the first of these is
/// named: a field that isn't there, a number that isn't finite, a rotation, time scale or size, bytes after the last
/// field.
bool actionEntryIsSound(const QByteArray& entry, QString* why = nullptr);

/// An entity's whole actionData: the list of its entries. Sound when the list reads whole and every entry is sound;
/// empty actionData (no actions) is sound. why is set as above, for the first entry that is not sound, or to
/// ActionDataNotSound::LIST.
bool actionDataIsSound(const QByteArray& actionData, QString* why = nullptr);

/// The most a vector's component or a length in action data may be, either way, in metres: far outside any world (a
/// world's edge is 16384 m from its middle), and small enough that sums, squares and a division by the smallest time
/// scale stay well inside a float.
const float MAX_ACTION_DATA_LENGTH = 1.0e6f;

/// The parts of the rule, as why names them. They say what kind of thing failed and never repeat a value from the bytes.
namespace ActionDataNotSound {
    const char* const LIST = "the list of entries doesn't read whole";
    const char* const TYPE = "a type this code doesn't read";
    const char* const VERSION = "a version this code doesn't read";
    const char* const CUT_SHORT = "a field that isn't there";
    const char* const NUMBER = "a number that isn't finite";
    const char* const ROTATION = "a rotation that isn't of unit length";
    const char* const TIME_SCALE = "a time scale under the limit";
    const char* const SIZE = "a vector or length larger than the limit";
    const char* const TRAILING = "bytes after the last field";
}

/// More entries than any entity's actionData holds (an edit carries a few dozen at most).
const quint32 MAX_ACTION_DATA_ENTRIES = 1024;

/// The one way the list of entries is read out of an entity's actionData, wherever it is unpacked. The count the bytes
/// claim is held to MAX_ACTION_DATA_ENTRIES and to the bytes that are there before anything is set aside for it. false
/// (and no entries) when the list doesn't read whole: too many, cut short, or with bytes after it. Empty actionData
/// reads as no entries. It says nothing about the entries themselves: actionDataIsSound does.
bool readActionDataEntries(const QByteArray& actionData, QVector<QByteArray>& entries);

#endif // hifi_ActionDataCheck_h
