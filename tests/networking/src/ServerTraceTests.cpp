//
//  ServerTraceTests.cpp
//  tests/networking/src
//
//  Created by servers on 2026-11-23.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ServerTraceTests.h"

#include <QtCore/QCommandLineParser>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>

#include <DependencyManager.h>
#include <Gzip.h>
#include <Profile.h>
#include <ServerTrace.h>
#include <Trace.h>

QTEST_MAIN(ServerTraceTests)

namespace {

QTemporaryDir* folder = nullptr;

QString inFolder(const QString& name) {
    return folder->path() + "/" + name;
}

// The two options as a server's command line gives them
bool readArguments(const QStringList& arguments, QString& whyNot) {
    QCommandLineParser parser;
    for (const QCommandLineOption& option : server_trace::options()) {
        parser.addOption(option);
    }
    if (!parser.parse(QStringList { "server" } + arguments)) {
        whyNot = parser.errorText();
        return false;
    }
    return server_trace::read(parser, whyNot);
}

// What a folder holds whose name starts with a prefix (".darkride-trace-" for the private write folders)
QStringList entriesStartingWith(const QString& prefix) {
    return QDir(folder->path()).entryList({ prefix + "*" }, QDir::AllEntries | QDir::Hidden | QDir::System |
                                          QDir::NoDotAndDotDot);
}

QJsonArray readTrace(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QByteArray json;
    if (!gunzip(file.readAll(), json)) {
        return {};
    }
    return QJsonDocument::fromJson(json).array();
}

QJsonObject lastEventNamed(const QJsonArray& events, const QString& name) {
    QJsonObject found;
    for (const QJsonValue& event : events) {
        if (event.toObject()["name"].toString() == name) {
            found = event.toObject();
        }
    }
    return found;
}

auto tracer() {
    return DependencyManager::get<tracing::Tracer>();
}

} // namespace

void ServerTraceTests::initTestCase() {
    folder = new QTemporaryDir();
    QVERIFY(folder->isValid());
    DependencyManager::set<tracing::Tracer>();
}

void ServerTraceTests::init() {
    server_trace::resetForTests();
    if (tracer()->isEnabled()) {
        tracer()->stopTracing();
    }
}

void ServerTraceTests::wrongOptions_data() {
    QTest::addColumn<QStringList>("arguments");
    QTest::addColumn<QString>("why");

    const QString good = inFolder("lap");
    QTest::newRow("a file, no seconds") << QStringList { "--traceFile", good } << "go together";
    QTest::newRow("seconds, no file") << QStringList { "--traceSeconds", "5" } << "go together";
    for (const QString& seconds : QStringList { "0", "901", "abc", "-1", "+5", "5.0", " 5", "99999" }) {
        QTest::newRow(qPrintable("seconds '" + seconds + "'")) << QStringList { "--traceFile", good, "--traceSeconds",
                                                                                 seconds } << "whole number";
    }
    // refused, by the parser or by read(): any reason
    QTest::newRow("an empty path") << QStringList { "--traceFile=", "--traceSeconds", "5" } << "";
    QTest::newRow("a relative path") << QStringList { "--traceFile", "lap", "--traceSeconds", "5" } << "absolute";
    QTest::newRow("..") << QStringList { "--traceFile", inFolder("x/../lap"), "--traceSeconds", "5" } << "plain form";
    QTest::newRow("//") << QStringList { "--traceFile", folder->path() + "//lap", "--traceSeconds", "5" } << "plain form";
    QTest::newRow("/./") << QStringList { "--traceFile", inFolder("./lap"), "--traceSeconds", "5" } << "plain form";
    QTest::newRow("a trailing slash") << QStringList { "--traceFile", inFolder("lap/"), "--traceSeconds", "5" }
                                      << "plain form";
    QTest::newRow("a space in the name") << QStringList { "--traceFile", inFolder("my lap"), "--traceSeconds", "5" }
                                         << "letters, digits";
    QTest::newRow("a name starting with '.'") << QStringList { "--traceFile", inFolder(".lap"), "--traceSeconds", "5" }
                                              << "letters, digits";
    QTest::newRow("a name of 101") << QStringList { "--traceFile", inFolder(QString(101, 'a')), "--traceSeconds", "5" }
                                   << "letters, digits";
    QTest::newRow("a folder that isn't there") << QStringList { "--traceFile", inFolder("nope/lap"), "--traceSeconds", "5" }
                                               << "folder doesn't exist";
}

