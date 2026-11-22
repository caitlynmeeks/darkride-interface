//
//  PrivateFileCache.cpp
//  libraries/networking/src
//
//  Created by servers on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PrivateFileCache.h"

#include <algorithm>
#include <functional>
#include <vector>

#include <QtCore/QCryptographicHash>
#include <QtCore/QDataStream>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QMutex>
#include <QtCore/QRandomGenerator>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QThreadPool>
#include <QtCore/QThreadStorage>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkRequest>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#endif

#include "NetworkLogging.h"

const qint64 PrivateFileCache::DEFAULT_ACCOUNT_LIMIT = 2LL * 1024 * 1024 * 1024;
const int PrivateFileCache::ACCOUNTS_KEPT = 3;
const char* PrivateFileCache::HINT_HEADER = "X-Darkride-Private-Cache";

namespace {

const QString SALT_FILE = "install-salt";
const QString USED_FILE = "used";          // in an account's folder: its time is the folder's last use
const QString COPY_SUFFIX = ".pf";         // never .d, the shared disk cache's suffix
const QString GOING_PREFIX = "going-";     // a folder renamed for removal
const quint32 COPY_MAGIC = 0x44525046;     // "DRPF"
const quint32 COPY_VERSION = 1;
const int KEY_LENGTH = 32;                 // hex characters
const int SALT_BYTES = 32;
const QDataStream::Version STREAM_VERSION = QDataStream::Qt_5_12;  // the same files from Qt 5 and Qt 6 builds

const QFile::Permissions OWNER_ONLY_FOLDER = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
const QFile::Permissions OWNER_ONLY_FILE = QFile::ReadOwner | QFile::WriteOwner;
const QFile::Permissions OTHERS = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther |
    QFile::WriteOther | QFile::ExeOther;

bool isPlainHex(const QString& text, int length) {
    if (text.size() != length) {
        return false;
    }
    for (const QChar c : text) {
        if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) {
            return false;
        }
    }
    return true;
}

// The cache's state. The lock guards these fields only, never a file's reading or writing: the disk work is done on
// the cache's own thread (writes, removals, a folder's first count, making room), in the order it was asked, or outside
// the lock (reading a copy). Under the lock on the caller's thread: renaming a folder away, nothing more.
struct State {
    QMutex mutex;
    QString root;                 // empty: off
    qint64 accountLimit { 0 };
    // the account the metaverse named for one login: its id and a hash of that login (the login itself isn't kept)
    QString accountID;
    QByteArray loginHash;
    QString key;                  // that account's key, made at its first use
    QString salt;                 // the install's random value, read or made at the first need
    // moves on at every sign-out, account change, clearing and enable: work asked before it is dropped
    quint64 generation { 0 };
    QString openKey;              // the account folder this session has opened
    qint64 openSize { 0 };        // its copies' size (the cache's thread counts it before any write of the session)
    QSet<QString> evicted;        // copies this session removed for room
    bool reportedTooSmall { false };
    // last, so that it is destroyed first, waiting for its work while the rest is still here
    QThreadPool worker;

    State() {
        worker.setMaxThreadCount(1);  // one thread: the work is done in the order asked
    }
};

State& state() {
    static State s;
    return s;
}

QByteArray loginHashOf(const QByteArray& authorization) {
    return QCryptographicHash::hash(authorization, QCryptographicHash::Sha256);
}

QString copyNameFor(const QUrl& url) {
    const QByteArray hash = QCryptographicHash::hash(url.toEncoded(QUrl::RemoveFragment), QCryptographicHash::Sha256);
    return QString::fromLatin1(hash.toHex()) + COPY_SUFFIX;
}

QString randomHex(int bytes) {
    QByteArray random(bytes, 0);
    for (int i = 0; i < bytes; ++i) {
        random[i] = static_cast<char>(QRandomGenerator::system()->bounded(256));
    }
    return QString::fromLatin1(random.toHex());
}

// Made, or kept, as the owner's only. False when it can't be, or when the modes don't read back so (a folder the
// person chose with --cache on a drive without modes): no copies are kept there. Windows has no such modes: the
// folder is in the person's own AppData, as the shared disk cache is.
bool makeOwnerOnlyFolder(const QString& path) {
    if (!QDir().mkpath(path) || !QFile::setPermissions(path, OWNER_ONLY_FOLDER)) {
        return false;
    }
#ifndef Q_OS_WIN
    if ((QFile::permissions(path) & OTHERS) != QFile::Permissions()) {
        return false;
    }
#endif
    return true;
}

