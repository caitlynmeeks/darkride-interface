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

#include <algorithm>
#include <atomic>
#include <chrono>

#include <QtCore/QCommandLineParser>
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRandomGenerator>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#include <sddl.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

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

// What making a new private file came to; the reason, when there is one, is the system's own words
enum class Made { Written, AlreadyThere, NotMade, NotWritten };

#ifdef Q_OS_WIN

// The account this program runs as, in its string form ("S-1-5-21-..."): the one entry in a trace's rights. (Not
// the token's default owner, which for a program run as administrator is the Administrators group.)
QString thisAccount() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return QString();
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    QByteArray user(int(size), 0);
    QString account;
    LPWSTR text = nullptr;
    if (size > 0 && GetTokenInformation(token, TokenUser, user.data(), size, &size) &&
        ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &text)) {
        account = QString::fromWCharArray(text);
        LocalFree(text);
    }
    CloseHandle(token);
    return account;
}

#endif

// Makes <path> as a NEW file that only this program's account may read or write, from the moment it exists, and
// writes <bytes> into it. Anything already at <path> (a file, a folder, a link, whether it points anywhere or not) is
// refused and left as it is; a write that fails part way removes what it made. The rights don't come from the
// folder: on Windows a protected list with one entry (this account), on Mac and Linux mode 0600.
Made makeNewPrivateFile(const QString& path, const QByteArray& bytes, QString& reason) {
#ifdef Q_OS_WIN
    const QString account = thisAccount();
    if (account.isEmpty()) {
        reason = "this program's account couldn't be read, Windows error " + QString::number(GetLastError());
        return Made::NotMade;
    }
    // D:P = a protected list (nothing inherited from the folder); A;;FA = allow everything; the one account
    const QString rights = "D:P(A;;FA;;;" + account + ")";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(reinterpret_cast<LPCWSTR>(rights.utf16()),
                                                              SDDL_REVISION_1, &descriptor, nullptr)) {
        reason = "its rights couldn't be made, Windows error " + QString::number(GetLastError());
        return Made::NotMade;
    }
    SECURITY_ATTRIBUTES attributes { sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE };
    const QString nativePath = QDir::toNativeSeparators(path);
    const LPCWSTR name = reinterpret_cast<LPCWSTR>(nativePath.utf16());
    // CREATE_NEW refuses a name already there; FILE_FLAG_OPEN_REPARSE_POINT makes a link at the name count as that
    // name, never followed
    HANDLE file = CreateFileW(name, GENERIC_WRITE, 0, &attributes, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    const DWORD error = GetLastError();
    LocalFree(descriptor);
    if (file == INVALID_HANDLE_VALUE) {
        if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
            return Made::AlreadyThere;
        }
        reason = "Windows error " + QString::number(error);
        return Made::NotMade;
    }
    bool wrote = true;
    DWORD writeError = 0;
    const char* next = bytes.constData();
    qint64 left = bytes.size();
    while (left > 0) {
        const DWORD chunk = DWORD(std::min<qint64>(left, 1 << 30));
        DWORD written = 0;
        if (!WriteFile(file, next, chunk, &written, nullptr) || written == 0) {
            writeError = GetLastError();
            wrote = false;
            break;
        }
        next += written;
        left -= written;
    }
    if (!CloseHandle(file) && wrote) {
        writeError = GetLastError();
        wrote = false;
    }
    if (!wrote) {
        DeleteFileW(name);
        reason = "Windows error " + QString::number(writeError);
        return Made::NotWritten;
    }
    return Made::Written;
