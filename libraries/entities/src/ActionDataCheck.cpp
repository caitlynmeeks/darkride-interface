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

// what the argument readers of the offset, tractor, far grab, hold and travel-oriented actions hold a time scale to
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
    // every vector in action data comes through here, so none is without the size limit
    Walk& vectors(int count) {
        glm::vec3 vector;
        for (int i = 0; i < count; i++) {
            _reader >> vector;
            within(vector.x);
            within(vector.y);
            within(vector.z);
        }
        return *this;
    }
    Walk& length() {
        float length;
        _reader >> length;
        within(length);
        return *this;
    }
    Walk& rotation() {
        glm::quat rotation;
        _reader >> rotation;
        // written so that a length that isn't a number fails it too
        const float lengthSquared = glm::dot(rotation, rotation);
        if (!(std::abs(lengthSquared - 1.0f) <= UNIT_LENGTH_TOLERANCE)) {
            failed(ActionDataNotSound::ROTATION);
        }
        return *this;
    }
    Walk& timeScale() {
        float timeScale;
        _reader >> timeScale;
        // written so that a time scale that isn't a number fails it too
        if (!(timeScale >= MIN_ACTION_TIMESCALE)) {
            failed(ActionDataNotSound::TIME_SCALE);
        }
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

    // every field was there, every number is finite, every named rule held and nothing follows the last field; when
    // not, why is given the first of these that failed, in that order (what was read after the bytes ended is not a
    // value from them, so a missing field is named before anything else)
    bool sound(QString* why) const {
        const char* reason = nullptr;
        if (_reader.cutShort()) {
            reason = ActionDataNotSound::CUT_SHORT;
        } else if (!_reader.allFinite()) {
            reason = ActionDataNotSound::NUMBER;
        } else if (_failed) {
            reason = _failed;
        } else if (!_reader.readWhole()) {
            reason = ActionDataNotSound::TRAILING;
        }
        return reason ? notSound(why, reason) : true;
    }

    static bool notSound(QString* why, const char* reason) {
        if (why) {
            *why = reason;
        }
        return false;
    }

private:
    void failed(const char* reason) {
        if (!_failed) {
            _failed = reason;
        }
    }
    // written so that a value that isn't a number fails it too
    void within(float value) {
        if (!(std::abs(value) <= MAX_ACTION_DATA_LENGTH)) {
            failed(ActionDataNotSound::SIZE);
        }
    }

    ActionDataReader& _reader;
    const char* _failed { nullptr };   // the first named rule (a rotation's, a time scale's, a size's) that didn't hold
};

}

bool actionEntryIsSound(const QByteArray& entry, QString* why) {
    ActionDataReader reader(entry);
    EntityDynamicType type;
    QUuid id;
    quint16 version;
    reader >> type >> id >> version;
    if (reader.cutShort()) {
        // too short to hold a type, an id and a version: not sound whatever the switch below would make of the zeros
        return Walk::notSound(why, ActionDataNotSound::CUT_SHORT);
    }

    Walk walk(reader);
    switch (type) {
        case DYNAMIC_TYPE_OFFSET:
            if (version != OFFSET_VERSION) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // the point, the distance, the time scale, "target set", expiry, tag
            walk.vectors(1).length().timeScale().flag().expiryAndTag();
            return walk.sound(why);

        case DYNAMIC_TYPE_SPRING:
        case DYNAMIC_TYPE_TRACTOR:
        case DYNAMIC_TYPE_FAR_GRAB:
            if (version != TRACTOR_VERSION) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // target position, its time scale, "set"; target rotation, its time scale, "set"; expiry, tag
            walk.vectors(1).timeScale().flag().rotation().timeScale().flag().expiryAndTag();
            if (type == DYNAMIC_TYPE_SPRING && reader.readWhole()) {
                // the spring as it was first written, before a tractor could follow another entity
                return walk.sound(why);
            }
            // the other entity and its joint
            walk.id().index();
            return walk.sound(why);

        case DYNAMIC_TYPE_HOLD:
            if (version != HOLD_VERSION) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // the holder; relative position and rotation, the time scale, the hand; expiry, tag; two switches
            walk.id().vectors(1).rotation().timeScale();
            {
                QString hand;
                reader >> hand;
            }
            walk.expiryAndTag().flag().flag();
            return walk.sound(why);

        case DYNAMIC_TYPE_TRAVEL_ORIENTED:
            if (version != TRAVEL_ORIENTED_VERSION) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // forward, the time scale, expiry, tag
            walk.vectors(1).timeScale().expiryAndTag();
            return walk.sound(why);

        case DYNAMIC_TYPE_HINGE:
            if (version != HINGE_VERSION && version != VERSION_WITH_UNUSED_PARAMETERS) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // pivot and axis, the other entity, its pivot and axis, low and high
            walk.vectors(2).id().vectors(2).numbers(2);
            if (version == VERSION_WITH_UNUSED_PARAMETERS) {
                walk.numbers(3);
            }
            walk.expiryAndTag();
            return walk.sound(why);

        case DYNAMIC_TYPE_SLIDER:
            if (version != SLIDER_VERSION) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // expiry, tag; point and axis, the other entity, its point and axis; the four limits
            walk.expiryAndTag().vectors(2).id().vectors(2).numbers(4);
            return walk.sound(why);

        case DYNAMIC_TYPE_BALL_SOCKET:
            if (version != BALL_SOCKET_VERSION) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // expiry, tag; the pivot, the other entity, its pivot
            walk.expiryAndTag().vectors(1).id().vectors(1);
            return walk.sound(why);

        case DYNAMIC_TYPE_CONE_TWIST:
            if (version != CONE_TWIST_VERSION && version != VERSION_WITH_UNUSED_PARAMETERS) {
                return Walk::notSound(why, ActionDataNotSound::VERSION);
            }
            // expiry, tag; pivot and axis, the other entity, its pivot and axis; the three spans
            walk.expiryAndTag().vectors(2).id().vectors(2).numbers(3);
            if (version == VERSION_WITH_UNUSED_PARAMETERS) {
                walk.numbers(3);
            }
            return walk.sound(why);

        case DYNAMIC_TYPE_NONE:
            break;
    }
    // not a type this code reads
    return Walk::notSound(why, ActionDataNotSound::TYPE);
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

bool actionDataIsSound(const QByteArray& actionData, QString* why) {
    QVector<QByteArray> entries;
    if (!readActionDataEntries(actionData, entries)) {
        if (why) {
            *why = ActionDataNotSound::LIST;
        }
        return false;
    }
    for (const QByteArray& entry : entries) {
        if (!actionEntryIsSound(entry, why)) {
            return false;
        }
    }
    return true;
}
