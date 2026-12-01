//
//  TraceWriteTests.cpp
//  tests/shared/src
//
//  What the tracer writes: a trace without web addresses comes out byte for byte as the writer made it before
//  addresses were looked at (timing tools parse these files), and an address with a user name, query or fragment
//  keeps only its scheme, host, port and path.
//
//  Created by servers on 2026-12-01.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "TraceWriteTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>
#include <QtCore/QUrl>
#include <QtTest/QtTest>

#include <DependencyManager.h>
#include <Trace.h>

QTEST_MAIN(TraceWriteTests)
Q_LOGGING_CATEGORY(trace_write_test, "trace.write.test")

namespace {

struct Event {
    QString name;
    tracing::EventType type;
    qint64 timestamp;
    QString id;
    QVariantMap args;
};

// Events with no web address that has a user name, a query or a fragment, but with everything near it: a '?', '#'
// and '@' outside an address, addresses without those parts (as text and as QUrl, one with an encoded space), a
// Windows path, numbers, a nested map and a list; and text that isn't itself an address (an address inside a
// sentence is left as written: the tracer's address arguments are whole addresses)
QList<Event> eventsWithoutPrivateParts() {
    return {
        { "Resource:Texture", tracing::AsyncNestableStart, 1000, "17",
          { { "url", "https://files.example/u/a%20b.fbx" }, { "activeURL", QUrl("https://files.example/u/a%20b.fbx") } } },
        { "what? now", tracing::DurationBegin, 1001, "", {} },
        { "what? now", tracing::DurationEnd, 1002, "", {} },
        { "counter", tracing::Counter, 1003, "#3",
          { { "i", 42 }, { "f", 0.25 }, { "b", true }, { "who", "someone@example" }, { "path", "C:/folder/x?y" },
            { "mail", "mailto:someone@example.org" } } },
        { "nested", tracing::Instant, 1004, "",
          { { "map", QVariantMap { { "n", 1 }, { "s", "plain" } } }, { "list", QStringList { "a", "b?" } },
            { "values", QVariantList { 1, "two", QUrl("atp:/abc.fbx") } } } },
        { "ModelResource::downloadFinished", tracing::AsyncNestableEnd, 1005, "https://files.example/m.fbx", {} },
        // names and notes QUrl would give a scheme to: not addresses (performance 17:15 12-01)
        { "Script::evaluate #2", tracing::DurationBegin, 1006, "",
          { { "note", "error: what?" }, { "who", "note: a@b" }, { "drive", "C://folder/x?y" },
            { "inside", "see https://files.example/a.fbx?k=1" } } },
        { "Script::evaluate #2", tracing::DurationEnd, 1007, "", {} },
        // an asset-server address as text has no '://': left as written (its query carries nothing private)
        { "asset", tracing::Instant, 1008, "", { { "url", "atp:/abc.fbx?v=2" } } },
    };
}

void record(const QSharedPointer<tracing::Tracer>& tracer, const QList<Event>& events) {
    for (const Event& event : events) {
        tracer->traceEvent(trace_write_test(), event.name, event.type, event.timestamp, event.id, event.args);
    }
}

// The writer's output as it was made before addresses were looked at: TraceEvent::writeJson's own lines, copied
QByteArray writtenAsBefore(const QList<Event>& events) {
    const qint64 processID = QCoreApplication::applicationPid();
    const qint64 threadID = int64_t(QThread::currentThreadId());
    QByteArray data = "[\n";
    bool first = true;
    for (const Event& event : events) {
        QJsonObject ev {
            { "name", QJsonValue(event.name) },
            { "cat", trace_write_test().categoryName() },
            { "ph", QString(QLatin1Char(event.type)) },
            { "ts", event.timestamp },
            { "pid", processID },
            { "tid", threadID }
        };
        if (!event.id.isEmpty()) {
            ev["id"] = event.id;
        }
        if (!event.args.empty()) {
            ev["args"] = QJsonObject::fromVariantMap(event.args);
        }
        if (!first) {
            data += ",\n";
        }
        first = false;
        data += QJsonDocument(ev).toJson(QJsonDocument::Compact);
    }
    data += "\n]";
    return data;
}

} // namespace

void TraceWriteTests::aTraceWithoutAddressesIsWrittenAsBefore() {
    auto tracer = DependencyManager::set<tracing::Tracer>();
    tracer->startTracing();
    const QList<Event> events = eventsWithoutPrivateParts();
    record(tracer, events);
    tracer->stopTracing();
    const QByteArray written = tracer->toJson();
    const QByteArray before = writtenAsBefore(events);
    QVERIFY2(written == before, qPrintable("written:\n" + QString::fromUtf8(written) + "\nbefore:\n" +
                                           QString::fromUtf8(before)));
}

void TraceWriteTests::theFileAndTheBytesAreTheSame() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath("trace.json");
    auto tracer = DependencyManager::set<tracing::Tracer>();

    tracer->startTracing();
    record(tracer, eventsWithoutPrivateParts());
    tracer->stopTracing();
    tracer->serialize(path);
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray fromTheFile = file.readAll();

    tracer->startTracing();
    record(tracer, eventsWithoutPrivateParts());
    tracer->stopTracing();
    QCOMPARE(tracer->toJson(), fromTheFile);

    // and the events are taken: a second call has none
    QCOMPARE(tracer->toJson(), QByteArray("[\n\n]"));
}

