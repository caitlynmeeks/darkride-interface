//
//  ActionDataReader.h
//  libraries/entities/src
//
//  Created by physics on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ActionDataReader_h
#define hifi_ActionDataReader_h

#include <cmath>

#include <QtCore/QByteArray>
#include <QtCore/QDataStream>
#include <QtCore/QString>
#include <QtCore/QUuid>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <StreamUtils.h>
#include <shared/WireStream.h>

#include "EntityDynamicInterface.h"

/// Reads the bytes of one action or constraint (an entry of an entity's actionData), in the wire format. It is the only
/// way an action reads its data: every number that comes out of it is checked, and allFinite() says whether all of
/// them so far were finite. An action takes its data only when allFinite() holds after its last field, so a number
/// that isn't finite never reaches the physics engine from action data. A number is checked as the float the action
/// keeps, not as the 8-byte value in the bytes: a value too large for a float reads as infinite and counts.
/// The whole rule for an entry (ActionDataCheck.h) walks its fields with this reader too.
///
/// Each type an action may read is named below. A type with a number in it gets a checked overload; there is no
/// catch-all, so a new field type doesn't compile until it is given one or the other.
class ActionDataReader {
public:
    explicit ActionDataReader(const QByteArray& data) : _stream(data) { hifi::stream::pin(_stream); }

    // the types with numbers in them
    ActionDataReader& operator>>(float& value) {
        _stream >> value;
        _allFinite = _allFinite && std::isfinite(value);
        return *this;
    }
    ActionDataReader& operator>>(glm::vec3& value) {
        _stream >> value;
        _allFinite = _allFinite && std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
        return *this;
    }
    ActionDataReader& operator>>(glm::quat& value) {
        _stream >> value;
        _allFinite = _allFinite && std::isfinite(value.w) && std::isfinite(value.x) && std::isfinite(value.y) &&
            std::isfinite(value.z);
        return *this;
    }

    // the types with no number that reaches the physics engine: ids, names, switches, counts and times
    ActionDataReader& operator>>(EntityDynamicType& value) { return unchecked(value); }
    ActionDataReader& operator>>(QUuid& value) { return unchecked(value); }
    ActionDataReader& operator>>(QString& value) { return unchecked(value); }
    ActionDataReader& operator>>(bool& value) { return unchecked(value); }
    ActionDataReader& operator>>(quint16& value) { return unchecked(value); }
    ActionDataReader& operator>>(qint32& value) { return unchecked(value); }
    ActionDataReader& operator>>(quint64& value) { return unchecked(value); }

    /// true while every number read so far was finite
    bool allFinite() const { return _allFinite; }

    /// true when every field asked for so far was there and nothing follows the last one read
    bool readWhole() const { return _stream.status() == QDataStream::Ok && _stream.atEnd(); }

    /// true when a field asked for was not there: the bytes ended before it
    bool cutShort() const { return _stream.status() != QDataStream::Ok; }

private:
    template <typename T> ActionDataReader& unchecked(T& value) {
        _stream >> value;
        return *this;
    }

    QDataStream _stream;
    bool _allFinite { true };
};

#endif // hifi_ActionDataReader_h