void ServerTraceTests::wrongOptions() {
    QFETCH(QStringList, arguments);
    QFETCH(QString, why);
    QString whyNot;
    QVERIFY(!readArguments(arguments, whyNot));
    QVERIFY2(whyNot.contains(why), qPrintable(whyNot));
    QVERIFY(!server_trace::asked());
}

void ServerTraceTests::neitherOptionIsNoTrace() {
    QString whyNot;
    QVERIFY(readArguments({}, whyNot));
    QVERIFY(!server_trace::asked());
    QVERIFY(server_trace::childArguments().isEmpty());

    QVERIFY(readArguments({ "--traceFile", inFolder("lap"), "--traceSeconds", "900" }, whyNot));
    QVERIFY(server_trace::asked());
}

void ServerTraceTests::anExistingPathIsRefused() {
    QFile existing(inFolder("exists"));
    QVERIFY(existing.open(QIODevice::WriteOnly));
    existing.close();
    QString whyNot;
    QVERIFY(!readArguments({ "--traceFile", inFolder("exists"), "--traceSeconds", "5" }, whyNot));
    QVERIFY2(whyNot.contains("already exists"), qPrintable(whyNot));

    // a link to nothing is something already there too
    QVERIFY(QFile::link(inFolder("nowhere"), inFolder("dangling")));
    QVERIFY(!readArguments({ "--traceFile", inFolder("dangling"), "--traceSeconds", "5" }, whyNot));
    QVERIFY2(whyNot.contains("already exists"), qPrintable(whyNot));
}

