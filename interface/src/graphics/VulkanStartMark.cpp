//
//  VulkanStartMark.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See VulkanStartMark.h. No object with a constructor lives at file scope here: a start that never asks runs
//  nothing of this file.
//
#include "VulkanStartMark.h"

#if DARKRIDE_VULKAN_SETTING

#include <cstring>

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QMetaObject>
#include <QtCore/QStringList>
#include <QtCore/QThread>

#include <BuildInfo.h>
#include <DependencyManager.h>
#include <SettingHandle.h>
#include <SettingManager.h>

#if defined(Q_OS_MACOS)
#include <libproc.h>
#include <sys/proc_info.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

// Beside the tick, under the settings' private group, which no script may write.
// NO HANDLE ON THIS KEY MAY OUTLIVE THE CALL THAT MADE IT (as for the tick, VulkanSetting.cpp: a handle saves its
// own copy again when it ends, so one kept across a clear would store the mark again). Every handle below is a
// local of one function; this file alone names the key.
const char* const MARK_KEY = "private/graphicsVulkanStartMark";

// The stored text: four fields with one separator. Every character of it is a letter, a digit or one of . _ + - |
// so it stands in the settings file exactly as written here (nothing in it is escaped), and the read back from disk
// can look for these bytes.
const char SEPARATOR = '|';
const int FIELDS = 4;
const int MAX_VERSION_CHARACTERS = 40;
const int MAX_STORED_CHARACTERS = 120;       // longer than any mark this file writes: more is not looked into
const qint64 EARLIEST_TIME = 1600000000;     // 2020: before it, not a time this app wrote
const qint64 LATEST_TIME = 4102444800;       // 2100
const qint64 LARGEST_PROCESS_ID = 0x7fffffff;

const char* const STAGE_WORDS[] = { "probe", "view", "frame" };

bool plainVersionText(const QString& text) {
    if (text.isEmpty() || text.size() > MAX_VERSION_CHARACTERS) {
        return false;
    }
    for (const QChar character : text) {
        const ushort code = character.unicode();
        const bool plain = (code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')
            || code == '.' || code == '_' || code == '+' || code == '-';
        if (!plain) {
            return false;
        }
    }
    return true;
}

// a whole number written with digits only (no sign, no space), inside the range; anything else is 0
qint64 wholeNumber(const QString& text, qint64 smallest, qint64 largest) {
    if (text.isEmpty() || text.size() > 12) {
        return 0;
    }
    for (const QChar character : text) {
        if (character.unicode() < '0' || character.unicode() > '9') {
            return 0;
        }
    }
    const qint64 value = text.toLongLong();
    return (value >= smallest && value <= largest) ? value : 0;
}

// The settings' writer is asked to write what is waiting, now, and waited for (graphics::untickVulkanSettingAndSave
// does the same). Where the writer lives on this thread (before the application object exists; a test) it runs in
// line. False: it could not be asked.
bool saveSettingsNow() {
    auto manager = DependencyManager::get<Setting::Manager>();
    if (!manager) {
        return false;
    }
    const Qt::ConnectionType how = manager->thread() == QThread::currentThread() ? Qt::DirectConnection
                                                                                   : Qt::BlockingQueuedConnection;
    return QMetaObject::invokeMethod(manager.data(), "saveAll", how);
}

// THE READ BACK: the settings file's own bytes, opened fresh and parsed here, hold this exact text AS THE MARK KEY'S
// OWN VALUE (the same text under another key, which a script may store, does not count). Not a read through the
// settings' objects, which answer from memory. The file is the one the settings' manager names.
bool settingsFileHolds(const QString& text) {
    auto manager = DependencyManager::get<Setting::Manager>();
    if (!manager) {
        return false;
    }
    QFile file(manager->fileName());
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QJsonValue stored = QJsonDocument::fromJson(file.readAll()).object().value(QLatin1String(MARK_KEY));
    return stored.isString() && stored.toString() == text;
}

}   // namespace

const char* graphics::startStageWord(StartStage stage) {
    switch (stage) {
        case StartStage::Probe:
            return STAGE_WORDS[0];
        case StartStage::View:
            return STAGE_WORDS[1];
        case StartStage::Frame:
            return STAGE_WORDS[2];
    }
    return STAGE_WORDS[0];
}

bool graphics::writeStartMark(StartStage stage) {
    const QString version = plainVersionText(BuildInfo::VERSION) ? BuildInfo::VERSION : QStringLiteral("unknown");
    const QLatin1Char separator(SEPARATOR);
    const QString text = version + separator + QLatin1String(startStageWord(stage)) + separator
        + QString::number(QDateTime::currentSecsSinceEpoch()) + separator
        + QString::number(QCoreApplication::applicationPid());
    Setting::Handle<QString> mark(QString::fromLatin1(MARK_KEY), QString());
    const QString before = mark.get();   // empty at a start's first write; the earlier stage's mark at a later one
    mark.set(text);
    if (saveSettingsNow() && settingsFileHolds(text)) {
        return true;
    }
    // NOT ON DISK. The stored value is put back to WHAT IT WAS BEFORE THIS CALL. A first write (nothing stored
    // before): empty again, so a later write of the settings puts no mark in the file for a start that never tried
    // Vulkan. A later stage's write: the earlier stage's mark again, which is what the file still holds, so a
    // later write of the settings (the disk writable again) keeps that mark in the file instead of erasing it
    // while the start it guards is still under way.
    mark.set(before);
    return false;
}

