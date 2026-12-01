//
//  Created by Ryan Huffman on 2016-12-14
//  Copyright 2013-2016 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "Trace.h"

#include <chrono>

#include <QtCore/QDebug>
#include <QtCore/QCoreApplication>
#include <QtCore/QThread>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QStandardPaths>

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryFile>
#include <QtCore/QDataStream>
#include <QtCore/QTextStream>

#include <QtCore/QJsonObject>
#include <QtCore/QJsonDocument>
#include <QtCore/QCryptographicHash>
#include <QtCore/QMessageAuthenticationCode>
#include <QtCore/QRandomGenerator>
#include <QtCore/QUrl>

#include <BuildInfo.h>

#include "Gzip.h"
#include "PortableHighResolutionClock.h"
#include "SharedLogging.h"
#include "shared/FileUtils.h"
#include "shared/GlobalAppProperties.h"

using namespace tracing;

namespace {

// A trace is a file people pass to each other to read, so a web address in it keeps its scheme, host, port and path
// and loses its user name, query and fragment (a private file's link carries its key in the query). What it loses
// becomes a short id, so two addresses that differ only there still read apart. This runs only when a trace is
// written, and anything without such an address is written exactly as before, uncopied.
bool hasPrivateParts(const QUrl& url) {
    // a scheme of one letter is a Windows drive ("C:/..."), not an address
    return url.isValid() && url.scheme().size() >= 2 &&
           (url.hasQuery() || url.hasFragment() || !url.userInfo().isEmpty());
}

// Text that is itself an address: it starts with a scheme (a letter, then letters, digits, '+', '-' or '.'; two at
// least, so not a Windows drive) and "://". Narrow on purpose: an event name like "Class::method #2" or a note like
// "note: a@b" isn't one, though QUrl would give each a scheme. (A QUrl value is an address by its type.)
bool startsAsAnAddress(const QString& text) {
    const int separator = text.indexOf(QLatin1String("://"));
    if (separator < 2) {
        return false;
    }
    for (int i = 0; i < separator; ++i) {
        const ushort c = text[i].unicode();
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!(letter || (i > 0 && ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')))) {
            return false;
        }
    }
    return true;
}

bool mayBeAnAddressWithPrivateParts(const QString& text) {
    return startsAsAnAddress(text) && (text.contains(QLatin1Char('?')) || text.contains(QLatin1Char('#')) ||
                                       text.contains(QLatin1Char('@')));
}

// The short id for an address: keyed with a random key made once per program, so ids pair within a trace (and the
// program's other traces) but can't be used to test guesses at what was hidden (a weak password, say)
QString idFor(const QString& asGiven) {
    static const QByteArray KEY = [] {
        QByteArray key(32, 0);
        QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(key.data()), key.size() / 4);
        return key;
    }();
    return QString::fromLatin1(
        QMessageAuthenticationCode::hash(asGiven.toUtf8(), KEY, QCryptographicHash::Sha256).toHex().left(8));
}

QString withPrivatePartsHidden(const QUrl& url, const QString& asGiven, QUrl::FormattingOptions format) {
    return url.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment).toString(format) +
           " [rest hidden, " + idFor(asGiven) + "]";
}

// For text QUrl won't take as an address (an out-of-range port, say): cut by the text itself, failing closed: the
// user info, and everything from the first '?' or '#' after the scheme
QString withPrivatePartsHiddenByText(const QString& text) {
    const int authority = text.indexOf(QLatin1String("://")) + 3;
    int end = text.size();
    for (const QChar stop : { QLatin1Char('?'), QLatin1Char('#') }) {
        const int at = text.indexOf(stop, authority);
        if (at >= 0 && at < end) {
            end = at;
        }
    }
    QString kept = text.left(end);
    int path = kept.indexOf(QLatin1Char('/'), authority);
    if (path < 0) {
        path = kept.size();
    }
    const int userEnd = path > authority ? kept.lastIndexOf(QLatin1Char('@'), path - 1) : -1;
    if (userEnd >= authority) {
        kept = kept.left(authority) + kept.mid(userEnd + 1);
    }
    return kept + " [rest hidden, " + idFor(text) + "]";
}

