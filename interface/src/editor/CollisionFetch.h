//
//  CollisionFetch.h
//  interface/src/editor
//
//  The CollisionBaker's two fetches of a collision file (hfm/CollisionFile.h), apart from the app so they can be run
//  alone against a stand-in host:
//
//  - the header: the file's first 72 bytes, asked for by Range, which say what the file was made from;
//  - the signed-out fetch: the whole file, read as the world's physics server reads it, with nothing of the builder's
//    sign-in. A file only its owner can read would be a road nobody can drive on, so the baker records an address
//    only when this gives back the file the address names.
//
//  Both follow a redirect (a files host may answer with the address of its storage) and neither keeps more bytes
//  than it asked for, whatever the host sends.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CollisionFetch_h
#define hifi_CollisionFetch_h

#include <functional>

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <hfm/CollisionFile.h>

namespace collisionfetch {

const int SIGNED_OUT_TIMEOUT_MSECS = 30 * 1000;

inline bool isWebAddress(const QUrl& address) {
    return address.scheme() == QStringLiteral("http") || address.scheme() == QStringLiteral("https");
}

inline QNetworkRequest headerRequest(const QUrl& address) {
    QNetworkRequest request(address);
    request.setRawHeader("Range", QByteArray("bytes=0-") + QByteArray::number((int)hfm::collisionfile::HEADER_BYTES - 1));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    return request;
}

// no token, no cookies, no remembered log-in, not from the cache and not into it
inline QNetworkRequest signedOutRequest(const QUrl& address) {
    QNetworkRequest request(address);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(SIGNED_OUT_TIMEOUT_MSECS);
    return request;
}

// true for the answers of a files host that mean "not for you, or not here": the file was made private or deleted.
// Any other failure (no network, a host in trouble) says nothing about the file.
inline bool saysPrivateOrGone(int httpStatus) {
    return httpStatus == 401 || httpStatus == 403 || httpStatus == 404;
}

// Hands done the file's first HEADER_BYTES, or fewer (none) when the address didn't give them, and the host's answer
// (0 when there was none). A host that ignores the range sends the whole file: the fetch stops at the header's length.
inline void header(QNetworkAccessManager& manager, const QUrl& address, QObject* context,
                   std::function<void(const QByteArray&, int httpStatus)> done) {
    const qint64 wanted = (qint64)hfm::collisionfile::HEADER_BYTES;
    QNetworkReply* reply = manager.get(headerRequest(address));
    QObject::connect(reply, &QNetworkReply::readyRead, context, [reply, wanted] {
        if (reply->bytesAvailable() >= wanted) {
            reply->setProperty("header", reply->read(wanted));
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, context, [reply, wanted, done] {
        reply->deleteLater();
        QByteArray bytes = reply->property("header").toByteArray();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (bytes.isEmpty() && reply->error() == QNetworkReply::NoError) {
            bytes = reply->read(wanted);
        }
        done(status == 200 || status == 206 ? bytes : QByteArray(), status);
    });
}

struct SignedOut {
    int httpStatus { 0 };
    bool networkError { false };
    bool tooLong { false };     // more than a collision file may hold: stopped, bytes empty
    QByteArray bytes;
    QString error;              // the network's own words, for the log
};

inline void signedOut(QNetworkAccessManager& manager, const QUrl& address, QObject* context,
                      std::function<void(const SignedOut&)> done) {
    QNetworkReply* reply = manager.get(signedOutRequest(address));
    QObject::connect(reply, &QNetworkReply::readyRead, context, [reply] {
        QByteArray bytes = reply->property("bytes").toByteArray() + reply->readAll();
        if (bytes.size() > (qsizetype)hfm::collisionfile::MAX_BYTES) {
            reply->setProperty("bytes", QByteArray());
            reply->setProperty("tooLong", true);
            reply->abort();
            return;
        }
        reply->setProperty("bytes", bytes);
    });
    QObject::connect(reply, &QNetworkReply::finished, context, [reply, done] {
        reply->deleteLater();
        SignedOut result;
        result.httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        result.tooLong = reply->property("tooLong").toBool();
        result.networkError = reply->error() != QNetworkReply::NoError;
        result.error = reply->errorString();
        if (!result.tooLong) {
            result.bytes = reply->property("bytes").toByteArray() + reply->readAll();
        }
        done(result);
    });
}

// What the signed-out fetch came to, in plain words for the builder; empty when the world can read the file the
// address names. path: the address's path, whose last part is the file's name.
inline QString problem(const SignedOut& fetched, const QString& path) {
    if (saysPrivateOrGone(fetched.httpStatus)) {
        return QStringLiteral("It was saved to your My Files, but the file there is private, so vehicles can't drive "
                              "on this yet. Make the file public in My Files, then try again.");
    }
    if (fetched.tooLong) {
        return QStringLiteral("It was saved to your My Files, but what the world reads back there isn't the same file");
    }
    if (fetched.httpStatus != 200 || fetched.networkError) {
        return QStringLiteral("It was saved to your My Files, but the world can't read it there yet. Try again in a "
                              "moment.");
    }
    if (!hfm::collisionfile::matchesName(fetched.bytes, path)) {
        return QStringLiteral("It was saved to your My Files, but what the world reads back there isn't the same file");
    }
    return QString();
}

}   // namespace collisionfetch

#endif // hifi_CollisionFetch_h