#else
    const QByteArray name = QFile::encodeName(path);
    // O_EXCL refuses a name already there, a link included (never followed)
    const int file = ::open(name.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (file < 0) {
        if (errno == EEXIST) {
            return Made::AlreadyThere;
        }
        reason = QString::fromLocal8Bit(strerror(errno));
        return Made::NotMade;
    }
    // the mode asked for above can only be narrowed by the umask; this makes it exactly owner read + write
    int writeError = ::fchmod(file, S_IRUSR | S_IWUSR) == 0 ? 0 : errno;
    const char* next = bytes.constData();
    qint64 left = bytes.size();
    while (writeError == 0 && left > 0) {
        const ssize_t written = ::write(file, next, size_t(std::min<qint64>(left, 1 << 30)));
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            writeError = written < 0 ? errno : EIO;
            break;
        }
        next += written;
        left -= written;
    }
    if (::close(file) != 0 && writeError == 0) {
        writeError = errno;
    }
    if (writeError != 0) {
        ::unlink(name.constData());
        reason = QString::fromLocal8Bit(strerror(writeError));
        return Made::NotWritten;
    }
    return Made::Written;
#endif
}

// Whether this program can make the trace file in <folder>: it makes an empty one as the write will (new, private to
// this account), under a name nobody else uses, and removes it. A real try, because the rights a folder shows aren't
// the whole answer on every system (on Windows, Qt's check doesn't read them).
bool canMakeAFileIn(const QString& folder, QString& why) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        const QString probe = folder + "/.darkride-trace-probe-" +
            QString::number(QRandomGenerator::global()->generate64(), 16);
        QString reason;
        switch (makeNewPrivateFile(probe, QByteArray(), reason)) {
            case Made::Written:
                if (!QFile::remove(probe)) {
                    why = "a test file made there couldn't be removed again: " + probe;
                    return false;
                }
                return true;
            case Made::AlreadyThere:
                continue;  // another name
            case Made::NotMade:
            case Made::NotWritten:
                why = "a test file can't be made there (" + reason + ")";
                return false;
        }
    }
    why = "no free name for a test file there";
    return false;
}

} // namespace

QList<QCommandLineOption> options() {
    return {
        QCommandLineOption(FILE_OPTION,
            "Trace this server from its start into <path>.<role>.<pid>.json.gz (Chrome trace, opens in Perfetto). A "
            "debugging file only this server's account can read: it holds entity and script names from the markers "
            "and the web addresses this server fetched (their queries hidden); share it with care. Not on a "
            "production world without pm's word: the write stalls this server once. <path> is absolute (forward "
            "slashes), its folder exists, it doesn't. Needs --" + SECONDS_OPTION + ".",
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
    // this covers <path> as given; the file written, <path>.<role>.<pid>.json.gz, is made new by the write, which
    // refuses anything already there (and never writes through a link)
    if (info.exists() || info.isSymLink()) {
        whyNot = "--" + FILE_OPTION + " names something that already exists: " + path;
        return false;
    }
    const QString cantWrite = "--" + FILE_OPTION + "'s folder doesn't exist or this program can't write in it: " +
        info.absolutePath();
    if (!QFileInfo(info.absolutePath()).isDir()) {
        whyNot = cantWrite;
        return false;
    }
    QString why;
    if (!canMakeAFileIn(info.absolutePath(), why)) {
        whyNot = cantWrite + "; " + why;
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

    // The trace stays in memory until it is packed, and the file is made new and private to this account in one
    // step: no copy of it on disk before, none readable by anyone else at any moment, nothing replaced
    QByteArray json = tracer->toJson();
    const int events = json.count("\n{");  // one event a line, each a compact JSON object (TraceEvent::writeJson)

    QByteArray packed;
    if (!gzip(json, packed)) {
        qCWarning(networking).noquote() << notWritten + "it didn't compress";
        return;
    }
    json.clear();
    QString reason;
    switch (makeNewPrivateFile(target, packed, reason)) {
        case Made::Written:
            break;
        case Made::AlreadyThere:
            qCWarning(networking).noquote() << notWritten + "something is already there";
            return;
        case Made::NotMade:
            qCWarning(networking).noquote() << notWritten + "it can't be made (" + reason + ")";
            return;
        case Made::NotWritten:
            qCWarning(networking).noquote() << notWritten + "the write failed, nothing kept (" + reason + ")";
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
