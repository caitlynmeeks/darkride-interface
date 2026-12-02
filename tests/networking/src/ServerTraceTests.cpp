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

#ifdef Q_OS_WIN
#include <windows.h>
#include <sddl.h>
#include <aclapi.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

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

// What a folder holds whose name starts with a prefix (".darkride-trace-" for the start check's test files)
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

QByteArray readAllOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The rights a file or folder really has, read from the system (not Qt's permissions, which Windows only emulates),
// as text for a failure message; and whether only this program's account may open it, and for reading and writing.
#ifdef Q_OS_WIN

// This program's account (read here on its own, apart from the product's code)
QByteArray thisAccount() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return QByteArray();
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    QByteArray user(int(size), 0);
    const bool read = size > 0 && GetTokenInformation(token, TokenUser, user.data(), size, &size);
    CloseHandle(token);
    return read ? user : QByteArray();
}

PSID thisAccountSid(QByteArray& user) {
    user = thisAccount();
    return user.isEmpty() ? nullptr : reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;
}

QString thisAccountText() {
    QByteArray user;
    const PSID sid = thisAccountSid(user);
    LPWSTR text = nullptr;
    if (!sid || !ConvertSidToStringSidW(sid, &text)) {
        return QString();
    }
    const QString account = QString::fromWCharArray(text);
    LocalFree(text);
    return account;
}

LPCWSTR nativeName(const QString& path, QString& holder) {
    holder = QDir::toNativeSeparators(path);
    return reinterpret_cast<LPCWSTR>(holder.utf16());
}

// A folder made with the rights an SDDL text gives: the way to make one Windows really refuses, or really shares
bool makeFolderWithRights(const QString& path, const QString& rights) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(reinterpret_cast<LPCWSTR>(rights.utf16()),
                                                              SDDL_REVISION_1, &descriptor, nullptr)) {
        return false;
    }
    SECURITY_ATTRIBUTES attributes { sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE };
    QString holder;
    const bool made = CreateDirectoryW(nativeName(path, holder), &attributes) != FALSE;
    LocalFree(descriptor);
    return made;
}

bool setRights(const QString& path, const QString& rights) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(reinterpret_cast<LPCWSTR>(rights.utf16()),
                                                              SDDL_REVISION_1, &descriptor, nullptr)) {
        return false;
    }
    QString holder;
    const bool set = SetFileSecurityW(nativeName(path, holder), DACL_SECURITY_INFORMATION, descriptor) != FALSE;
    LocalFree(descriptor);
    return set;
}

bool onlyThisAccountMayOpen(const QString& path, QString& rights) {
    PACL list = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    QString holder;
    if (GetNamedSecurityInfoW(nativeName(path, holder), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                              &list, nullptr, &descriptor) != ERROR_SUCCESS) {
        rights = "unreadable";
        return false;
    }
    LPWSTR text = nullptr;
    if (ConvertSecurityDescriptorToStringSecurityDescriptorW(descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION,
                                                             &text, nullptr)) {
        rights = QString::fromWCharArray(text);
        LocalFree(text);
    }
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    GetSecurityDescriptorControl(descriptor, &control, &revision);
    QByteArray user;
    const PSID me = thisAccountSid(user);
    // no list at all would let everyone in; a protected list holding one entry, not inherited, allowing this account
    bool only = me && list && (control & SE_DACL_PROTECTED) && list->AceCount == 1;
    void* entry = nullptr;
    if (only && GetAce(list, 0, &entry)) {
        const ACE_HEADER* header = static_cast<ACE_HEADER*>(entry);
        const ACCESS_ALLOWED_ACE* allowed = static_cast<ACCESS_ALLOWED_ACE*>(entry);
        const DWORD readWrite = FILE_GENERIC_READ | FILE_GENERIC_WRITE;
        only = header->AceType == ACCESS_ALLOWED_ACE_TYPE && !(header->AceFlags & INHERITED_ACE) &&
               EqualSid(const_cast<DWORD*>(&allowed->SidStart), me) && (allowed->Mask & readWrite) == readWrite;
    } else {
        only = false;
    }
    LocalFree(descriptor);
    return only;
}

#else

bool onlyThisAccountMayOpen(const QString& path, QString& rights) {
    struct stat info;
    if (::lstat(QFile::encodeName(path).constData(), &info) != 0) {
        rights = "unreadable";
        return false;
    }
    rights = "mode " + QString::number(info.st_mode & 07777, 8) + ", owner " + QString::number(info.st_uid);
    return S_ISREG(info.st_mode) && (info.st_mode & 07777) == 0600 && info.st_uid == ::geteuid();
}