void TraceWriteTests::addressesLoseTheirPrivateParts() {
    auto tracer = DependencyManager::set<tracing::Tracer>();
    tracer->startTracing();
    // as Resource::makeRequest and ModelResource record them, with the key where a private file's link has it
    tracer->traceEvent(trace_write_test(), "Resource:Model", tracing::AsyncNestableStart, 2000, "5",
        { { "url", "https://files.example/u/a.fbx?token=SECRET1" },
          { "activeURL", QUrl("https://files.example/u/a.fbx?token=SECRET2#part") } });
    tracer->traceEvent(trace_write_test(), "ModelResource::downloadFinished", tracing::AsyncNestableStart, 2001,
        "https://files.example/m.fbx?token=SECRET3", { { "url", "https://files.example/m.fbx?token=SECRET3" } });
    tracer->traceEvent(trace_write_test(), "ModelResource::downloadFinished", tracing::AsyncNestableEnd, 2002,
        "https://files.example/m.fbx?token=SECRET3");
    tracer->traceEvent(trace_write_test(), "elsewhere", tracing::Instant, 2003, "",
        { { "login", "https://name:SECRET4@host.example/x.js" },
          { "list", QStringList { "https://host.example/h.fbx?SECRET5", "plain" } },
          { "nested", QVariantMap { { "u", "https://host.example/y.js#SECRET6" } } },
          { "values", QVariantList { QUrl("https://host.example/z.png?SECRET7"), 3, QUrl("atp:/h.fbx?SECRET9") } },
          { "other", "https://files.example/u/a.fbx?token=SECRET8" },
          // QUrl refuses this one (the port): cut by the text, failing closed
          { "refused", "https://user:SECRET10@host.example:99999/x.js?SECRET11#SECRET12" },
          // and as a QUrl value Qt itself calls invalid (security 17:24 12-01): nothing of it may reach the file
          { "refusedValue", QUrl("https://host.example:99999/x.js?SECRET13") } });
    tracer->stopTracing();
    const QByteArray written = tracer->toJson();

    QVERIFY2(!written.contains("SECRET"), written.constData());
    QVERIFY2(!written.contains("name:"), written.constData());
    QVERIFY2(!written.contains("#part"), written.constData());
    const QJsonArray events = QJsonDocument::fromJson(written).array();
    QCOMPARE(events.size(), 4);

    const QRegularExpression HIDDEN { "^(.+) \\[rest hidden, ([0-9a-f]{8})\\]$" };
    auto split = [&](const QString& text, QString& kept, QString& id) {
        const QRegularExpressionMatch match = HIDDEN.match(text);
        kept = match.captured(1);
        id = match.captured(2);
        return match.hasMatch();
    };
    QString kept, id1, id2, id3, idOther;
    const QJsonObject first = events[0].toObject()["args"].toObject();
    QVERIFY(split(first["url"].toString(), kept, id1));
    QCOMPARE(kept, QString("https://files.example/u/a.fbx"));
    QVERIFY(split(first["activeURL"].toString(), kept, id2));
    QCOMPARE(kept, QString("https://files.example/u/a.fbx"));
    QVERIFY(id1 != id2);  // the same path, a different rest: told apart

    // an async pair keyed by an address still pairs
    QVERIFY(split(events[1].toObject()["id"].toString(), kept, id3));
    QCOMPARE(kept, QString("https://files.example/m.fbx"));
    QCOMPARE(events[2].toObject()["id"].toString(), events[1].toObject()["id"].toString());

    const QJsonObject last = events[3].toObject()["args"].toObject();
    QVERIFY(split(last["login"].toString(), kept, id3));
    QCOMPARE(kept, QString("https://host.example/x.js"));
    QVERIFY(split(last["list"].toArray()[0].toString(), kept, id3));
    QCOMPARE(kept, QString("https://host.example/h.fbx"));
    QCOMPARE(last["list"].toArray()[1].toString(), QString("plain"));
    QVERIFY(split(last["nested"].toObject()["u"].toString(), kept, id3));
    QCOMPARE(kept, QString("https://host.example/y.js"));
    QVERIFY(split(last["values"].toArray()[0].toString(), kept, id3));
    QCOMPARE(kept, QString("https://host.example/z.png"));
    QCOMPARE(last["values"].toArray()[1].toInt(), 3);
    QVERIFY(split(last["values"].toArray()[2].toString(), kept, id3));
    QCOMPARE(kept, QString("atp:/h.fbx"));
    QVERIFY(split(last["refused"].toString(), kept, id3));
    QCOMPARE(kept, QString("https://host.example:99999/x.js"));
    // the same path with another key: another id
    QVERIFY(split(last["other"].toString(), kept, idOther));
    QCOMPARE(kept, QString("https://files.example/u/a.fbx"));
    QVERIFY(idOther != id1);
}