QString withoutPrivateParts(const QString& text) {
    if (!mayBeAnAddressWithPrivateParts(text)) {
        return text;
    }
    const QUrl url(text);
    if (!url.isValid()) {
        return withPrivatePartsHiddenByText(text);
    }
    return hasPrivateParts(url) ? withPrivatePartsHidden(url, text, QUrl::PrettyDecoded) : text;
}

// Whether a value holds such an address, itself or inside a map or a list
bool holdsPrivateParts(const QVariant& value) {
    switch (value.userType()) {
        case QMetaType::QString: {
            const QString text = value.toString();
            if (!mayBeAnAddressWithPrivateParts(text)) {
                return false;
            }
            const QUrl url(text);
            return !url.isValid() || hasPrivateParts(url);
        }
        case QMetaType::QUrl:
            return hasPrivateParts(value.toUrl());
        case QMetaType::QStringList:
        case QMetaType::QVariantList:
            for (const QVariant& item : value.toList()) {
                if (holdsPrivateParts(item)) {
                    return true;
                }
            }
            return false;
        case QMetaType::QVariantMap:
            for (const QVariant& item : value.toMap()) {
                if (holdsPrivateParts(item)) {
                    return true;
                }
            }
            return false;
        default:
            return false;
    }
}

QVariant withoutPrivateParts(const QVariant& value) {
    if (!holdsPrivateParts(value)) {
        return value;
    }
    switch (value.userType()) {
        case QMetaType::QString:
            return withoutPrivateParts(value.toString());
        case QMetaType::QUrl: {
            // as the JSON writer writes an address: fully encoded
            const QUrl url = value.toUrl();
            return withPrivatePartsHidden(url, url.toString(QUrl::FullyEncoded), QUrl::FullyEncoded);
        }
        case QMetaType::QStringList: {
            QStringList list = value.toStringList();
            for (QString& item : list) {
                item = withoutPrivateParts(item);
            }
            return list;
        }
        case QMetaType::QVariantList: {
            QVariantList list = value.toList();
            for (QVariant& item : list) {
                item = withoutPrivateParts(item);
            }
            return list;
        }
        case QMetaType::QVariantMap: {
            QVariantMap map = value.toMap();
            for (auto it = map.begin(); it != map.end(); ++it) {
                it.value() = withoutPrivateParts(it.value());
            }
            return map;
        }
        default:
            return value;
    }
}

QVariantMap withoutPrivateParts(const QVariantMap& map) {
    for (const QVariant& item : map) {
        if (holdsPrivateParts(item)) {
            return withoutPrivateParts(QVariant(map)).toMap();
        }
    }
    return map;
}

} // namespace

bool tracing::enabled() {
    return DependencyManager::get<Tracer>()->isEnabled();
}

void Tracer::startTracing() {
    std::lock_guard<std::mutex> guard(_eventsMutex);
    if (_enabled) {
        qWarning() << "Tried to enable tracer, but already enabled";
        return;
    }

    _events.clear();
    _enabled = true;
}

void Tracer::stopTracing() {
    std::lock_guard<std::mutex> guard(_eventsMutex);
    if (!_enabled) {
        qWarning() << "Cannot stop tracing, already disabled";
        return;
    }
    _enabled = false;
}

void TraceEvent::writeJson(QTextStream& out) const {
#if 0
    // FIXME QJsonObject serialization is very slow, so we should be using manual JSON serialization
    out << "{";
    out << "\"name\":\"" << name << "\",";
    out << "\"cat\":\"" << category.categoryName() << "\",";
    out << "\"ph\":\"" << QString(type) << "\",";
    out << "\"ts\":\"" << timestamp << "\",";
    out << "\"pid\":\"" << processID << "\",";
    out << "\"tid\":\"" << threadID << "\"";
    //if (!extra.empty()) {
    //    auto it = extra.begin();
    //    for (; it != extra.end(); it++) {
    //        ev[it.key()] = QJsonValue::fromVariant(it.value());
    //    }
    //}
    //if (!args.empty()) {
    //    out << ",\"args\":'
    //}
    out << '}';
#else
    QJsonObject ev {
        { "name", QJsonValue(withoutPrivateParts(name)) },
        { "cat", category.categoryName() },
        { "ph", QString(QLatin1Char(type)) },
        { "ts", timestamp },
        { "pid", processID },
        { "tid", threadID }
    };
    if (!id.isEmpty()) {
        ev["id"] = withoutPrivateParts(id);
    }
    if (!args.empty()) {
        ev["args"] = QJsonObject::fromVariantMap(withoutPrivateParts(args));
    }
    if (!extra.empty()) {
        auto it = extra.begin();
        for (; it != extra.end(); it++) {
            ev[it.key()] = QJsonValue::fromVariant(withoutPrivateParts(it.value()));
        }
    }
    out << QJsonDocument(ev).toJson(QJsonDocument::Compact);
#endif
}

