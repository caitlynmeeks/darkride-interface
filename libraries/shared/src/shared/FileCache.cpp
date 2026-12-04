//
//  FileCache.cpp
//  libraries/model-networking/src
//
//  Created by Zach Pomerantz on 2/21/2017.
//  Copyright 2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "FileCache.h"


#include <unordered_set>
#include <queue>
#include <cassert>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QSaveFile>
#include <QtCore/QStorageInfo>

#include "../PathUtils.h"
#include "../NumericalConstants.h"

#ifdef Q_OS_WIN
#include <sys/utime.h>
#else
#include <utime.h>
#endif

#ifdef NDEBUG
Q_LOGGING_CATEGORY(file_cache, "hifi.file_cache", QtWarningMsg)
#else
Q_LOGGING_CATEGORY(file_cache, "hifi.file_cache")
#endif
using namespace cache;

static const char DIR_SEP = '/';
static const char EXT_SEP = '.';

// The KTX cache is the one file cache: every texture the client loads, a PNG or JPG converted with its mips or a
// baked KTX, lives here and the GPU reads it from here. One large world fills about 3 GB of it, so 5 GB evicted a
// world's textures on the visit to the next one; and a disk that is nearly full gives the space back first.
const size_t FileCache::DEFAULT_MAX_SIZE { GB_TO_BYTES(10) };
const size_t FileCache::MAX_MAX_SIZE { GB_TO_BYTES(100) };
const size_t FileCache::DEFAULT_MIN_FREE_STORAGE_SPACE { GB_TO_BYTES(5) };
// A file whose delete failed is tried again only when the cache is over its budget, and then at most this many files
// once a second: each try is one call to the file system.
const std::chrono::milliseconds FileCache::UNDELETED_RETRY_INTERVAL { 1000 };
const size_t FileCache::UNDELETED_RETRIES_PER_CLEAN { 4 };


std::string getCacheName(const std::string& dirname_str) {
    QString dirname { dirname_str.c_str() };
    QDir dir(dirname);
    if (!dir.isAbsolute()) {
        return dirname_str;
    }
    return dir.dirName().toStdString();
}

std::string getCachePath(const std::string& dirname_str) {
    QString dirname { dirname_str.c_str() };
    QDir dir(dirname);
    if (dir.isAbsolute()) {
        return dirname_str;
    }
    return PathUtils::getAppLocalDataFilePath(dirname).toStdString();
}

void FileCache::setMinFreeSize(size_t size) {
    _minFreeSpaceSize = size;
    {
        Lock lock(_mutex);
        clean();
    }
    emit dirty();
}

void FileCache::setMaxSize(size_t maxSize) {
    _maxSize = std::min(maxSize, MAX_MAX_SIZE);
    {
        Lock lock(_mutex);
        clean();
    }
    emit dirty();
}

FileCache::FileCache(const std::string& dirname, const std::string& ext, QObject* parent) :
    QObject(parent),
    _ext(ext),
    _dirname(getCacheName(dirname)),
    _dirpath(getCachePath(dirname)) {
}

FileCache::~FileCache() {
    clear();
}

void FileCache::initialize() {
    Lock lock(_mutex);
    if (_initialized) {
        qCWarning(file_cache) << "File cache already initialized";
        return;
    }

    QDir dir(_dirpath.c_str());

    if (dir.exists()) {
        auto nameFilters = QStringList(("*." + _ext).c_str());
        auto filters = QDir::Filters(QDir::NoDotAndDotDot | QDir::Files);
        auto sort = QDir::SortFlags(QDir::Time);
        auto files = dir.entryList(nameFilters, filters, sort);

        // load persisted files
        foreach(QString filename, files) {
            const Key key = filename.section('.', 0, 0).toStdString();
            const std::string filepath = dir.filePath(filename).toStdString();
            const size_t length = QFileInfo(filepath.c_str()).size();
            addFile(Metadata(key, length), filepath);
        }

        qCDebug(file_cache, "[%s] Initialized %s", _dirname.c_str(), _dirpath.c_str());
    } else {
        dir.mkpath(_dirpath.c_str());
        qCDebug(file_cache, "[%s] Created %s", _dirname.c_str(), _dirpath.c_str());
    }

    _initialized = true;
}

