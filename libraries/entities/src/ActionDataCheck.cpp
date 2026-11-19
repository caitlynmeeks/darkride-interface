//
//  ActionDataCheck.cpp
//  libraries/entities/src
//
//  Created by physics on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ActionDataCheck.h"

#include <cmath>

#include <QtCore/QDataStream>
#include <QtCore/QVector>

#include <shared/WireStream.h>

#include "ActionDataReader.h"

namespace {

// the serialization versions the action classes read (each class keeps its own constant; tests/entity-actions holds
// the two together: what a class writes must pass here)
const quint16 OFFSET_VERSION = 1;
const quint16 TRACTOR_VERSION = 1;           // the tractor, the far grab and the old spring
const quint16 HOLD_VERSION = 1;
const quint16 TRAVEL_ORIENTED_VERSION = 1;
const quint16 SLIDER_VERSION = 1;
const quint16 BALL_SOCKET_VERSION = 1;
const quint16 VERSION_WITH_UNUSED_PARAMETERS = 1;   // the hinge and the cone twist: three more numbers, read past
const quint16 HINGE_VERSION = 2;
const quint16 CONE_TWIST_VERSION = 2;

// what the argument readers of the tractor, far grab, hold and travel-oriented actions hold a time scale to
const float MIN_ACTION_TIMESCALE = 0.1f;

// how far from 1 a rotation's squared length may be: what float arithmetic leaves of a normalized rotation, and room
const float UNIT_LENGTH_TOLERANCE = 1.0e-3f;

// walks one entry's fields; every read keeps the reader's own rule (finite numbers), the named ones add theirs
class Walk {
public:
    explicit Walk(ActionDataReader& reader) : _reader(reader) {}

    Walk& numbers(int count) {
        float number;
        for (int i = 0; i < count; i++) {
            _reader >> number;
        }
        return *this;
    }
    Walk& vectors(int count) {
        glm::vec3 vector;
        for (int i = 0; i < count; i++) {
            _reader >> vector;
        }
        return *this;
    }
    Walk& rotation() {
        glm::quat rotation;
        _reader >> rotation;
        // written so that a length that isn't a number fails it too
        const float lengthSquared = glm::dot(rotation, rotation);
        _ok = _ok && (std::abs(lengthSquared - 1.0f) <= UNIT_LENGTH_TOLERANCE);
        return *this;
    }
    Walk& timeScale() {
        float timeScale;
        _reader >> timeScale;
        _ok = _ok && (timeScale >= MIN_ACTION_TIMESCALE);
        return *this;
    }
    Walk& flag() {
        bool flag;
        _reader >> flag;
        return *this;
    }
    Walk& id() {
        QUuid id;
        _reader >> id;
        return *this;
    }
    Walk& index() {
        qint32 index;
        _reader >> index;
        return *this;
    }
    Walk& expiryAndTag() {
        quint64 expires;
        QString tag;
        _reader >> expires >> tag;
        return *this;
    }

    // every field was there, nothing follows the last one, and every rule held
    bool sound() const { return _ok && _reader.allFinite() && _reader.readWhole(); }

private:
    ActionDataReader& _reader;
    bool _ok { true };
};

}