graphics::StartMark graphics::readStartMark() {
    StartMark mark;
    const QString stored = Setting::Handle<QString>(QString::fromLatin1(MARK_KEY), QString()).get();
    if (stored.isEmpty()) {
        return mark;
    }
    mark.found = true;   // whatever it holds
    if (stored.size() > MAX_STORED_CHARACTERS) {
        return mark;     // every field stays "unknown"
    }
    const QStringList fields = stored.split(QLatin1Char(SEPARATOR));
    if (fields.size() != FIELDS) {
        return mark;
    }
    if (plainVersionText(fields[0])) {
        mark.version = fields[0];
    }
    for (const char* word : STAGE_WORDS) {
        if (fields[1] == QLatin1String(word)) {
            mark.stage = QLatin1String(word);
        }
    }
    mark.time = wholeNumber(fields[2], EARLIEST_TIME, LATEST_TIME);
    mark.processId = wholeNumber(fields[3], 1, LARGEST_PROCESS_ID);
    return mark;
}

void graphics::clearStartMark(bool saveNow) {
    // An empty value, not a removed key (as the tick is cleared, VulkanSetting.cpp).
    Setting::Handle<QString>(QString::fromLatin1(MARK_KEY), QString()).set(QString());
    if (saveNow) {
        saveSettingsNow();
    }
}

bool graphics::markWriterStillRuns(const StartMark& mark) {
    if (!mark.found || mark.processId <= 1 || mark.time <= 0) {
        return false;
    }
    if (mark.processId == QCoreApplication::applicationPid()) {
        return false;   // an old mark and a reused id: this process has written none before its first read
    }
#if defined(Q_OS_MACOS)
    // the same program file, and started no later than the mark was written. Another user's process answers
    // nothing to either call: false.
    char theirs[PROC_PIDPATHINFO_MAXSIZE];
    char ours[PROC_PIDPATHINFO_MAXSIZE];
    const int theirLength = proc_pidpath((int)mark.processId, theirs, sizeof(theirs));
    const int ourLength = proc_pidpath(getpid(), ours, sizeof(ours));
    if (theirLength <= 0 || ourLength <= 0 || theirLength != ourLength || memcmp(theirs, ours, (size_t)ourLength) != 0) {
        return false;
    }
    struct proc_bsdinfo info;
    if (proc_pidinfo((int)mark.processId, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != (int)sizeof(info)) {
        return false;
    }
    return (qint64)info.pbi_start_tvsec <= mark.time;
#elif defined(Q_OS_WIN)
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)mark.processId);
    if (!process) {
        return false;
    }
    bool runs = false;
    DWORD exitCode = 0;
    wchar_t theirs[MAX_PATH];
    wchar_t ours[MAX_PATH];
    DWORD theirLength = MAX_PATH;
    const DWORD ourLength = GetModuleFileNameW(nullptr, ours, MAX_PATH);
    FILETIME created, exited, kernel, user;
    if (GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE
        && QueryFullProcessImageNameW(process, 0, theirs, &theirLength)
        && ourLength > 0 && ourLength < MAX_PATH && theirLength == ourLength
        && _wcsnicmp(theirs, ours, ourLength) == 0
        && GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        // 100 ns steps since 1601 to seconds since 1970
        const quint64 steps = ((quint64)created.dwHighDateTime << 32) | created.dwLowDateTime;
        const qint64 startedAt = (qint64)(steps / 10000000ULL) - 11644473600LL;
        runs = startedAt <= mark.time;
    }
    CloseHandle(process);
    return runs;
#else
    // Linux: the process's program file and its folder under /proc, made when it started
    const QByteArray folder = "/proc/" + QByteArray::number(mark.processId);
    char theirs[4096];
    char ours[4096];
    const ssize_t theirLength = readlink((folder + "/exe").constData(), theirs, sizeof(theirs));
    const ssize_t ourLength = readlink("/proc/self/exe", ours, sizeof(ours));
    if (theirLength <= 0 || ourLength <= 0 || theirLength != ourLength || memcmp(theirs, ours, (size_t)ourLength) != 0) {
        return false;
    }
    struct stat made;
    if (stat(folder.constData(), &made) != 0) {
        return false;
    }
    return (qint64)made.st_mtime <= mark.time;
#endif
}

#else   // the setting is not in this build: nothing is named, read or stored

const char* graphics::startStageWord(StartStage) {
    return "";
}

bool graphics::writeStartMark(StartStage) {
    return false;
}

graphics::StartMark graphics::readStartMark() {
    return StartMark();
}

void graphics::clearStartMark(bool) {
}

bool graphics::markWriterStillRuns(const StartMark&) {
    return false;
}

#endif
