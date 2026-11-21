//
//  SavedNames.cpp
//  libraries/shared/src
//
//  Created by scripting on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "SavedNames.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonParseError>

namespace {
// every name at its longest, with JSON's quotes, commas and escapes: nothing the app writes is longer
const qsizetype MAX_STORED_LENGTH = qsizetype(Setting::SavedNames::MAX_NAMES) * (Setting::SavedNames::MAX_NAME_LENGTH + 4) * 6;
}

Setting::SavedNames Setting::SavedNames::read(const QVariant& stored) {
    SavedNames record;
    if (!stored.isValid()) {
        return record;      // Absent
    }
    record._state = State::Malformed;
    if (stored.userType() != QMetaType::QString) {
        return record;
    }
    const QString text = stored.toString();
    if (text.size() > MAX_STORED_LENGTH) {
        return record;
    }
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) {
        return record;
    }
    const QJsonArray array = document.array();
    if (array.size() > MAX_NAMES) {
        return record;
    }
    QSet<QString> names;
    for (const QJsonValue& value : array) {
        if (!value.isString()) {
            return record;
        }
        const QString name = value.toString();
        if (name.isEmpty() || name.size() > MAX_NAME_LENGTH) {
            return record;
        }
        names.insert(name);
    }
    record._names = names;
    record._state = State::Valid;
    return record;
}

QVariant Setting::SavedNames::stored(const QStringList& names) {
    QJsonArray array;
    QSet<QString> seen;
    for (const QString& name : names) {
        if (name.isEmpty() || name.size() > MAX_NAME_LENGTH || seen.contains(name)) {
            continue;
        }
        if (seen.size() >= MAX_NAMES) {
            break;
        }
        seen.insert(name);
        array.append(name);
    }
    return QVariant(QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

bool Setting::SavedNames::loads(const QString& name) const {
    switch (_state) {
        case State::Absent:
            return true;
        case State::Valid:
            return _names.contains(name);
        case State::Malformed:
            break;
    }
    return false;
}