// The Mac's backups (Time Machine) leave the folder out: a copy must not outlive a sign-out in a backup.
void excludeFromBackup(const QString& path) {
#ifdef Q_OS_MACOS
    const QByteArray bytes = QFile::encodeName(path);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(bytes.constData()), bytes.size(), true);
    if (url) {
        CFURLSetResourcePropertyForKey(url, kCFURLIsExcludedFromBackupKey, kCFBooleanTrue, nullptr);
        CFRelease(url);
    }
#else
    Q_UNUSED(path);
#endif
}

// A folder of root's goes: renamed at once, so nothing more is read from it or written into it under its name (a
// rename, no more, on the caller's thread), and removed on the cache's thread whatever comes after. Only under the
// lock.
void removeFolder(State& s, const QString& name) {
    QDir rootDir(s.root);
    if (!QFileInfo(rootDir.filePath(name)).isDir()) {
        return;
    }
    QString going = name;
    if (!name.startsWith(GOING_PREFIX)) {
        going = GOING_PREFIX + randomHex(8);
        if (!rootDir.rename(name, going)) {
            going = name;  // not renamed (a file held open elsewhere): removed as it is, on the cache's thread
        }
    }
    const QString path = rootDir.filePath(going);
    s.worker.start([path] { QDir(path).removeRecursively(); });
}

// every account's folder goes (with what is left of earlier removals). Only under the lock
void removeAccountFolders(State& s) {
    const QStringList names = QDir(s.root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString& name : names) {
        if (isPlainHex(name, KEY_LENGTH) || name.startsWith(GOING_PREFIX)) {
            removeFolder(s, name);
        }
    }
    s.openKey.clear();
    s.openSize = 0;
    s.evicted.clear();
}

// work on the cache's own thread, after the work asked before it; dropped there when the generation has moved on since
// it was asked. Only under the lock
void queue(State& s, std::function<void()> work) {
    const quint64 generation = s.generation;
    s.worker.start([generation, work] {
        {
            State& s = state();
            QMutexLocker lock(&s.mutex);
            if (generation != s.generation) {
                return;
            }
        }
        work();
    });
}

// The install's random value, read, or made when there is none (then every account's folder goes: none of them can be
// found again without the old value). Empty when it can't be. Only under the lock (at an account's first use, on the
// downloads' thread).
QString saltOf(State& s) {
    if (!s.salt.isEmpty()) {
        return s.salt;
    }
    if (!makeOwnerOnlyFolder(s.root)) {
        qCWarning(networking) << "The private file cache's folder can't be made the owner's only: private files aren't"
                              << "kept";
        return QString();
    }
    excludeFromBackup(s.root);
    const QString path = QDir(s.root).filePath(SALT_FILE);
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromLatin1(file.read(SALT_BYTES * 2 + 1));
        if (isPlainHex(text, SALT_BYTES * 2)) {
            s.salt = text;
            return s.salt;
        }
    }
    removeAccountFolders(s);
    const QString text = randomHex(SALT_BYTES);
    QSaveFile save(path);
    if (!save.open(QIODevice::WriteOnly) || save.write(text.toLatin1()) != text.size() || !save.commit()) {
        qCWarning(networking) << "The private file cache's install value can't be saved: private files aren't kept";
        return QString();
    }
    QFile::setPermissions(path, OWNER_ONLY_FILE);
    s.salt = text;
    return s.salt;
}

QString keyFor(const QString& salt, const QString& accountID) {
    const QByteArray input = "darkride private files\n" + salt.toLatin1() + "\n" + accountID.toUtf8();
    const QByteArray hash = QCryptographicHash::hash(input, QCryptographicHash::Sha256);
    return QString::fromLatin1(hash.toHex().left(KEY_LENGTH));
}

// the bound account's key, made at its first use; empty while no account is bound. Only under the lock
QString keyOf(State& s) {
    if (s.root.isEmpty() || s.accountID.isEmpty()) {
        return QString();
    }
    if (s.key.isEmpty()) {
        const QString salt = saltOf(s);
        if (salt.isEmpty()) {
            return QString();
        }
        s.key = keyFor(salt, s.accountID);
    }
    return s.key;
}

