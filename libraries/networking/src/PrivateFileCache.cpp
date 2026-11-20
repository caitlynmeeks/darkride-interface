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

#include "NetworkLogging.h"

const qint64 PrivateFileCache::DEFAULT_ACCOUNT_LIMIT = 2LL * 1024 * 1024 * 1024;
const int PrivateFileCache::ACCOUNTS_KEPT = 3;
const char* PrivateFileCache::HINT_HEADER = "X-Darkride-Private-Cache";

namespace {

const QString SALT_FILE = "install-salt";
const QString USED_FILE = "used";          // in an account's folder: its time is the folder's last use
const QString COPY_SUFFIX = ".pf";         // never .d, the shared disk cache's suffix
const QString GOING_PREFIX = "going-";     // a folder renamed for removal on another thread
const quint32 COPY_MAGIC = 0x44525046;     // "DRPF"
const quint32 COPY_VERSION = 1;
const int KEY_LENGTH = 32;                 // hex characters
const int SALT_BYTES = 32;
const QDataStream::Version STREAM_VERSION = QDataStream::Qt_5_12;  // the same files from Qt 5 and Qt 6 builds

const QFile::Permissions OWNER_ONLY_FOLDER = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
const QFile::Permissions OWNER_ONLY_FILE = QFile::ReadOwner | QFile::WriteOwner;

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

struct State {
    QMutex mutex;
    QString root;                 // empty: off
    qint64 accountLimit { 0 };
    // the account the metaverse named for one login: its id and a hash of that login (the login itself isn't kept)
    QString accountID;
    QByteArray loginHash;
    QString key;                  // that account's key, made at its first use
    QString salt;                 // the install's random value, read or made at the first need
    QString openKey;              // the account folder this session has opened: its copies' size counted
    qint64 openSize { 0 };
    QSet<QString> evicted;        // copies this session removed for size
    bool reportedTooSmall { false };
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

bool makeOwnerOnlyFolder(const QString& path) {
    if (!QDir().mkpath(path)) {
        return false;
    }
    return QFile::setPermissions(path, OWNER_ONLY_FOLDER);
}

// A folder of root's goes: renamed at once, so nothing more is read from it or written into it under its name, and
// removed on another thread (an account's folder can hold 2 GB). Only under the lock.
void removeFolder(const QString& root, const QString& name) {
    QDir rootDir(root);
    if (!QFileInfo(rootDir.filePath(name)).isDir()) {
        return;
    }
    const QString going = GOING_PREFIX + randomHex(8);
    if (!rootDir.rename(name, going)) {
        // not renamed (a file held open elsewhere): removed in place, here
        QDir(rootDir.filePath(name)).removeRecursively();
        return;
    }
    const QString path = rootDir.filePath(going);
    QThreadPool::globalInstance()->start([path] { QDir(path).removeRecursively(); });
}

// every account's folder goes (with what is left of earlier removals). Only under the lock
void removeAccountFolders(State& s) {
    const QStringList names = QDir(s.root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString& name : names) {
        if (isPlainHex(name, KEY_LENGTH) || name.startsWith(GOING_PREFIX)) {
            removeFolder(s.root, name);
        }
    }
    s.openKey.clear();
    s.openSize = 0;
    s.evicted.clear();
}

// The install's random value, read, or made when there is none and `make` (then every account's folder goes: none of
// them can be found again without the old value). Empty when it can't be. Only under the lock.
QString saltOf(State& s, bool make = true) {
    if (!s.salt.isEmpty()) {
        return s.salt;
    }
    const QString path = QDir(s.root).filePath(SALT_FILE);
    if (!make && !QFileInfo(path).isFile()) {
        return QString();
    }
    if (!makeOwnerOnlyFolder(s.root)) {
        qCWarning(networking) << "The private file cache's folder can't be made: private files aren't kept";
        return QString();
    }
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromLatin1(file.read(SALT_BYTES * 2 + 1));
        if (isPlainHex(text, SALT_BYTES * 2)) {
            s.salt = text;
            return s.salt;
        }
    }
    if (!make) {
        return QString();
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

// the bound account's key, made at its first use; empty while no account is bound. Only under the lock
QString keyOf(State& s, bool make = true) {
    if (s.root.isEmpty() || s.accountID.isEmpty()) {
        return QString();
    }
    if (s.key.isEmpty()) {
        const QString salt = saltOf(s, make);
        if (salt.isEmpty()) {
            return QString();
        }
        const QByteArray input = "darkride private files\n" + salt.toLatin1() + "\n" + s.accountID.toUtf8();
        const QByteArray hash = QCryptographicHash::hash(input, QCryptographicHash::Sha256);
        s.key = QString::fromLatin1(hash.toHex().left(KEY_LENGTH));
    }
    return s.key;
}

// An account's folder, opened for this session at its first use: made (mode 700), marked used, its copies' size
// counted; and only the most recently used accounts' folders stay. False when `key` isn't the bound account's, or the
// folder can't be made. Only under the lock.
bool open(State& s, const QString& key) {
    if (key.isEmpty() || key != s.key || !isPlainHex(key, KEY_LENGTH)) {
        return false;
    }
    if (s.openKey == key) {
        return true;
    }
    const QString folder = QDir(s.root).filePath(key);
    if (!makeOwnerOnlyFolder(folder)) {
        qCWarning(networking) << "An account's private file folder can't be made: private files aren't kept";
        return false;
    }
    {
        QFile used(QDir(folder).filePath(USED_FILE));
        if (used.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            used.write("1");
        }
    }
    qint64 size = 0;
    QDirIterator copies(folder, QStringList { "*" + COPY_SUFFIX }, QDir::Files);
    while (copies.hasNext()) {
        copies.next();
        size += copies.fileInfo().size();
    }
    s.openKey = key;
    s.openSize = size;
    s.evicted.clear();

    // the other accounts' folders, most recently used first: past the few kept, they go; so do the leftovers of earlier
    // removals
    std::vector<std::pair<QDateTime, QString>> others;
    const QStringList names = QDir(s.root).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString& name : names) {
        if (name.startsWith(GOING_PREFIX)) {
            removeFolder(s.root, name);
        } else if (isPlainHex(name, KEY_LENGTH) && name != key) {
            const QFileInfo used(QDir(QDir(s.root).filePath(name)).filePath(USED_FILE));
            others.emplace_back(used.exists() ? used.lastModified() : QDateTime(), name);
        }
    }
    std::sort(others.begin(), others.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = static_cast<size_t>(PrivateFileCache::ACCOUNTS_KEPT - 1); i < others.size(); ++i) {
        removeFolder(s.root, others[i].second);
    }
    return true;
}

// the folder's oldest-used copies go until it is at 90% of its limit; never `keep`. Only under the lock
void evict(State& s, const QString& folder, const QString& keep) {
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
    const qint64 target = s.accountLimit / 10 * 9;
    for (const Item& item : items) {
        if (s.openSize <= target) {
            break;
        }
        if (item.name == keep) {
            continue;
        }
        if (QFile::remove(QDir(folder).filePath(item.name))) {
            s.openSize -= item.size;
            s.evicted.insert(item.name);
        }
    }
}

// The copy's header (and its body when `body` isn't null): false when it isn't a copy of this address. Only under the
// lock.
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
        // another account (or none): no request holding the old key can use it from now on (open() checks it)
        s.key.clear();
        s.openKey.clear();
    }
    s.accountID = newID;
    s.loginHash = loginHash;
}

