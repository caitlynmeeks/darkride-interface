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
///   - a time scale of a tractor, far grab, hold or travel-oriented action is not under the limit their own argument
///     readers hold it to.
/// Everything a client's own actions write is sound (tests/entity-actions).
bool actionEntryIsSound(const QByteArray& entry);

/// An entity's whole actionData: the list of its entries. Sound when the list reads whole and every entry is sound;
/// empty actionData (no actions) is sound.
bool actionDataIsSound(const QByteArray& actionData);

/// More entries than any entity's actionData holds (an edit carries a few dozen at most).
const quint32 MAX_ACTION_DATA_ENTRIES = 1024;

/// The one way the list of entries is read out of an entity's actionData, wherever it is unpacked. The count the bytes
/// claim is held to MAX_ACTION_DATA_ENTRIES and to the bytes that are there before anything is set aside for it. false
/// (and no entries) when the list doesn't read whole: too many, cut short, or with bytes after it. Empty actionData
/// reads as no entries. It says nothing about the entries themselves: actionDataIsSound does.
bool readActionDataEntries(const QByteArray& actionData, QVector<QByteArray>& entries);

#endif // hifi_ActionDataCheck_h
