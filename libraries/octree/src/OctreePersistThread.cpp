//
//  OctreePersistThread.cpp
//  libraries/octree/src
//
//  Created by Brad Hefta-Gaub on 8/21/13.
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "OctreePersistThread.h"

#include <chrono>
#include <thread>

#include <cstdio>
#include <fstream>
#include <time.h>

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QRegularExpression>
#include <RegexCompat.h>

#include <NumericalConstants.h>
#include <PerfStat.h>
#include <PathUtils.h>
#include <Gzip.h>
#include <MessageLimits.h>

#include "OctreeLogging.h"
#include "OctreeUtils.h"
#include "OctreeDataUtils.h"
#include <shared/WireStream.h>

constexpr std::chrono::seconds OctreePersistThread::DEFAULT_PERSIST_INTERVAL { 30 };
constexpr std::chrono::milliseconds TIME_BETWEEN_PROCESSING { 10 };

constexpr int MAX_OCTREE_REPLACEMENT_BACKUP_FILES_COUNT { 20 };
constexpr int64_t MAX_OCTREE_REPLACEMENT_BACKUP_FILES_SIZE_BYTES { 50 * 1000 * 1000 };

OctreePersistThread::OctreePersistThread(OctreePointer tree, const QString& filename, std::chrono::milliseconds persistInterval,
                                         bool debugTimestampNow, QString persistAsFileType) :
    _tree(tree),
    _filename(filename),
    _persistInterval(persistInterval),
    _lastPersistCheck(std::chrono::steady_clock::now()),
    _initialLoadComplete(false),
    _loadTimeUSecs(0),
    _debugTimestampNow(debugTimestampNow),
    _lastTimeDebug(0),
    _persistAsFileType(persistAsFileType)
{
    // in case the persist filename has an extension that doesn't match the file type
    QString sansExt = fileNameWithoutExtension(_filename, PERSIST_EXTENSIONS);
    _filename = sansExt + "." + _persistAsFileType;
}

void OctreePersistThread::start() {
    cleanupOldReplacementBackups();

    auto& packetReceiver = DependencyManager::get<NodeList>()->getPacketReceiver();
    // the world file comes from the domain server's own address only, judged at its first part; the handler
    // checks it again whole
    packetReceiver.registerListener(PacketType::OctreeDataFileReply, this, "handleOctreeDataFileReply", false,
                                    MessageLimit::fromAddress([] {
        return DependencyManager::get<NodeList>()->getDomainHandler().getSockAddr();
    }, message_limits::WORLD_FILE_BYTES));

    auto nodeList = DependencyManager::get<NodeList>();
    const DomainHandler& domainHandler = nodeList->getDomainHandler();

    auto packet = NLPacket::create(PacketType::OctreeDataFileRequest, -1, true, false);

    OctreeUtils::RawOctreeData data;
    qCDebug(octree) << "Reading octree data from" << _filename;
    QFile file(_filename);
    if (file.open(QIODevice::ReadOnly)) {
        QByteArray jsonData(file.readAll());
        file.close();
        if (!gunzip(jsonData, _cachedJSONData)) {
            _cachedJSONData = jsonData;
        }

        if (data.readOctreeDataInfoFromData(_cachedJSONData)) {
            qCDebug(octree) << "Current octree data: ID(" << data.id << ") DataVersion(" << data.dataVersion << ")";
            packet->writePrimitive(true);
            auto id = data.id.toRfc4122();
            packet->write(id);
            packet->writePrimitive(data.dataVersion);
        } else {
            _cachedJSONData.clear();
            qCWarning(octree) << "No octree data found";
            packet->writePrimitive(false);
        }
    } else {
        qCWarning(octree) << "Couldn't access file" << _filename << file.errorString();
        packet->writePrimitive(false);
    }

    qCDebug(octree) << "Sending OctreeDataFileRequest to DS";
    _dataFileRequestedFrom = domainHandler.getSockAddr();
    nodeList->sendPacket(std::move(packet), _dataFileRequestedFrom);
}

static void logDataFileReplyRefused() {
    static int refused = 0;
    ++refused;
    if (refused <= 10 || refused % 1000 == 0) {
        qCWarning(octree) << "Ignored an OctreeDataFileReply that didn't come from the domain server this entity server"
                          << "asked (" << refused << "so far)";
    }
}

