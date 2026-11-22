//
//  ResourceManager.h
//  libraries/networking/src
//
//  Created by Ryan Huffman on 2015/07/23
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_ResourceManager_h
#define hifi_ResourceManager_h

#include <functional>

#include <QNetworkDiskCache>
#include <QObject>
#include <atomic>

#include <QtCore/QMutex>
#include <QThread>

#include <DependencyManager.h>

#include "ResourceRequest.h"

class ResourceManager: public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

public:
    ResourceManager(bool atpSupportEnabled = true);
    ~ResourceManager();

    void setUrlPrefixOverride(const QString& prefix, const QString& replacement);
    QString normalizeURL(const QString& urlString);
    QUrl normalizeURL(const QUrl& url);
    /// The address with the mapped prefixes applied until it no longer changes: the one a download of it ends at,
    /// and so the one to judge. Empty when it never settles.
    QUrl settledURL(const QUrl& url);

    ResourceRequest* createResourceRequest(
        QObject* parent,
        const QUrl& url,
        const bool isObservable = true,
        const qint64 callerId = -1,
        const QString& extra = "");
    /// A request the server's owner asked for in its own settings (the entity server's edit filter): made as before
    /// ruleWorldContent, whatever its scheme or host. Only that one request; a world naming the same address is held
    /// to the rule as any other.
    ResourceRequest* createOwnerResourceRequest(
        QObject* parent,
        const QUrl& url,
        const bool isObservable = true,
        const qint64 callerId = -1,
        const QString& extra = "");

    void init();
    void cleanup();

    // Blocking call to check if a resource exists. This function uses a QEventLoop internally
    // to return to the calling thread so that events can still be processed.
    bool resourceExists(const QUrl& url);

    // adjust where we persist the cache
    void setCacheDir(const QString& cacheDir);

    /// Every http, https, ftp and file request made from now on is held to the script network rule, judged as from
    /// `origin` (ResourceRequest::setNetworkRule: each web hop judged, then sent to the address judged; a file of this
    /// machine refused unless it is one of the app's own scripts), and no prefix is mapped, for a process whose
    /// requests are all its scripts' (the entity script server: its scripts, their includes, the sounds they load).
    /// Set once, at the process's start.
    void ruleEveryWebRequest(const QUrl& origin);
    /// A server's world content (the entity server's Zone shapes, the physics server's Terrain files, and the like):
    /// every web request held to the network rule as ruleEveryWebRequest does, and nothing but http, https, atp and qrc
    /// made at all in this process: no file of this computer, no ftp, no other scheme. Once, at the server's start.
    void ruleWorldContent(const QUrl& origin);
    bool isWorldContentRuled();
    /// http, https, atp, qrc: the schemes a server's world content may name
    static bool isWorldContentScheme(const QString& scheme);

    QNetworkDiskCache* networkDiskCache = new QNetworkDiskCache();

private:
    ResourceRequest* makeRequest(QObject* parent, const QUrl& url, bool isObservable, qint64 callerId,
                                 const QString& extra, bool ownerRequest);

    QThread _thread;

    using PrefixMap = std::map<QString, QString>;

    bool _atpSupportEnabled;
    PrefixMap _prefixMap;
    QMutex _prefixMapLock;

    QUrl _everyWebRequestRuleOrigin;   // ruleEveryWebRequest; empty: none
    std::atomic<bool> _worldContentOnly { false };  // ruleWorldContent; read without the lock (the app never sets it)
    QMutex _ruleLock;

};

#endif