QByteArray Tracer::toJson() {
    std::list<TraceEvent> currentEvents;
    {
        std::lock_guard<std::mutex> guard(_eventsMutex);
        currentEvents.swap(_events);
        for (auto& event : _metadataEvents) {
            currentEvents.push_back(event);
        }
    }

    QByteArray data;
    {
        QTextStream out(&data);
        out << "[\n";
        bool first = true;
        for (const auto& event : currentEvents) {
            if (first) {
                first = false;
            } else {
                out << ",\n";
            }
            event.writeJson(out);
        }
        out << "\n]";
    }
    return data;
}

void Tracer::serialize(const QString& filename) {
    QString fullPath = FileUtils::replaceDateTimeTokens(filename);
    fullPath = FileUtils::computeDocumentPath(fullPath);
    if (!FileUtils::canCreateFile(fullPath)) {
        return;
    }

    QByteArray data = toJson();

    if (fullPath.endsWith(".gz")) {
        QByteArray compressed;
        gzip(data, compressed);
        data = compressed;
    }

    {
        QFile file(fullPath);
        if (!file.open(QIODevice::WriteOnly)) {
            qDebug(shared) << "failed to open file '" << fullPath << "'";
            return;
        }
        file.write(data);
        file.close();
    }

#if 0
    QByteArray data;
    {

        // "traceEvents":[
        // {"args":{"nv_payload":0},"cat":"hifi.render","name":"render::Scene::processTransactionQueue","ph":"B","pid":14796,"tid":21636,"ts":68795933487}

        QJsonArray traceEvents;

        QJsonDocument document {
            QJsonObject {
                { "traceEvents", traceEvents },
                { "otherData", QJsonObject {
                    { "version", QString { "High Fidelity Interface v1.0" } +BuildInfo::VERSION }
                } }
            }
        };
        data = document.toJson(QJsonDocument::Compact);
    }
#endif
}

int64_t Tracer::now() {
    return std::chrono::duration_cast<std::chrono::microseconds>(p_high_resolution_clock::now().time_since_epoch()).count();
}

void Tracer::traceEvent(const QLoggingCategory& category,
    const QString& name, EventType type,
    qint64 timestamp, qint64 processID, qint64 threadID,
    const QString& id,
    const QVariantMap& args, const QVariantMap& extra) {
    std::lock_guard<std::mutex> guard(_eventsMutex);

    // We always want to store metadata events even if tracing is not enabled so that when
    // tracing is enabled we will be able to associate that metadata with that trace.
    // Metadata events should be used sparingly - as of 12/30/16 the Chrome Tracing
    // spec only supports thread+process metadata, so we should only expect to see metadata
    // events created when a new thread or process is created.
    if (!_enabled && type != Metadata) {
        return;
    }

    if (type == Metadata) {
        _metadataEvents.push_back({
            id,
            name,
            type,
            timestamp,
            processID,
            threadID,
            category,
            args,
            extra
        });
    } else {
        _events.push_back({
            id,
            name,
            type,
            timestamp,
            processID,
            threadID,
            category,
            args,
            extra
        });
    }
}

void Tracer::traceEvent(const QLoggingCategory& category, 
    const QString& name, EventType type, const QString& id, 
    const QVariantMap& args, const QVariantMap& extra) {
    if (!_enabled && type != Metadata) {
        return;
    }

    traceEvent(category, name, type, now(), id, args, extra);
}

void Tracer::traceEvent(const QLoggingCategory& category, 
    const QString& name, EventType type, int64_t timestamp, const QString& id, 
    const QVariantMap& args, const QVariantMap& extra) {
    if (!_enabled && type != Metadata) {
        return;
    }

    auto processID = QCoreApplication::applicationPid();
    auto threadID = int64_t(QThread::currentThreadId());
    traceEvent(category, name, type, timestamp, processID, threadID, id, args, extra);
}
