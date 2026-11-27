//
//  VulkanSilentEnd.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-27.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See VulkanSilentEnd.h.
//
#include "VulkanSilentEnd.h"

#include <atomic>
#include <cstring>
#include <ctime>

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QList>

#if defined(Q_OS_WIN)
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace graphics {
namespace silentend {

const char* const FILE_NAME = "vulkan-silent-end.mark";
const int MAX_BYTES = 96;
const qint64 CLOCK_SKEW_SECONDS = 300;
const int LINE_CAPACITY = 40 + 1 + 12 + 1 + 1 + 1;

}   // namespace silentend
}   // namespace graphics

using namespace graphics::silentend;

namespace {

const int MAX_VERSION_CHARACTERS = 40;   // as the start mark's (VulkanStartMark.cpp)
const qint64 EARLIEST_TIME = 1600000000; // 2020: before it, not a time this app wrote
const int PATH_CAPACITY = 1024;          // in the system's own characters, the end mark included

// WHAT makeReady KEEPS. Written once on the main thread, BEFORE `ready` is set; read by leave() only after it reads
// `ready` true. Nothing writes any of it again.
#if defined(Q_OS_WIN)
wchar_t readyPath[PATH_CAPACITY];
#else
char readyPath[PATH_CAPACITY];
#endif
char readyVersion[MAX_VERSION_CHARACTERS + 1];
int readyCount = 0;
std::atomic<bool> ready { false };

bool plainVersion(const QByteArray& text) {
    if (text.isEmpty() || text.size() > MAX_VERSION_CHARACTERS) {
        return false;
    }
    for (const char character : text) {
        const bool plain = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
            || (character >= '0' && character <= '9') || character == '.' || character == '_' || character == '+'
            || character == '-';
        if (!plain) {
            return false;
        }
    }
    return true;
}

// digits only, 12 at most, no sign and no space; -1 for anything else
qint64 digitsOnly(const QByteArray& text) {
    if (text.isEmpty() || text.size() > 12) {
        return -1;
    }
    qint64 value = 0;
    for (const char character : text) {
        if (character < '0' || character > '9') {
            return -1;
        }
        value = value * 10 + (character - '0');
    }
    return value;
}

}   // namespace

QString graphics::silentend::pathBeside(const QString& settingsFile) {
    if (settingsFile.isEmpty()) {
        return QString();
    }
    return QFileInfo(settingsFile).absolutePath() + QLatin1Char('/') + QLatin1String(FILE_NAME);
}

Found graphics::silentend::parse(const QByteArray& bytes, const QByteArray& version, qint64 now) {
    Found none;
    if (bytes.isEmpty() || bytes.size() > MAX_BYTES || !plainVersion(version)) {
        return none;
    }
    // one line end, and it is the last byte
    if (bytes.count('\n') != 1 || !bytes.endsWith('\n')) {
        return none;
    }
    const QList<QByteArray> fields = bytes.left(bytes.size() - 1).split('|');
    if (fields.size() != 3 || fields[0] != version) {
        return none;
    }
    const qint64 time = digitsOnly(fields[1]);
    if (time < EARLIEST_TIME || time > now + CLOCK_SKEW_SECONDS) {
        return none;
    }
    if (fields[2] != "1" && fields[2] != "2") {
        return none;
    }
    Found found;
    found.found = true;
    found.count = fields[2] == "1" ? 1 : 2;
    found.time = time;
    return found;
}

Found graphics::silentend::take(const QString& path, const QByteArray& version, qint64 now, bool* notAMarker) {
    Found none;
    if (notAMarker) {
        *notAMarker = false;
    }
    if (path.isEmpty()) {
        return none;
    }
    const QFileInfo info(path);
    const bool link = info.isSymLink();
    if (!link && !info.exists()) {
        return none;   // the usual start: nothing there, nothing touched
    }
    Found found;
    if (!link && info.isFile()) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = file.read(MAX_BYTES + 1);   // one byte more than a marker may hold, and no more
            file.close();
            found = parse(bytes, version, now);
        }
    }
    // REMOVED WHATEVER IT HELD (a link is removed as a link; a folder is not removed and never counts)
    const bool removed = QFile::remove(path);
    if (!found.found || !removed) {
        if (notAMarker) {
            *notAMarker = true;
        }
        return none;
    }
    return found;
}

