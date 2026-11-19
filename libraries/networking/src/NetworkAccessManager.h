//
//  NetworkAccessManager.h
//  libraries/networking/src
//
//  Created by Clement on 7/1/14.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_NetworkAccessManager_h
#define hifi_NetworkAccessManager_h

#include <QtNetwork/QAbstractNetworkCache>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkRequest>
#include <QtQml/QQmlNetworkAccessManagerFactory>

class QNetworkDiskCache;

/// Wrapper around QNetworkAccessManager to restrict at one instance by thread
class NetworkAccessManager : public QNetworkAccessManager {
    Q_OBJECT
public:
    static QNetworkAccessManager& getInstance();
protected:
    NetworkAccessManager(QObject* parent = Q_NULLPTR) : QNetworkAccessManager(parent) {}
    virtual QNetworkReply* createRequest(Operation op, const QNetworkRequest& request, QIODevice* device = Q_NULLPTR) override;
};

/// One disk cache serves every thread's QNetworkAccessManager (getInstance gives each thread its own manager), and a
/// QNetworkDiskCache is not thread-safe: two threads in it at once corrupt the item it keeps open and the inserts in
/// progress. Each manager, and anything else that uses the disk cache, gets its own LockedNetworkCache, which passes
/// every call on to the one disk cache under one lock. The disk cache itself is owned elsewhere (ResourceManager),
/// never by a manager. A write in progress (prepare(), then the caller writes, then insert()) is the one thing done
/// outside the lock, so at most one write per address is in progress at a time, and a remove() never cancels another
/// LockedNetworkCache's write (QNetworkDiskCache::remove cancels whichever write it finds for the address, freeing the
/// device another thread is still writing to). Nor does it cancel another load's write on the same manager: when
/// prepare() declines an address because it is being written, Qt's reply sends remove() for it at once, and that one
/// remove() is passed over.
class LockedNetworkCache : public QAbstractNetworkCache {
    Q_OBJECT
public:
    LockedNetworkCache(QNetworkDiskCache* diskCache, QObject* parent = nullptr);
    ~LockedNetworkCache();

    QNetworkCacheMetaData metaData(const QUrl& url) override;
    void updateMetaData(const QNetworkCacheMetaData& metaData) override;
    QIODevice* data(const QUrl& url) override;
    bool remove(const QUrl& url) override;
    qint64 cacheSize() const override;
    QIODevice* prepare(const QNetworkCacheMetaData& metaData) override;
    void insert(QIODevice* device) override;

    // removes the stored copy of an address, unless it is being written: that write's insert() replaces the copy, and
    // a remove() would cancel it. True when a stored copy went.
    bool removeStoredCopy(const QUrl& url);

    // the disk cache's own settings
    QString cacheDirectory() const;
    void setCacheDirectory(const QString& cacheDirectory);
    qint64 maximumCacheSize() const;
    void setMaximumCacheSize(qint64 size);

public slots:
    void clear() override;

private:
    // every call but remove() ends a decline's wait for its remove()
    void endDecline() const { _declinedUrl.clear(); }

    QNetworkDiskCache* _diskCache;
    // the address prepare() just declined because it is being written: the very next call, if it is remove() of that
    // address (Qt's reply sends it, QNetworkReplyHttpImpl), is passed over. The asset cache's writers (AssetUtils,
    // AssetClient) send no remove() after a decline, so theirs stays until the next call; no reply ever writes an atp:
    // or cache: address, so no owner's remove() of one can be passed over. Only under diskCacheMutex
    mutable QUrl _declinedUrl;
};

#endif // hifi_NetworkAccessManager_h