void OctreePersistThread::handleOctreeDataFileReply(QSharedPointer<ReceivedMessage> message) {
    // the world comes only from the address start() sent its request to (the domain server's, IP and port, as it was
    // then). A message's parts are put together per sender address, so that address is every part's. Any other reply
    // is ignored before it touches the file or the tree; the domain server's own reply is still taken when it comes
    if (_dataFileRequestedFrom.isNull() || message->getSenderSockAddr() != _dataFileRequestedFrom) {
        logDataFileReplyRefused();
        return;
    }

    if (_initialLoadComplete) {
        qCWarning(octree) << "Received OctreeDataFileReply after initial load had completed";
        return;
    }

    bool includesNewData;
    message->readPrimitive(&includesNewData);
    QByteArray replacementData;
    OctreeUtils::RawOctreeData data;
    bool hasValidOctreeData { false };
    if (includesNewData) {
        _cachedJSONData.clear();
        replacementData = message->readAll();
        replaceData(replacementData);
        hasValidOctreeData = data.readOctreeDataInfoFromFile(_filename);
        qDebug() << "Got OctreeDataFileReply, new data sent";
    } else {
        qDebug() << "Got OctreeDataFileReply, current entity data is sufficient";
        
        OctreeUtils::RawEntityData data;
        qCDebug(octree) << "Reading octree data from" << _filename;
        if (data.readOctreeDataInfoFromData(_cachedJSONData)) {
            hasValidOctreeData = true;
            if (data.id.isNull()) {
                qCDebug(octree) << "Current octree data has a null id, updating";
                data.resetIdAndVersion();

                QFile file(_filename);
                if (file.open(QIODevice::WriteOnly)) {
                    auto entityData = data.toGzippedByteArray();
                    file.write(entityData);
                    file.close();
                } else {
                    qCDebug(octree) << "Failed to update octree data";
                }
            }
        }
    }

    quint64 loadStarted = usecTimestampNow();

    if (hasValidOctreeData) {
        qDebug() << "Setting entity version info to: " << data.id << data.dataVersion;
        _tree->setOctreeVersionInfo(data.id, data.dataVersion);
    }

    bool persistentFileRead;

    _tree->withWriteLock([&] {
        PerformanceWarning warn(true, "Loading Octree File", true);

        if (_cachedJSONData.isEmpty()) {
            persistentFileRead = _tree->readFromFile(_filename.toLocal8Bit().constData());
        } else {
            QDataStream jsonStream(_cachedJSONData);
            hifi::stream::pin(jsonStream);
            persistentFileRead = _tree->readFromStream(-1, jsonStream);
        }
        _tree->pruneTree();
    });

    _cachedJSONData.clear();
    quint64 loadDone = usecTimestampNow();
    _loadTimeUSecs = loadDone - loadStarted;

    _tree->clearDirtyBit(); // the tree is clean since we just loaded it

    unsigned long nodeCount = OctreeElement::getNodeCount();
    unsigned long internalNodeCount = OctreeElement::getInternalNodeCount();
    unsigned long leafNodeCount = OctreeElement::getLeafNodeCount();
    qCDebug(octree, "Nodes after loading scene %lu nodes %lu internal %lu leaves", nodeCount, internalNodeCount, leafNodeCount);

    bool wantDebug = false;
    if (wantDebug) {
        double usecPerGet = (double)OctreeElement::getGetChildAtIndexTime() 
                                / (double)OctreeElement::getGetChildAtIndexCalls();
        qCDebug(octree) << "getChildAtIndexCalls=" << OctreeElement::getGetChildAtIndexCalls()
                << " getChildAtIndexTime=" << OctreeElement::getGetChildAtIndexTime() << " perGet=" << usecPerGet;

        double usecPerSet = (double)OctreeElement::getSetChildAtIndexTime() 
                                / (double)OctreeElement::getSetChildAtIndexCalls();
        qCDebug(octree) << "setChildAtIndexCalls=" << OctreeElement::getSetChildAtIndexCalls()
                << " setChildAtIndexTime=" << OctreeElement::getSetChildAtIndexTime() << " perSet=" << usecPerSet;
    }

    _initialLoadComplete = true;

    // Since we just loaded the persistent file, we can consider ourselves as having just persisted
    _lastPersistCheck = std::chrono::steady_clock::now();

    if (replacementData.isNull()) {
        sendLatestEntityDataToDS();
    }

    QTimer::singleShot(TIME_BETWEEN_PROCESSING.count(), this, &OctreePersistThread::process);

    emit loadCompleted();
}


QString OctreePersistThread::getPersistFileMimeType() const {
    if (_persistAsFileType == "json") {
        return "application/json";
    } if (_persistAsFileType == "json.gz") {
        return "application/zip";
    }
    return "";
}

void OctreePersistThread::replaceData(QByteArray data) {
    backupCurrentFile();

    QFile currentFile { _filename };
    if (currentFile.open(QIODevice::WriteOnly)) {
        currentFile.write(data);
        qDebug() << "Wrote replacement data";
    } else {
        qWarning() << "Failed to write replacement data";
    }
}

// Return true if current file is backed up successfully or doesn't exist.
bool OctreePersistThread::backupCurrentFile() {
    // first take the current models file and move it to a different filename, appended with the timestamp
    QFile currentFile { _filename };
    if (currentFile.exists()) {
        static const QString FILENAME_TIMESTAMP_FORMAT = "yyyyMMdd-hhmmss";
        auto backupFileName = _filename + ".backup." + QDateTime::currentDateTime().toString(FILENAME_TIMESTAMP_FORMAT);

        if (currentFile.rename(backupFileName)) {
            qDebug() << "Moved previous models file to" << backupFileName;
            return true;
        } else {
            qWarning() << "Could not backup previous models file to" << backupFileName << "- removing replacement models file";
            return false;
        }
    }
    return true;
}