bool graphics::silentend::makeReady(const QString& path, const QByteArray& version, int count) {
    if (ready.load(std::memory_order_acquire)) {
        return false;
    }
    if (path.isEmpty() || !plainVersion(version) || (count != 1 && count != 2)) {
        return false;
    }
#if defined(Q_OS_WIN)
    const QString native = QString(path).replace(QLatin1Char('/'), QLatin1Char('\\'));
    if (native.size() >= PATH_CAPACITY) {
        return false;
    }
    memset(readyPath, 0, sizeof(readyPath));
    native.toWCharArray(readyPath);   // at most PATH_CAPACITY - 1 characters: the end mark stays
#else
    const QByteArray native = QFile::encodeName(path);
    if (native.size() >= PATH_CAPACITY) {
        return false;
    }
    memset(readyPath, 0, sizeof(readyPath));
    memcpy(readyPath, native.constData(), (size_t)native.size());
#endif
    memset(readyVersion, 0, sizeof(readyVersion));
    memcpy(readyVersion, version.constData(), (size_t)version.size());
    readyCount = count;
    ready.store(true, std::memory_order_release);
    return true;
}

int graphics::silentend::makeLine(char* line, int capacity, const char* version, long long now, int count) noexcept {
    if (!line || !version || capacity < LINE_CAPACITY) {
        return 0;
    }
    // version (40 at most) | time (12 digits at most) | count (1 digit) + line end = LINE_CAPACITY at most
    int length = 0;
    for (int i = 0; i < MAX_VERSION_CHARACTERS && version[i] != 0; ++i) {
        line[length++] = version[i];
    }
    line[length++] = '|';
    if (now < 0 || now > 999999999999LL) {
        now = 0;   // a clock that cannot be written in 12 digits: the reader will not count such a line
    }
    char digits[12];
    int digitCount = 0;
    do {
        digits[digitCount++] = (char)('0' + (now % 10));
        now /= 10;
    } while (now > 0 && digitCount < 12);
    while (digitCount > 0) {
        line[length++] = digits[--digitCount];
    }
    line[length++] = '|';
    line[length++] = (char)('0' + (count == 2 ? 2 : 1));
    line[length++] = '\n';
    return length;
}

bool graphics::silentend::leave() noexcept {
    if (!ready.load(std::memory_order_acquire)) {
        return false;
    }
    char line[MAX_VERSION_CHARACTERS + 1 + 12 + 1 + 1 + 1];   // LINE_CAPACITY, on this thread's stack
    const int length = makeLine(line, (int)sizeof(line), readyVersion, (long long)time(nullptr), readyCount);
    if (length <= 0) {
        return false;
    }
#if defined(Q_OS_WIN)
    // CREATE_NEW: fails when anything is at the path. FILE_FLAG_OPEN_REPARSE_POINT: a link there is never followed.
    const HANDLE file = CreateFileW(readyPath, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    WriteFile(file, line, (DWORD)length, &written, nullptr);
    CloseHandle(file);
#else
    const int file = open(readyPath, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (file < 0) {
        return false;
    }
    const ssize_t written = write(file, line, (size_t)length);
    (void)written;
    close(file);
#endif
    return true;   // the file is this call's own, whatever of the line reached it (the reader counts a whole line only)
}

void graphics::silentend::takeBack() noexcept {
    if (!ready.load(std::memory_order_acquire)) {
        return;
    }
#if defined(Q_OS_WIN)
    DeleteFileW(readyPath);
#else
    unlink(readyPath);
#endif
}