// the copies' total size in an account's folder (on the cache's thread)
qint64 sizeOfCopies(const QString& folder) {
    qint64 size = 0;
    QDirIterator copies(folder, QStringList { "*" + COPY_SUFFIX }, QDir::Files);
    while (copies.hasNext()) {
        copies.next();
        size += copies.fileInfo().size();
    }
    return size;
}

// On the cache's thread, at an account folder's first use this session: made (the owner's only), marked used, what an
// interrupted write left removed, its copies' size counted; and only the most recently used accounts' folders stay.
void prepareFolder(const QString& root, const QString& key) {
    const QString folder = QDir(root).filePath(key);
    if (!makeOwnerOnlyFolder(folder)) {
        qCWarning(networking) << "An account's private file folder can't be made the owner's only: private files"
                              << "aren't kept";
        return;
    }
    {
        QFile used(QDir(folder).filePath(USED_FILE));
        if (used.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            used.write("1");
        }
    }
    const QStringList strays = QDir(folder).entryList(QDir::Files | QDir::Hidden);
    for (const QString& name : strays) {
        if (name != USED_FILE && !name.endsWith(COPY_SUFFIX)) {
            QFile::remove(QDir(folder).filePath(name));  // a write that never finished (QSaveFile's own file)
        }
    }
    const qint64 size = sizeOfCopies(folder);

    // the other accounts' folders, most recently used first: past the few kept, they go; so do the leftovers of earlier
    // removals
    std::vector<std::pair<QDateTime, QString>> others;
    const QStringList names = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString& name : names) {
        if (name.startsWith(GOING_PREFIX)) {
            QDir(QDir(root).filePath(name)).removeRecursively();
        } else if (isPlainHex(name, KEY_LENGTH) && name != key) {
            const QFileInfo used(QDir(QDir(root).filePath(name)).filePath(USED_FILE));
            others.emplace_back(used.exists() ? used.lastModified() : QDateTime(), name);
        }
    }
    std::sort(others.begin(), others.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    State& s = state();
    QMutexLocker lock(&s.mutex);
    for (size_t i = static_cast<size_t>(PrivateFileCache::ACCOUNTS_KEPT - 1); i < others.size(); ++i) {
        if (others[i].second != s.key) {
            removeFolder(s, others[i].second);
        }
    }
    if (s.openKey == key) {
        s.openSize += size;
    }
}

// On the cache's thread: the folder's oldest-used copies go until it is at 90% of its limit; never `keep`.
void makeRoom(const QString& folder, const QString& keep) {
    struct Item {
        QDateTime used;
        QString name;
        qint64 size;
    };
    std::vector<Item> items;
    QDirIterator copies(folder, QStringList { "*" + COPY_SUFFIX }, QDir::Files);
    while (copies.hasNext()) {
        copies.next();
        const QFileInfo info = copies.fileInfo();
        items.push_back({ info.lastModified(), info.fileName(), info.size() });
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.used < b.used; });
    qint64 size = 0;
    qint64 target = 0;
    {
        State& s = state();
        QMutexLocker lock(&s.mutex);
        size = s.openSize;
        target = s.accountLimit / 10 * 9;
    }
    QStringList removed;
    qint64 removedSize = 0;
    for (const Item& item : items) {
        if (size - removedSize <= target) {
            break;
        }
        if (item.name != keep && QFile::remove(QDir(folder).filePath(item.name))) {
            removed.append(item.name);
            removedSize += item.size;
        }
    }
    State& s = state();
    QMutexLocker lock(&s.mutex);
    s.openSize -= removedSize;
    for (const QString& name : removed) {
        s.evicted.insert(name);
    }
}

// An account folder opened for this session: its first use asks the cache's thread to prepare it. False when `key`
// isn't the bound account's. Only under the lock.
bool open(State& s, const QString& key) {
    if (key.isEmpty() || key != s.key || !isPlainHex(key, KEY_LENGTH)) {
        return false;
    }
    if (s.openKey != key) {
        s.openKey = key;
        s.openSize = 0;
        s.evicted.clear();
        const QString root = s.root;
        queue(s, [root, key] { prepareFolder(root, key); });
    }
    return true;
}

// the path of a copy in the bound account's folder, or empty. Only under the lock
QString copyPath(State& s, const QString& key, const QUrl& url) {
    if (!open(s, key)) {
        return QString();
    }
    return QDir(QDir(s.root).filePath(key)).filePath(copyNameFor(url));
}