void OctreePersistThread::process() {
    _tree->preUpdate();
    _tree->update();

    auto now = std::chrono::steady_clock::now();
    auto timeSinceLastPersist = now - _lastPersistCheck;

    if (timeSinceLastPersist > _persistInterval) {
        _lastPersistCheck = now;
        persist();
    }

    QTimer::singleShot(TIME_BETWEEN_PROCESSING.count(), this, &OctreePersistThread::process);
}

void OctreePersistThread::aboutToFinish() {
    qCDebug(octree) << "Persist thread about to finish...";
    persist();
    qCDebug(octree) << "Persist thread done with about to finish...";
}

QByteArray OctreePersistThread::getPersistFileContents() const {
    QByteArray fileContents;
    QFile file(_filename);
    if (file.open(QIODevice::ReadOnly)) {
        fileContents = file.readAll();
    }
    return fileContents;
}

void OctreePersistThread::cleanupOldReplacementBackups() {
    static const QRegularExpression filenameRegex = regex_compat::exact(".*\\.backup\\.\\d{8}-\\d{6}$");
    QFileInfo persistFile { _filename };
    QDir backupDir { persistFile.absolutePath() };
    backupDir.setSorting(QDir::SortFlag::Time);
    backupDir.setFilter(QDir::Filter::Files);
    qDebug() << "Scanning backups for cleanup:" << backupDir.absolutePath();

    int count = 0;
    int64_t totalSize = 0;
    for (auto fileInfo : backupDir.entryInfoList()) {
        auto absPath = fileInfo.absoluteFilePath();
        qDebug() << "  Found:" << absPath;
        if (filenameRegex.match(absPath).hasMatch()) {
            if (count >= MAX_OCTREE_REPLACEMENT_BACKUP_FILES_COUNT || totalSize > MAX_OCTREE_REPLACEMENT_BACKUP_FILES_SIZE_BYTES) {
                qDebug() << "  Removing:" << absPath;
                QFile backup(absPath);
                if (backup.remove()) {
                    qDebug() << "  Removed backup:" << absPath;
                } else {
                    qWarning() << "  Failed to remove backup:" << absPath;
                }
            }
            totalSize += fileInfo.size();
            count++;
        }
    }
    qDebug() << "Found" << count << "backups";
}

void OctreePersistThread::persist() {
    if (_tree->isDirty() && _initialLoadComplete) {

        _tree->withWriteLock([&] {
            qCDebug(octree) << "pruning Octree before saving...";
            _tree->pruneTree();
            qCDebug(octree) << "DONE pruning Octree before saving...";
        });

        _tree->incrementPersistDataVersion();

        qCDebug(octree) << "Saving Octree data to:" << _filename;
        if (_tree->writeToFile(_filename.toLocal8Bit().constData(), nullptr, _persistAsFileType)) {
            _tree->clearDirtyBit(); // tree is clean after saving
            qCDebug(octree) << "DONE persisting Octree data to" << _filename;
        } else {
            qCWarning(octree) << "Failed to persist Octree data to" << _filename;
        }

        sendLatestEntityDataToDS();
    }
}

void OctreePersistThread::sendLatestEntityDataToDS() {
    qDebug() << "Sending latest entity data to DS";
    auto nodeList = DependencyManager::get<NodeList>();
    const DomainHandler& domainHandler = nodeList->getDomainHandler();

    QByteArray data;
    if (_tree->toJSON(&data, nullptr, true)) {
        // Past the size a world can be, the domain server would refuse it: it isn't sent, so the domain's copy and its
        // backups stay at the last save that fit, and the domain's admin pages say so (OctreeServer's stats). This
        // server's own file keeps every save.
        if (data.size() > message_limits::WORLD_FILE_BYTES) {
            static const auto REFUSED_SAVE_LINE_INTERVAL = std::chrono::minutes(10);
            auto now = std::chrono::steady_clock::now();
            if (_refusedSaveBytes == 0 || now - _lastRefusedSaveLine >= REFUSED_SAVE_LINE_INTERVAL) {
                _lastRefusedSaveLine = now;
                qCWarning(octree) << "The world file is" << data.size() << "bytes gzipped, over the"
                                  << message_limits::WORLD_FILE_BYTES << "bytes a world can be: it isn't sent to the"
                                  << "domain server, so its backups stop at the last save that fit."
                                  << "Make the world smaller to back it up again.";
            }
            _refusedSaveBytes = data.size();
            _refusedSaveAt = QDateTime::currentMSecsSinceEpoch();
            return;
        }
        if (_refusedSaveBytes != 0) {
            qCInfo(octree) << "The world file fits again (" << data.size() << "bytes gzipped): backed up again";
            _refusedSaveBytes = 0;
            _refusedSaveAt = 0;
        }
        auto message = NLPacketList::create(PacketType::OctreeDataPersist, QByteArray(), true, true);
        message->write(data);
        nodeList->sendPacketList(std::move(message), domainHandler.getSockAddr());
    } else {
        qCWarning(octree) << "Failed to persist octree to DS";
    }
}