void PrivateFileCache::signedOut() {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    // no install value made here: without one there is no folder to remove
    const QString key = keyOf(s, false);
    if (!key.isEmpty() && isPlainHex(key, KEY_LENGTH)) {
        removeFolder(s.root, key);
    }
    s.accountID.clear();
    s.loginHash.clear();
    s.key.clear();
    s.openKey.clear();
    s.openSize = 0;
    s.evicted.clear();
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
    QMutexLocker lock(&s.mutex);
    if (!open(s, key)) {
        return false;
    }
    return QFileInfo(QDir(QDir(s.root).filePath(key)).filePath(copyNameFor(url))).isFile();
}

bool PrivateFileCache::validators(const QString& key, const QUrl& url, QByteArray& etag, QByteArray& lastModified) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    if (!open(s, key)) {
        return false;
    }
    QFile file(QDir(QDir(s.root).filePath(key)).filePath(copyNameFor(url)));
    if (!file.open(QIODevice::ReadOnly)) {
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
    QMutexLocker lock(&s.mutex);
    if (!open(s, key)) {
        return false;
    }
    const QString path = QDir(QDir(s.root).filePath(key)).filePath(copyNameFor(url));
    QFile file(path);
    // read and write: its time is set to now, as used (Windows sets a file's time only on one opened for writing)
    if (!file.open(QIODevice::ReadWrite)) {
        return false;
    }
    Copy read;
    if (!readCopy(file, url, read, &read.body)) {
        const qint64 size = file.size();
        file.close();
        if (QFile::remove(path)) {
            s.openSize -= size;
        }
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
    const QString name = copyNameFor(url);
    const QString path = QDir(QDir(s.root).filePath(key)).filePath(name);
    const QByteArray address = url.toEncoded(QUrl::RemoveFragment);
    // a copy that could never fit isn't written at all
    const qint64 estimate = copy.body.size() + copy.etag.size() + copy.lastModified.size() + copy.contentType.size() +
        address.size() + 64;
    if (estimate > s.accountLimit / 10 * 9) {
        return false;
    }
    const QFileInfo before(path);
    const qint64 oldSize = before.isFile() ? before.size() : 0;
    QSaveFile save(path);
    if (!save.open(QIODevice::WriteOnly)) {
        return false;
    }
    {
        QDataStream out(&save);
        out.setVersion(STREAM_VERSION);
        out << COPY_MAGIC << COPY_VERSION << address << copy.etag << copy.lastModified << copy.contentType << copy.body;
        if (out.status() != QDataStream::Ok) {
            save.cancelWriting();
        }
    }
    if (!save.commit()) {
        return false;
    }
    QFile::setPermissions(path, OWNER_ONLY_FILE);
    s.openSize += QFileInfo(path).size() - oldSize;
    if (s.evicted.contains(name) && !s.reportedTooSmall) {
        s.reportedTooSmall = true;
        qCInfo(networking) << "The private file cache is too small for this session: a private file it had removed for"
                           << "room was downloaded again (limit" << s.accountLimit << "bytes an account)";
    }
    if (s.openSize > s.accountLimit) {
        evict(s, QDir(s.root).filePath(key), name);
    }
    return true;
}

void PrivateFileCache::remove(const QString& key, const QUrl& url) {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    if (!open(s, key)) {
        return;
    }
    const QString path = QDir(QDir(s.root).filePath(key)).filePath(copyNameFor(url));
    const QFileInfo info(path);
    if (info.isFile() && QFile::remove(path)) {
        s.openSize -= info.size();
    }
}

void PrivateFileCache::clearAll() {
    State& s = state();
    QMutexLocker lock(&s.mutex);
    if (s.root.isEmpty() || !QFileInfo(s.root).isDir()) {
        return;
    }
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
