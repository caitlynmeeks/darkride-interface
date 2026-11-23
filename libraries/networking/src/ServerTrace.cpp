//
//  ServerTrace.cpp
//  libraries/networking/src
//
//  Created by servers on 2026-11-23.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ServerTrace.h"

#include <atomic>
#include <chrono>

#include <QtCore/QCommandLineParser>
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>

#include <DependencyManager.h>
#include <Gzip.h>
#include <Profile.h>
#include <Trace.h>

#include "Assignment.h"
#include "NetworkLogging.h"

namespace server_trace {

namespace {

const QString FILE_OPTION = "traceFile";
const QString SECONDS_OPTION = "traceSeconds";

// Everything here runs on the main thread (start at the program's start, the timer, a clean stop); the one write is
// still claimed atomically
struct State {
    QString path;
    int seconds { 0 };
    bool started { false };
    QString role;
    qint64 anchorSteadyUsec { 0 };
    qint64 anchorWallUsec { 0 };
    std::atomic<bool> written { false };
};

State& state() {
    static State instance;
    return instance;
}

} // namespace

QList<QCommandLineOption> options() {
    return {
        QCommandLineOption(FILE_OPTION,
            "Trace this server from its start into <path>.<role>.<pid>.json.gz (Chrome trace, opens in Perfetto). A "
            "debugging file: it holds entity and script names from the markers; don't share it. Not on a production "
            "world without pm's word: the write stalls this server once. <path> is absolute (forward slashes), its "
            "folder exists, it doesn't. Needs --" + SECONDS_OPTION + ".",
            "path"),
        QCommandLineOption(SECONDS_OPTION,
            "Write the trace this many seconds after the start (1-" + QString::number(MAX_SECONDS) +
            "), or at a clean stop if that comes first.",
            "seconds")
    };
}

bool check(const QString& path, const QString& seconds, QString& whyNot) {
    if (path.isEmpty() && seconds.isEmpty()) {
        return true;
    }
    if (path.isEmpty() || seconds.isEmpty()) {
        whyNot = "--" + FILE_OPTION + " and --" + SECONDS_OPTION + " go together: give both or neither";
        return false;
    }

    static const QRegularExpression WHOLE_NUMBER { QRegularExpression::anchoredPattern("[0-9]{1,4}") };
    const int value = WHOLE_NUMBER.match(seconds).hasMatch() ? seconds.toInt() : 0;
    if (value < 1 || value > MAX_SECONDS) {
        whyNot = "--" + SECONDS_OPTION + " takes a whole number of seconds from 1 to " + QString::number(MAX_SECONDS);
        return false;
    }

    // absolute and already in its plainest form: no "..", "." or doubled slashes, no trailing slash
    if (!QDir::isAbsolutePath(path) || QDir::cleanPath(path) != path) {
        whyNot = "--" + FILE_OPTION + " takes an absolute path in its plain form (no '..', '.' or '//')";
        return false;
    }
    const QFileInfo info(path);
    static const QRegularExpression PLAIN_NAME { QRegularExpression::anchoredPattern("[A-Za-z0-9][A-Za-z0-9._-]{0,99}") };
    if (!PLAIN_NAME.match(info.fileName()).hasMatch()) {
        whyNot = "--" + FILE_OPTION + "'s file name takes letters, digits, '.', '_' and '-' only (at most 100)";
        return false;
    }
    // this covers <path> as given; the file written, <path>.<role>.<pid>.json.gz, is kept from replacing anything
    // by the write's rename, which refuses a target already there (and never writes through a link)
    if (info.exists() || info.isSymLink()) {
        whyNot = "--" + FILE_OPTION + " names something that already exists: " + path;
        return false;
    }
    const QFileInfo folder(info.absolutePath());
    if (!folder.isDir() || !folder.isWritable()) {
        whyNot = "--" + FILE_OPTION + "'s folder doesn't exist or this program can't write in it: " + info.absolutePath();
        return false;
    }
    return true;
}

bool read(const QCommandLineParser& parser, QString& whyNot) {
    const QString path = parser.isSet(FILE_OPTION) ? parser.value(FILE_OPTION) : QString();
    const QString seconds = parser.isSet(SECONDS_OPTION) ? parser.value(SECONDS_OPTION) : QString();
    if (parser.isSet(FILE_OPTION) && path.isEmpty()) {
        whyNot = "--" + FILE_OPTION + " was given an empty path";
        return false;
    }
    if (!check(path, seconds, whyNot)) {
        return false;
    }
    state().path = path;
    state().seconds = path.isEmpty() ? 0 : seconds.toInt();
    return true;
}

bool asked() {
    return !state().path.isEmpty();
}

QStringList childArguments() {
    if (!asked()) {
        return {};
    }
    return { "--" + FILE_OPTION, state().path, "--" + SECONDS_OPTION, QString::number(state().seconds) };
}

QString roleForAssignmentType(int type) {
    switch (type) {
        case Assignment::AudioMixerType: return "audio-mixer";
        case Assignment::AvatarMixerType: return "avatar-mixer";
        case Assignment::AgentType: return "agent";
        case Assignment::AssetServerType: return "asset-server";
        case Assignment::MessagesMixerType: return "messages-mixer";
        case Assignment::EntityScriptServerType: return "entity-script-server";
        case Assignment::EntityServerType: return "entity-server";
        case Assignment::PhysicsServerType: return "physics";
        default: return "assignment-client";
    }
}

QString fileNameFor(const QString& path, const QString& role, qint64 pid) {
    return path + "." + role + "." + QString::number(pid) + ".json.gz";
}

void setRole(const QString& role) {
    state().role = role;
}

void start(const QString& role) {
    State& s = state();
    if (!asked() || s.started) {
        return;
    }
    s.started = true;
    if (!DependencyManager::isSet<tracing::Tracer>()) {
        qCWarning(networking) << "Trace asked for, but this program has no tracer: no trace";
        return;
    }
    if (s.role.isEmpty()) {
        s.role = role;
    }

    // the one moment both clocks are read: a trace from another machine lines up by it (written with the file)
    s.anchorSteadyUsec = tracing::Tracer::now();
    s.anchorWallUsec = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    DependencyManager::get<tracing::Tracer>()->startTracing();
    PROFILE_SET_THREAD_NAME("main");
    QTimer::singleShot(s.seconds * 1000, QCoreApplication::instance(), [] { writeNow(); });
    qCInfo(networking).noquote() << "Tracing from the start; the trace is written in" << s.seconds
        << "s or at a clean stop, to" << fileNameFor(s.path, "<role>", QCoreApplication::applicationPid());
}

void writeNow() {
    State& s = state();
    if (!s.started || !DependencyManager::isSet<tracing::Tracer>() || s.written.exchange(true)) {
        return;
    }
    QElapsedTimer took;
    took.start();
    auto tracer = DependencyManager::get<tracing::Tracer>();
    tracer->stopTracing();  // first: the write's own time isn't in the trace

    const QString role = s.role.isEmpty() ? QString("assignment-client") : s.role;
    const qint64 pid = QCoreApplication::applicationPid();
    // metadata events are kept apart from the others and written with them (Trace.cpp)
    tracing::traceEvent(trace_metadata(), "process_name", tracing::Metadata, "", { { "name", role } });
    tracing::traceEvent(trace_metadata(), s.anchorSteadyUsec, "darkride_clock_anchor", tracing::Metadata, "",
        { { "steady_us", s.anchorSteadyUsec }, { "wall_us", s.anchorWallUsec }, { "role", role }, { "pid", pid } });

    const QString target = fileNameFor(s.path, role, pid);
    const QString notWritten = "Trace NOT written to " + target + " (tracing has ended): ";

    // The tracer's own write deletes a file already at its path and makes missing folders (FileUtils::canCreateFile),
    // so it only ever writes inside a fresh private folder beside the target; the file then moves to the target by a
    // rename that refuses one already there.
    QTemporaryDir folder(QFileInfo(target).absolutePath() + "/.darkride-trace-XXXXXX");
    if (!folder.isValid()) {
        qCWarning(networking).noquote() << notWritten + "no private folder beside it (" + folder.errorString() + ")";
        return;
    }
    const QString plainPath = folder.filePath("trace.json");
    tracer->serialize(plainPath);
    QFile plainFile(plainPath);
    if (!plainFile.open(QIODevice::ReadOnly)) {
        qCWarning(networking).noquote() << notWritten + "the tracer wrote nothing";
        return;
    }
    QByteArray json = plainFile.readAll();
    plainFile.close();
    const int events = json.count("\n{");  // one event a line, each a compact JSON object (TraceEvent::writeJson)

    QByteArray packed;
    if (!gzip(json, packed)) {
        qCWarning(networking).noquote() << notWritten + "it didn't compress";
        return;
    }
    json.clear();
    const QString packedPath = folder.filePath("trace.json.gz");
    QFile packedFile(packedPath);
    if (!packedFile.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        packedFile.write(packed) != packed.size()) {
        qCWarning(networking).noquote() << notWritten + "the private copy couldn't be written";
        return;
    }
    packedFile.close();
    QFile::setPermissions(packedPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (!QFile::rename(packedPath, target)) {
        qCWarning(networking).noquote() << notWritten + "something is already there, or it can't be made";
        return;
    }
    // the program runs on untraced: nobody should read the seconds after this as covered
    qCInfo(networking).noquote() << "Trace written:" << target << "-" << packed.size() << "bytes," << events
        << "events, written in" << took.elapsed() << "ms; tracing has ENDED, this server runs on untraced";
}

void resetForTests() {
    State& s = state();
    s.path.clear();
    s.seconds = 0;
    s.started = false;
    s.role.clear();
    s.anchorSteadyUsec = 0;
    s.anchorWallUsec = 0;
    s.written = false;
}

} // namespace server_trace