// The copy's header (and its body when `body` isn't null): false when it isn't a copy of this address.
bool readCopy(QFile& file, const QUrl& url, PrivateFileCache::Copy& copy, QByteArray* body) {
    QDataStream in(&file);
    in.setVersion(STREAM_VERSION);
    quint32 magic = 0;
    quint32 version = 0;
    QByteArray address;
    in >> magic >> version;
    if (magic != COPY_MAGIC || version != COPY_VERSION) {
        return false;
    }
    in >> address >> copy.etag >> copy.lastModified >> copy.contentType;
    if (body) {
        in >> *body;
    }
    return in.status() == QDataStream::Ok && address == url.toEncoded(QUrl::RemoveFragment);
}

}  // namespace

void PrivateFileCache::enable(const QString& rootFolder, qint64 accountLimit) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    s.root = rootFolder.isEmpty() ? QString() : QDir::cleanPath(rootFolder);
    s.accountLimit = accountLimit;
    s.generation++;
    s.salt.clear();
    s.key.clear();
    s.openKey.clear();
    s.openSize = 0;
    s.evicted.clear();
    s.reportedTooSmall = false;
}

bool PrivateFileCache::isEnabled() {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    return !s.root.isEmpty();
}

void PrivateFileCache::accountAnswered(const QString& accountID, const QByteArray& authorization) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    const QByteArray loginHash =
        (accountID.isEmpty() || authorization.isEmpty()) ? QByteArray() : loginHashOf(authorization);
    const QString newID = loginHash.isEmpty() ? QString() : accountID;
    if (newID != s.accountID) {
        // another account (or none): no request holding the old key can use it from now on (open() checks it), and
        // work asked for the old one is dropped
        s.generation++;
        s.key.clear();
        s.openKey.clear();
    }
    s.accountID = newID;
    s.loginHash = loginHash;
}

void PrivateFileCache::signedOut() {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    const QString accountID = s.accountID;
    const QString key = s.key;
    s.generation++;
    s.accountID.clear();
    s.loginHash.clear();
    s.key.clear();
    s.openKey.clear();
    s.openSize = 0;
    s.evicted.clear();
    if (s.root.isEmpty()) {
        return;
    }
    if (!key.isEmpty()) {
        // used this session: renamed now, so nothing reads it again
        removeFolder(s, key);
        return;
    }
    if (accountID.isEmpty()) {
        // No account named this session (a sign-in the metaverse ended while the app was closed, refused at the start;
        // a sign-out before the first profile answer): which folder was its isn't known, so every account's goes. A
        // rename each, no more, here.
        if (QFileInfo(s.root).isDir()) {
            removeAccountFolders(s);
        }
        return;
    }
    // named, but its folder not used this session (so nothing can read it before this runs): found and removed on the
    // cache's thread, with no disk work here
    const QString root = s.root;
    s.worker.start([root, accountID] {
        QFile file(QDir(root).filePath(SALT_FILE));
        if (!file.open(QIODevice::ReadOnly)) {
            return;
        }
        const QString salt = QString::fromLatin1(file.read(SALT_BYTES * 2 + 1));
        if (isPlainHex(salt, SALT_BYTES * 2)) {
            QDir(QDir(root).filePath(keyFor(salt, accountID))).removeRecursively();
        }
    });
}

QString PrivateFileCache::accountKeyFor(const QByteArray& authorization) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    if (s.root.isEmpty() || authorization.isEmpty() || s.loginHash.isEmpty() ||
        loginHashOf(authorization) != s.loginHash) {
        return QString();
    }
    return keyOf(s);
}

bool PrivateFileCache::has(const QString& key, const QUrl& url) {
    State& s = state();
    QString path;
    {
        QMutexLocker lock(&s.mutex);
        path = copyPath(s, key, url);
    }
    return !path.isEmpty() && QFileInfo(path).isFile();
}

bool PrivateFileCache::validators(const QString& key, const QUrl& url, QByteArray& etag, QByteArray& lastModified) {
    State& s = state();
    QString path;
    {
        QMutexLocker lock(&s.mutex);
        path = copyPath(s, key, url);
    }
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    Copy copy;
    if (!readCopy(file, url, copy, nullptr) || (copy.etag.isEmpty() && copy.lastModified.isEmpty())) {
        return false;
    }
    etag = copy.etag;
    lastModified = copy.lastModified;
    return true;
}