void ServerTraceTests::anUnwritableFolderIsRefused() {
    QVERIFY(QDir(folder->path()).mkdir("readonly"));
    const QString readonly = inFolder("readonly");
    QVERIFY(QFile::setPermissions(readonly, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    QString whyNot;
    const bool read = readArguments({ "--traceFile", readonly + "/lap", "--traceSeconds", "5" }, whyNot);
    QFile::setPermissions(readonly, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QVERIFY(!read);
    QVERIFY2(whyNot.contains("can't write"), qPrintable(whyNot));
}

void ServerTraceTests::rolesAndFileNames() {
    const QStringList roles { "audio-mixer", "avatar-mixer", "agent", "asset-server", "messages-mixer",
                              "entity-script-server", "entity-server", "physics" };
    for (int type = 0; type < roles.size(); ++type) {
        QCOMPARE(server_trace::roleForAssignmentType(type), roles[type]);
    }
    QCOMPARE(server_trace::roleForAssignmentType(8), QString("assignment-client"));
    QCOMPARE(server_trace::roleForAssignmentType(255), QString("assignment-client"));
    QCOMPARE(server_trace::fileNameFor("/t/lap", "entity-server", 42), QString("/t/lap.entity-server.42.json.gz"));
}

void ServerTraceTests::childArgumentsPassTheOptionOn() {
    QString whyNot;
    const QString path = inFolder("lap");
    QVERIFY(readArguments({ "--traceFile", path, "--traceSeconds", "7" }, whyNot));
    QCOMPARE(server_trace::childArguments(), (QStringList { "--traceFile", path, "--traceSeconds", "7" }));
    // and a child reads them back as given
    server_trace::resetForTests();
    QVERIFY(readArguments(QStringList { "--traceFile", path, "--traceSeconds", "7" }, whyNot));
    QVERIFY(server_trace::asked());
}

void ServerTraceTests::notAskedStartsNothing() {
    server_trace::start("domain-server");
    QVERIFY(!tracer()->isEnabled());
    server_trace::writeNow();
    QVERIFY(entriesStartingWith("lap").isEmpty());
    QVERIFY(entriesStartingWith(".darkride-trace-").isEmpty());
}

void ServerTraceTests::theWriteHoldsTheTraceAndItsLabels() {
    QString whyNot;
    const QString path = inFolder("lap");
    QVERIFY(readArguments({ "--traceFile", path, "--traceSeconds", "5" }, whyNot));
    const qint64 wallBefore = QDateTime::currentMSecsSinceEpoch() * 1000;
    server_trace::start("assignment-client");
    QVERIFY(tracer()->isEnabled());

    tracing::traceEvent(trace_app(), "server-trace-test", tracing::DurationBegin);
    tracing::traceEvent(trace_app(), "server-trace-test", tracing::DurationEnd);
    server_trace::setRole(server_trace::roleForAssignmentType(6));  // the assignment it took: entity-server

    // the write says so, with its size, events and time (the test fails if the line doesn't come)
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression("^Trace written: .*lap\\.entity-server\\.[0-9]+\\.json\\.gz - [0-9]+ bytes, [0-9]+ events, written in [0-9]+ ms; tracing has ENDED, this server runs on untraced$"));
    server_trace::writeNow();
    QVERIFY(!tracer()->isEnabled());  // stopped by the write

    const qint64 pid = QCoreApplication::applicationPid();
    const QString target = server_trace::fileNameFor(path, "entity-server", pid);
    QVERIFY2(QFile::exists(target), qPrintable(target));
    const QFileDevice::Permissions others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                                            QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther |
                                            QFileDevice::ExeOwner;
    const QFileDevice::Permissions permissions = QFile::permissions(target);
    QVERIFY(permissions & QFileDevice::ReadOwner);
    QVERIFY(permissions & QFileDevice::WriteOwner);
    QVERIFY(!(permissions & others));
    QVERIFY(entriesStartingWith(".darkride-trace-").isEmpty());

    const QJsonArray events = readTrace(target);
    QVERIFY(events.size() >= 4);
    QCOMPARE(lastEventNamed(events, "process_name")["args"].toObject()["name"].toString(), QString("entity-server"));
    QCOMPARE(lastEventNamed(events, "thread_name")["args"].toObject()["name"].toString(), QString("main"));
    const QJsonObject anchor = lastEventNamed(events, "darkride_clock_anchor");
    QCOMPARE(anchor["ph"].toString(), QString("M"));
    const QJsonObject anchorArgs = anchor["args"].toObject();
    QCOMPARE(anchorArgs["role"].toString(), QString("entity-server"));
    QCOMPARE((qint64)anchorArgs["pid"].toDouble(), pid);
    QVERIFY(anchorArgs["steady_us"].toDouble() > 0);
    const qint64 wall = (qint64)anchorArgs["wall_us"].toDouble();
    QVERIFY(wall >= wallBefore - 1000000 && wall <= wallBefore + 60000000);
    int begins = 0;
    int ends = 0;
    for (const QJsonValue& event : events) {
        const QJsonObject object = event.toObject();
        if (object["name"].toString() == "server-trace-test") {
            begins += object["ph"].toString() == "B";
            ends += object["ph"].toString() == "E";
        }
    }
    QCOMPARE(begins, 1);
    QCOMPARE(ends, 1);

    // one write a process: a second call (a clean stop after the timer) changes nothing
    const QByteArray written = [&] { QFile f(target); f.open(QIODevice::ReadOnly); return f.readAll(); }();
    server_trace::writeNow();
    QFile again(target);
    QVERIFY(again.open(QIODevice::ReadOnly));
    QCOMPARE(again.readAll(), written);
    QCOMPARE(entriesStartingWith("lap.").size(), 1);
}

void ServerTraceTests::theWriteNeverReplacesAFile() {
    QString whyNot;
    const QString path = inFolder("lap2");
    QVERIFY(readArguments({ "--traceFile", path, "--traceSeconds", "5" }, whyNot));
    server_trace::start("domain-server");
    QVERIFY(tracer()->isEnabled());

    // something appears at the target while the server runs
    const QString target = server_trace::fileNameFor(path, "domain-server", QCoreApplication::applicationPid());
    QFile planted(target);
    QVERIFY(planted.open(QIODevice::WriteOnly));
    planted.write("keep me");
    planted.close();

    // the write is tried and refused (not skipped): the test fails if this warning doesn't come
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^Trace NOT written to .*lap2\\.domain-server\\.[0-9]+\\.json\\.gz \\(tracing has ended\\): something is already there"));
    server_trace::writeNow();
    QFile after(target);
    QVERIFY(after.open(QIODevice::ReadOnly));
    QCOMPARE(after.readAll(), QByteArray("keep me"));
    QVERIFY(entriesStartingWith(".darkride-trace-").isEmpty());
    QCOMPARE(entriesStartingWith("lap2.").size(), 1);
}