#endif

// Starts a trace into <path> as a domain server does, records one event, and writes it; returns the file written
QString traceInto(const QString& path) {
    QString whyNot;
    if (!readArguments({ "--traceFile", path, "--traceSeconds", "5" }, whyNot)) {
        qWarning() << "refused:" << whyNot;
        return QString();
    }
    server_trace::start("domain-server");
    tracing::traceEvent(trace_app(), "server-trace-test", tracing::DurationBegin);
    tracing::traceEvent(trace_app(), "server-trace-test", tracing::DurationEnd);
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression("^Trace written: "));
    server_trace::writeNow();
    return server_trace::fileNameFor(path, "domain-server", QCoreApplication::applicationPid());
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
    const QString readonly = inFolder("readonly");
    // a folder this program can read and list but not write in, made the way each system really refuses
#ifdef Q_OS_WIN
    const QString account = thisAccountText();
    QVERIFY(!account.isEmpty());
    // read + list + traverse only (FILE_GENERIC_READ | FILE_GENERIC_EXECUTE), nothing inherited
    QVERIFY(makeFolderWithRights(readonly, "D:P(A;OICI;0x1200a9;;;" + account + ")"));
#else
    if (::geteuid() == 0) {
        QSKIP("running as root: a folder's mode doesn't stop root writing in it");
    }
    QVERIFY(QDir(folder->path()).mkdir("readonly"));
    QVERIFY(QFile::setPermissions(readonly, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
#endif
    QString whyNot;
    const bool read = readArguments({ "--traceFile", readonly + "/lap", "--traceSeconds", "5" }, whyNot);
    const QStringList left = QDir(readonly).entryList(QDir::AllEntries | QDir::Hidden | QDir::System |
                                                      QDir::NoDotAndDotDot);
#ifdef Q_OS_WIN
    QVERIFY(setRights(readonly, "D:(A;OICI;FA;;;" + account + ")"));
#else
    QFile::setPermissions(readonly, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#endif
    QVERIFY(!read);  // refused at the start, before any trace
    QVERIFY2(whyNot.contains("can't write"), qPrintable(whyNot));
    QVERIFY2(whyNot.contains("a test file can't be made there"), qPrintable(whyNot));
    QVERIFY(!server_trace::asked());
    QVERIFY2(left.isEmpty(), qPrintable(left.join(", ")));
    QVERIFY(QDir(readonly).removeRecursively());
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
    QString rights;
    QVERIFY2(onlyThisAccountMayOpen(target, rights), qPrintable(rights));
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
    const QByteArray written = readAllOf(target);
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

void ServerTraceTests::theStartCheckLeavesNothing() {
    const QStringList before = QDir(folder->path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::System |
                                                              QDir::NoDotAndDotDot);
    QString whyNot;
    for (int i = 0; i < 3; ++i) {  // a domain server, a monitor and its child each check at their start
        server_trace::resetForTests();
        QVERIFY2(readArguments({ "--traceFile", inFolder("leaves"), "--traceSeconds", "5" }, whyNot), qPrintable(whyNot));
    }
    const QStringList after = QDir(folder->path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::System |
                                                             QDir::NoDotAndDotDot);
    QCOMPARE(after, before);
}

void ServerTraceTests::aTraceInASharedFolderIsStillPrivate() {
    // a folder everyone may read and write in, and a file made there the ordinary way: open to everyone too
    const QString shared = inFolder("shared");
    QString rights;
#ifdef Q_OS_WIN
    const QString account = thisAccountText();
    QVERIFY(!account.isEmpty());
    // this account and Everyone (WD), full control, handed down to what is made inside
    QVERIFY(makeFolderWithRights(shared, "D:P(A;OICI;FA;;;" + account + ")(A;OICI;FA;;;WD)"));
    QFile ordinary(shared + "/ordinary");
    QVERIFY(ordinary.open(QIODevice::WriteOnly));
    ordinary.close();
    QVERIFY2(!onlyThisAccountMayOpen(shared + "/ordinary", rights), qPrintable(rights));
    QVERIFY2(rights.contains(";WD)"), qPrintable(rights));
    const QString target = traceInto(shared + "/lap");
#else
    QVERIFY(QDir(folder->path()).mkdir("shared"));
    QVERIFY(QFile::setPermissions(shared, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                  QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                                  QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther));
    const mode_t umaskBefore = ::umask(0);  // nothing taken away from what a program asks for
    QFile ordinary(shared + "/ordinary");
    const bool madeOrdinary = ordinary.open(QIODevice::WriteOnly);
    ordinary.close();
    const QString target = traceInto(shared + "/lap");
    ::umask(umaskBefore);
    QVERIFY(madeOrdinary);
    QVERIFY2(!onlyThisAccountMayOpen(shared + "/ordinary", rights), qPrintable(rights));
#endif
    QVERIFY2(QFile::exists(target), qPrintable(target));
    QVERIFY2(onlyThisAccountMayOpen(target, rights), qPrintable(rights));
    QVERIFY(!readTrace(target).isEmpty());
    QVERIFY(QDir(shared).removeRecursively());
}

void ServerTraceTests::aLinkAtTheTargetIsNeitherFollowedNorReplaced() {
#ifdef Q_OS_WIN
    QSKIP("a real link on Windows needs a right test accounts don't have (QFile::link makes a shortcut file, which "
          "theWriteNeverReplacesAFile covers)");
#else
    QString whyNot;
    const QString path = inFolder("lap3");
    QVERIFY(readArguments({ "--traceFile", path, "--traceSeconds", "5" }, whyNot));
    server_trace::start("domain-server");

    // a link appears at the target, pointing at a file that isn't there yet
    const QString target = server_trace::fileNameFor(path, "domain-server", QCoreApplication::applicationPid());
    const QString pointedAt = inFolder("pointed-at");
    QVERIFY(QFile::link(pointedAt, target));

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^Trace NOT written to .*lap3\\.domain-server\\.[0-9]+\\.json\\.gz \\(tracing has ended\\): something is already there$"));
    server_trace::writeNow();
    QVERIFY(QFileInfo(target).isSymLink());
    QCOMPARE(QFileInfo(target).symLinkTarget(), QFileInfo(pointedAt).absoluteFilePath());
    QVERIFY(!QFileInfo::exists(pointedAt));
    QVERIFY(QFile::remove(target));
#endif
}

void ServerTraceTests::aWrittenTraceHidesWhereKeysLive() {
    QString whyNot;
    const QString path = inFolder("keys");
    QVERIFY(readArguments({ "--traceFile", path, "--traceSeconds", "5" }, whyNot));
    server_trace::start("entity-script-server");
    // as Resource::makeRequest records a fetch, with the key where a private file's link has it
    tracing::traceEvent(trace_app(), "Resource:Script", tracing::AsyncNestableStart, "9",
        { { "url", "https://files.example/u/a.js?token=SECRETKEY" },
          { "activeURL", QUrl("https://files.example/u/a.js?token=SECRETKEY") } });
    tracing::traceEvent(trace_app(), "Resource:Script", tracing::AsyncNestableEnd, "9");
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression("^Trace written: "));
    server_trace::writeNow();

    const QString target = server_trace::fileNameFor(path, "entity-script-server", QCoreApplication::applicationPid());
    QByteArray json;
    QVERIFY(gunzip(readAllOf(target), json));
    QVERIFY2(!json.contains("SECRETKEY"), json.constData());
    QJsonObject args;
    for (const QJsonValue& event : QJsonDocument::fromJson(json).array()) {
        if (event.toObject()["name"].toString() == "Resource:Script" && event.toObject()["ph"].toString() == "b") {
            args = event.toObject()["args"].toObject();
        }
    }
    QVERIFY2(args["url"].toString().startsWith("https://files.example/u/a.js [rest hidden, "),
             qPrintable(args["url"].toString()));
    QVERIFY2(args["activeURL"].toString().startsWith("https://files.example/u/a.js [rest hidden, "),
             qPrintable(args["activeURL"].toString()));
}

// Only when a test kit names folders in SERVER_TRACE_TESTS_KEEP_IN (separated by ';'): a trace is written into each
// and LEFT there, with its rights printed, so a reader outside this program (icacls, ls -l) can check them too. The kit
// makes the folders and removes them after.
void ServerTraceTests::tracesKeptForAnOutsideReader() {
    const QString folders = qEnvironmentVariable("SERVER_TRACE_TESTS_KEEP_IN");
    if (folders.isEmpty()) {
        QSKIP("no SERVER_TRACE_TESTS_KEEP_IN: nothing to keep");
    }
    for (const QString& keepIn : folders.split(';', Qt::SkipEmptyParts)) {
        server_trace::resetForTests();
        const QString target = traceInto(QDir::fromNativeSeparators(keepIn) + "/kept");
        QVERIFY2(QFile::exists(target), qPrintable(keepIn));
        QString rights;
        const bool only = onlyThisAccountMayOpen(target, rights);
        qInfo().noquote() << "kept:" << QDir::toNativeSeparators(target) << "rights:" << rights;
        QVERIFY2(only, qPrintable(rights));
    }
}
