//
//  AssetUtils.h
//  libraries/networking/src
//
//  Created by Clément Brisset on 10/12/2015
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "AssetUtils.h"

#include <memory>

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QFileInfo> // for baseName
#include <QtNetwork/QAbstractNetworkCache>

#include "NetworkAccessManager.h"
#include "NetworkLogging.h"
#include "NetworkingConstants.h"
#include "RegexCompat.h"

#include "ResourceManager.h"

namespace AssetUtils {

// Extract the valid AssetHash portion from atp: URLs like "[atp:]HASH[.fbx][?query]"
// (or an invalid AssetHash if not found)
AssetHash extractAssetHash(const QString& input) {
    if (isValidHash(input)) {
        return input;
    }
    QString path = getATPUrl(input).path();
    QString baseName = QFileInfo(path).baseName();
    if (isValidHash(baseName)) {
        return baseName;
    }
    return AssetHash();
}

// Get the normalized ATP URL for a raw hash, /path or "atp:" input string.
QUrl getATPUrl(const QString& input) {
    QUrl url = input;
    if (!url.scheme().isEmpty() && url.scheme() != URL_SCHEME_ATP) {
        return QUrl();
    }
    // this strips extraneous info from the URL (while preserving fragment/querystring)
    QString path = url.toEncoded(
        QUrl::RemoveAuthority | QUrl::RemoveScheme |
        QUrl::StripTrailingSlash | QUrl::NormalizePathSegments
    );
    QString baseName = QFileInfo(url.path()).baseName();
    if (isValidPath(path) || isValidHash(baseName)) {
        return QUrl(QString("%1:%2").arg(URL_SCHEME_ATP).arg(path));
    }
    return QUrl();
}

QByteArray hashData(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

QByteArray loadFromCache(const QUrl& url) {
    if (auto cache = NetworkAccessManager::getInstance().cache()) {

        // caller is responsible for the deletion of the ioDevice, hence the unique_ptr
        if (auto ioDevice = std::unique_ptr<QIODevice>(cache->data(url))) {
            return ioDevice->readAll();
        }

    }

    return QByteArray();
}

void setCacheItemHeaders(QNetworkCacheMetaData& metaData) {
    QNetworkCacheMetaData::RawHeaderList headers;
    headers.append(QNetworkCacheMetaData::RawHeader(QByteArray("Content-Type"), QByteArray("application/octet-stream")));
    metaData.setRawHeaders(headers);
}

bool saveToCache(const QUrl& url, const QByteArray& file) {
    if (auto cache = NetworkAccessManager::getInstance().cache()) {
        // an item already there without headers (stored by an app before 1.1.5) is replaced by one with them
        const QNetworkCacheMetaData existing = cache->metaData(url);
        if (!existing.isValid() || existing.rawHeaders().isEmpty()) {
            QNetworkCacheMetaData metaData;
            metaData.setUrl(url);
            metaData.setSaveToDisk(true);
            metaData.setLastModified(QDateTime::currentDateTime());
            metaData.setExpirationDate(QDateTime()); // Never expires
            setCacheItemHeaders(metaData);

            // ioDevice is managed by the cache and should either be passed back to insert or remove!
            if (auto ioDevice = cache->prepare(metaData)) {
                ioDevice->write(file);
                cache->insert(ioDevice);
                return true;
            }
        }
    }
    
    return false;
}

bool isValidFilePath(const AssetPath& filePath) {
    static const QRegularExpression filePathRegex = regex_compat::exact(ASSET_FILE_PATH_REGEX_STRING);
    return filePathRegex.match(filePath).hasMatch();
}

bool isValidPath(const AssetPath& path) {
    static const QRegularExpression pathRegex = regex_compat::exact(ASSET_PATH_REGEX_STRING);
    return pathRegex.match(path).hasMatch();
}

bool isValidHash(const AssetHash& hash) {
    static const QRegularExpression hashRegex = regex_compat::exact(ASSET_HASH_REGEX_STRING);
    return hashRegex.match(hash).hasMatch();
}

} // namespace AssetUtils