bool PrivateFileCache::read(const QString& key, const QUrl& url, Copy& copy) {
    State& s = state();
    QString path;
    {
        QMutexLocker lock(&s.mutex);
        path = copyPath(s, key, url);
    }
    // read outside the lock: a copy is replaced whole (QSaveFile's rename), so a reader sees the old one or the new.
    // Read and write: its time is set to now, as used (Windows sets a file's time only on one opened for writing)
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadWrite)) {
        return false;
    }
    Copy read;
    if (!readCopy(file, url, read, &read.body)) {
        file.close();
        remove(key, url);
        return false;
    }
    file.setFileTime(QDateTime::currentDateTimeUtc(), QFileDevice::FileModificationTime);
    copy = read;
    return true;
}

bool PrivateFileCache::write(const QString& key, const QUrl& url, const Copy& copy) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    if (!open(s, key)) {
        return false;
    }
    if (copy.etag.isEmpty() && copy.lastModified.isEmpty()) {
        return false;  // nothing to ask "not modified" with
    }
    const QByteArray address = url.toEncoded(QUrl::RemoveFragment);
    // a copy that could never fit isn't written at all
    const qint64 estimate = copy.body.size() + copy.etag.size() + copy.lastModified.size() + copy.contentType.size() +
        address.size() + 64;
    if (estimate > s.accountLimit / 10 * 9) {
        return false;
    }
    const QString folder = QDir(s.root).filePath(key);
    const QString name = copyNameFor(url);
    // on the cache's thread, after the work asked before it (a removal of this address asked later comes later);
    // dropped there if a sign-out, another account or a clearing came in between
    queue(s, [folder, name, address, copy] {
        if (!QFileInfo(folder).isDir()) {
            return;  // not made, or removed since
        }
        const QString path = QDir(folder).filePath(name);
        const QFileInfo before(path);
        const qint64 oldSize = before.isFile() ? before.size() : 0;
        QSaveFile save(path);
        if (!save.open(QIODevice::WriteOnly)) {
            return;
        }
        {
            QDataStream out(&save);
            out.setVersion(STREAM_VERSION);
            out << COPY_MAGIC << COPY_VERSION << address << copy.etag << copy.lastModified << copy.contentType
                << copy.body;
            if (out.status() != QDataStream::Ok) {
                save.cancelWriting();
            }
        }
        if (!save.commit()) {
            return;
        }
        QFile::setPermissions(path, OWNER_ONLY_FILE);
        const qint64 newSize = QFileInfo(path).size();
        bool full = false;
        {
            State& s = state();
            QMutexLocker lock(&s.mutex);
            s.openSize += newSize - oldSize;
            if (s.evicted.contains(name) && !s.reportedTooSmall) {
                s.reportedTooSmall = true;
                qCInfo(networking) << "The private file cache is too small for this session: a private file it had"
                                   << "removed for room was downloaded again (limit" << s.accountLimit
                                   << "bytes an account)";
            }
            full = s.openSize > s.accountLimit;
        }
        if (full) {
            makeRoom(folder, name);
        }
    });
    return true;
}

void PrivateFileCache::remove(const QString& key, const QUrl& url) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    if (!open(s, key)) {
        return;
    }
    const QString path = QDir(QDir(s.root).filePath(key)).filePath(copyNameFor(url));
    queue(s, [path] {
        const QFileInfo info(path);
        const qint64 size = info.isFile() ? info.size() : 0;
        if (size > 0 && QFile::remove(path)) {
            State& s = state();
            QMutexLocker lock(&s.mutex);
            s.openSize -= size;
        }
    });
}

void PrivateFileCache::clearAll() {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    if (s.root.isEmpty() || !QFileInfo(s.root).isDir()) {
        return;
    }
    s.generation++;
    removeAccountFolders(s);
}

QNetworkAccessManager& PrivateFileCache::networkManager() {
    static QThreadStorage<QNetworkAccessManager*> managers;
    if (!managers.hasLocalData()) {
        auto manager = new QNetworkAccessManager();
        // as every thread's shared manager (NetworkAccessManager::getInstance): a redirect is followed only when the
        // request says so, and a login request never says so
        manager->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
        managers.setLocalData(manager);
    }
    return *managers.localData();
}

QString PrivateFileCache::accountFolderForTests(const QString& key) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    return s.root.isEmpty() || !isPlainHex(key, KEY_LENGTH) ? QString() : QDir(s.root).filePath(key);
}

void PrivateFileCache::waitForWorkForTests() {
    state().worker.waitForDone();
}