std::unique_ptr<File> FileCache::createFile(Metadata&& metadata, const std::string& filepath) {
    return std::unique_ptr<File>(new cache::File(std::move(metadata), filepath));
}

FilePointer FileCache::addFile(Metadata&& metadata, const std::string& filepath) {
    const auto undeleted = _undeletedFiles.find(filepath);
    if (undeleted != _undeletedFiles.end()) {
        // A new file took the path of one the cache couldn't delete: those bytes are gone, and so is their count
        _numTotalFiles -= 1;
        _totalFilesSize -= undeleted->second;
        _undeletedFiles.erase(undeleted);
    }

    File* rawFile = createFile(std::move(metadata), filepath).release();
    FilePointer file(rawFile, std::bind(&File::deleter, rawFile));
    if (file) {
        _numTotalFiles += 1;
        _totalFilesSize += file->getLength();
        file->_parent = shared_from_this();
        file->_locked = true;
        emit dirty();

        _files[file->getKey()] = file;
    }
    return file;
}

FilePointer FileCache::writeFile(const char* data, File::Metadata&& metadata, bool overwrite) {
    FilePointer file;

    if (0 == metadata.length) {
        qCWarning(file_cache) << "Cannot store empty files in the cache";
        return file;
    }


    Lock lock(_mutex);

    if (!_initialized) {
        qCWarning(file_cache) << "File cache used before initialization";
        return file;
    }

    std::string filepath = getFilepath(metadata.key);

    // if file already exists, return it
    file = getFile(metadata.key);
    FilePointer replaced;
    if (file) {
        if (!overwrite) {
            qCWarning(file_cache, "[%s] Attempted to overwrite %s", _dirname.c_str(), metadata.key.c_str());
            return file;
        } else {
            qCWarning(file_cache, "[%s] Overwriting %s", _dirname.c_str(), metadata.key.c_str());
            // The old entry stays in the cache until the new bytes are written (below)
            replaced = file;
            file.reset();
        }
    }

    QSaveFile saveFile(QString::fromStdString(filepath));
    if (saveFile.open(QIODevice::WriteOnly)
        && saveFile.write(data, metadata.length) == static_cast<qint64>(metadata.length)
        && saveFile.commit()) {

        if (replaced) {
            // The new bytes took the path: the old entry leaves the cache now, without deleting the path. Left in the
            // cache, its eviction would later take the new entry's place under the key and delete the new bytes. It
            // leaves before the new entry comes, so it is the old entry that comes out from under the key
            eject(replaced);
            replaced->_shouldPersist = true;
            replaced.reset();
        }
        file = addFile(std::move(metadata), filepath);
    } else {
        // The old entry, if any, stays as it was: its last release puts it back with the unused files
        qCWarning(file_cache, "[%s] Failed to write %s", _dirname.c_str(), metadata.key.c_str());
    }
    assert(!file || (file->_locked && file->_parent.lock()));
    return file;
}


FilePointer FileCache::getFile(const Key& key) {
    Lock lock(_mutex);

    FilePointer file;
    if (!_initialized) {
        qCWarning(file_cache) << "File cache used before initialization";
        return file;
    }

    // check if file exists
    const auto it = _files.find(key);
    if (it != _files.cend()) {
        file = it->second.lock();
        if (file) {
            file->touch();
            // if it exists, it is active - remove it from the cache
            if (_unusedFiles.erase(file)) {
                assert(!file->_locked);
                file->_locked = true;
                _numUnusedFiles -= 1;
                _unusedFilesSize -= file->getLength();
            } else {
                assert(file->_locked);
            }
            qCDebug(file_cache, "[%s] Found %s", _dirname.c_str(), key.c_str());
            emit dirty();
        } else {
            // if not, remove the weak_ptr
            _files.erase(it);
        }
    }

    assert(!file || (file->_locked && file->_parent.lock()));
    return file;
}