bool actionEntryIsSound(const QByteArray& entry) {
    ActionDataReader reader(entry);
    EntityDynamicType type;
    QUuid id;
    quint16 version;
    reader >> type >> id >> version;

    Walk walk(reader);
    switch (type) {
        case DYNAMIC_TYPE_OFFSET:
            if (version != OFFSET_VERSION) {
                return false;
            }
            // the point, the distance, the time scale, "target set", expiry, tag
            walk.vectors(1).numbers(2).flag().expiryAndTag();
            return walk.sound();

        case DYNAMIC_TYPE_SPRING:
        case DYNAMIC_TYPE_TRACTOR:
        case DYNAMIC_TYPE_FAR_GRAB:
            if (version != TRACTOR_VERSION) {
                return false;
            }
            // target position, its time scale, "set"; target rotation, its time scale, "set"; expiry, tag
            walk.vectors(1).timeScale().flag().rotation().timeScale().flag().expiryAndTag();
            if (type == DYNAMIC_TYPE_SPRING && reader.readWhole()) {
                // the spring as it was first written, before a tractor could follow another entity
                return walk.sound();
            }
            // the other entity and its joint
            walk.id().index();
            return walk.sound();

        case DYNAMIC_TYPE_HOLD:
            if (version != HOLD_VERSION) {
                return false;
            }
            // the holder; relative position and rotation, the time scale, the hand; expiry, tag; two switches
            walk.id().vectors(1).rotation().timeScale();
            {
                QString hand;
                reader >> hand;
            }
            walk.expiryAndTag().flag().flag();
            return walk.sound();

        case DYNAMIC_TYPE_TRAVEL_ORIENTED:
            if (version != TRAVEL_ORIENTED_VERSION) {
                return false;
            }
            // forward, the time scale, expiry, tag
            walk.vectors(1).timeScale().expiryAndTag();
            return walk.sound();

        case DYNAMIC_TYPE_HINGE:
            if (version != HINGE_VERSION && version != VERSION_WITH_UNUSED_PARAMETERS) {
                return false;
            }
            // pivot and axis, the other entity, its pivot and axis, low and high
            walk.vectors(2).id().vectors(2).numbers(2);
            if (version == VERSION_WITH_UNUSED_PARAMETERS) {
                walk.numbers(3);
            }
            walk.expiryAndTag();
            return walk.sound();

        case DYNAMIC_TYPE_SLIDER:
            if (version != SLIDER_VERSION) {
                return false;
            }
            // expiry, tag; point and axis, the other entity, its point and axis; the four limits
            walk.expiryAndTag().vectors(2).id().vectors(2).numbers(4);
            return walk.sound();

        case DYNAMIC_TYPE_BALL_SOCKET:
            if (version != BALL_SOCKET_VERSION) {
                return false;
            }
            // expiry, tag; the pivot, the other entity, its pivot
            walk.expiryAndTag().vectors(1).id().vectors(1);
            return walk.sound();

        case DYNAMIC_TYPE_CONE_TWIST:
            if (version != CONE_TWIST_VERSION && version != VERSION_WITH_UNUSED_PARAMETERS) {
                return false;
            }
            // expiry, tag; pivot and axis, the other entity, its pivot and axis; the three spans
            walk.expiryAndTag().vectors(2).id().vectors(2).numbers(3);
            if (version == VERSION_WITH_UNUSED_PARAMETERS) {
                walk.numbers(3);
            }
            return walk.sound();

        case DYNAMIC_TYPE_NONE:
            break;
    }
    // not a type this code reads
    return false;
}

bool readActionDataEntries(const QByteArray& actionData, QVector<QByteArray>& entries) {
    entries.clear();
    if (actionData.isEmpty()) {
        return true;
    }
    // The list is a count, then each entry as its length and its bytes. It is read here entry by entry and never as a
    // whole container: a container sizes itself from the count before reading, and the count is only a number in the
    // bytes. Each entry takes at least the four bytes of its length, so the bytes that are there bound the count too.
    QDataStream stream(actionData);
    hifi::stream::pin(stream);
    quint32 count;
    stream >> count;
    const qint64 BYTES_OF_A_LENGTH = 4;
    if (stream.status() != QDataStream::Ok || count > MAX_ACTION_DATA_ENTRIES ||
        qint64(count) * BYTES_OF_A_LENGTH > actionData.size() - BYTES_OF_A_LENGTH) {
        return false;
    }
    entries.reserve(int(count));
    for (quint32 i = 0; i < count; i++) {
        QByteArray entry;
        stream >> entry;
        if (stream.status() != QDataStream::Ok) {
            entries.clear();
            return false;
        }
        entries.append(entry);
    }
    if (!stream.atEnd()) {
        entries.clear();
        return false;
    }
    return true;
}

bool actionDataIsSound(const QByteArray& actionData) {
    QVector<QByteArray> entries;
    if (!readActionDataEntries(actionData, entries)) {
        return false;
    }
    for (const QByteArray& entry : entries) {
        if (!actionEntryIsSound(entry)) {
            return false;
        }
    }
    return true;
}