std::string FileCache::getFilepath(const Key& key) {
    return _dirpath + DIR_SEP + key + EXT_SEP + _ext;
}

// This is a non-public function that uses the mutex because it's 
// essentially a public function specifically to a File object
void FileCache::addUnusedFile(const FilePointer& file) {
    assert(file->_locked);
    file->_locked = false;
    _files[file->getKey()] = file;
    _unusedFiles.insert(file);
    _numUnusedFiles += 1;
    _unusedFilesSize += file->getLength();
    clean();

    emit dirty();
}

size_t FileCache::getOverbudgetAmount() const {
    size_t result = 0;

    size_t currentFreeSpace = QStorageInfo(_dirpath.c_str()).bytesFree();
    if (_minFreeSpaceSize > currentFreeSpace) {
        result = _minFreeSpaceSize - currentFreeSpace;
    }

    if (_totalFilesSize > _maxSize) {
        result = std::max(_totalFilesSize - _maxSize, result);
    }

    return result;
}

namespace cache {
    struct FilePointerComparator {
        bool operator()(const FilePointer& a, const FilePointer& b) {
            return a->_modified > b->_modified;
        }
    };
}

// Take file pointer by value to insure it doesn't get destructed during the "erase()" calls
void FileCache::eject(FilePointer file) {
    file->_locked = false;
    const auto& length = file->getLength();
    const auto& key = file->getKey();

    if (0 != _files.erase(key)) {
        _numTotalFiles -= 1;
        _totalFilesSize -= length;
    }
    if (0 != _unusedFiles.erase(file)) {
        _numUnusedFiles -= 1;
        _unusedFilesSize -= length;
    }
}

void FileCache::clean() {
    size_t overbudgetAmount = getOverbudgetAmount();

    // Avoid sorting the unused files by LRU if we're not over budget / under free space
    if (0 == overbudgetAmount) {
        return;
    }

    // Over budget: first the files whose delete failed earlier, as their space is the cheapest to get back
    if (!_undeletedFiles.empty()) {
        const auto now = Clock::now();
        if (now >= _nextUndeletedRetry) {
            _nextUndeletedRetry = now + UNDELETED_RETRY_INTERVAL;
            // The bytes it frees come off what is over budget, as the eviction below counts them: no second free-space
            // query (a query can be slow on Windows, and clean() runs under the cache's lock)
            const size_t freed = retryUndeletedFiles(UNDELETED_RETRIES_PER_CLEAN);
            overbudgetAmount -= std::min(freed, overbudgetAmount);
            if (0 == overbudgetAmount) {
                return;
            }
        }
    }

    using Queue = std::priority_queue<FilePointer, std::vector<FilePointer>, FilePointerComparator>;
    Queue queue;
    for (const auto& file : _unusedFiles) {
        queue.push(file);
    }

    while (!queue.empty() && overbudgetAmount > 0) {
        auto file = queue.top();
        queue.pop();
        eject(file);
        auto length = file->getLength();
        overbudgetAmount -= std::min(length, overbudgetAmount);
    }
}

void FileCache::wipe() {
    Lock lock(_mutex);
    while (!_unusedFiles.empty()) {
        eject(*_unusedFiles.begin());
    }
    // Asked for by hand: every file whose delete failed is tried again now
    retryUndeletedFiles(_undeletedFiles.size());
}

void FileCache::clear() {
    Lock lock(_mutex);

    // Eliminate any overbudget files
    clean();

    // Mark everything remaining as persisted while effectively ejecting from the cache
    for (auto& file : _unusedFiles) {
        file->_shouldPersist = true;
        file->_parent.reset();
        qCDebug(file_cache, "[%s] Persisting %s", _dirname.c_str(), file->getKey().c_str());
    }
    _unusedFiles.clear();
}

void FileCache::releaseFile(File* file) {
    Lock lock(_mutex);
    if (file->_locked) {
        addUnusedFile(FilePointer(file, std::bind(&File::deleter, file)));
    } else {
        // An evicted file: the cache deletes its bytes itself once the File object is gone, so that a delete that
        // fails can keep the file counted
        const std::string filepath = file->getFilepath();
        const size_t length = file->getLength();
        const bool removeBytes = !file->_shouldPersist;
        file->_shouldPersist = true;
        delete file;
        if (removeBytes) {
            removeFromDisk(filepath, length);
        }
    }
}

void FileCache::removeFromDisk(const std::string& filepath, size_t length) {
    QFile file(QString::fromStdString(filepath));
    if (!file.exists()) {
        return;
    }
    if (file.remove()) {
        qCInfo(file_cache, "Unlinked %s", filepath.c_str());
        return;
    }

    // The bytes are still on the disk, so they stay in the cache's count and size until a later try deletes them. The
    // first one waits one interval for its retry; later failures don't push the retry back.
    const bool firstUndeleted = _undeletedFiles.empty();
    if (_undeletedFiles.emplace(filepath, length).second) {
        _numTotalFiles += 1;
        _totalFilesSize += length;
        if (firstUndeleted) {
            _nextUndeletedRetry = Clock::now() + UNDELETED_RETRY_INTERVAL;
        }
        qCWarning(file_cache, "[%s] Couldn't delete %s: %s. It still counts toward the cache's size; the cache tries again when it needs the space.",
                  _dirname.c_str(), qUtf8Printable(QFileInfo(file).fileName()), qUtf8Printable(file.errorString()));
    }
}

size_t FileCache::retryUndeletedFiles(size_t maxTries) {
    size_t tries = std::min(maxTries, _undeletedFiles.size());
    size_t freed = 0;
    // Go on after the file tried last, so that files that stay undeletable don't keep the others from their turn
    auto it = _undeletedFiles.upper_bound(_lastUndeletedTry);
    while (tries > 0 && !_undeletedFiles.empty()) {
        tries -= 1;
        if (it == _undeletedFiles.end()) {
            it = _undeletedFiles.begin();
        }
        _lastUndeletedTry = it->first;
        QFile file(QString::fromStdString(it->first));
        const bool wasThere = file.exists();
        if (!wasThere || file.remove()) {
            if (wasThere) {
                qCInfo(file_cache, "[%s] Unlinked %s (an earlier delete had failed)", _dirname.c_str(),
                       qUtf8Printable(QFileInfo(file).fileName()));
            }
            _numTotalFiles -= 1;
            _totalFilesSize -= it->second;
            freed += it->second;
            it = _undeletedFiles.erase(it);
        } else {
            ++it;
        }
    }
    return freed;
}

void File::deleter(File* file) {
    // If the cache shut down before the file was destroyed, then we should leave the file alone (prevents crash on shutdown)
    FileCachePointer cache = file->_parent.lock();
    if (!cache) {
        file->_shouldPersist = true;
        delete file;
        return;
    }

    // Any other operations we might do should be done inside a locked section, so we need to delegate to a FileCache member function
    cache->releaseFile(file);
}

File::File(Metadata&& metadata, const std::string& filepath) :
    _key(std::move(metadata.key)),
    _length(metadata.length),
    _filepath(filepath),
    _modified(QFileInfo(_filepath.c_str()).lastRead().toMSecsSinceEpoch()) {
}

File::~File() {
    // A file its cache let go is deleted by the cache (FileCache::releaseFile); this is for any other unpersisted file
    QFile file(getFilepath().c_str());
    if (!_shouldPersist && file.exists()) {
        if (file.remove()) {
            qCInfo(file_cache, "Unlinked %s", getFilepath().c_str());
        } else {
            qCWarning(file_cache, "Couldn't delete cache file %s: %s", qUtf8Printable(QFileInfo(file).fileName()),
                      qUtf8Printable(file.errorString()));
        }
    }
}

void File::touch() {
    utime(_filepath.c_str(), nullptr);
    _modified = std::max<int64_t>(QFileInfo(_filepath.c_str()).lastRead().toMSecsSinceEpoch(), _modified);
}

