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
//  Both go only to addresses the caller allows, the first and every one a redirect names (a files host may answer
//  with the address of its storage), and neither keeps more bytes than it asked for, whatever the host sends.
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
const int MAX_HOPS = 5;     // the address and the redirects after it

// Says whether an address may be fetched at all. Asked for the first address and again for every address a redirect
// names, before anything is sent there: in the app, Darkride's own content hosts and no other
// (NetworkingConstants::isOurContentHost), so neither a wrong reply nor an address someone else wrote into a Model
// can send a request anywhere else.
using Allowed = std::function<bool(const QUrl&)>;

struct Fetched {
    int httpStatus { 0 };       // of the last answer; 0 when there was none
    bool networkError { false };
    bool refused { false };     // an address was not Allowed, or the redirects were too many: nothing was sent there
    bool tooLong { false };     // more than was asked for and may be kept: stopped, bytes empty
    QByteArray bytes;
    QString error;              // the network's own words, for the log
};

// true for the answers of a files host that mean "not for you, or not here": the file was made private or deleted.
// Any other failure (no network, a host in trouble) says nothing about the file.
inline bool saysPrivateOrGone(int httpStatus) {
    return httpStatus == 401 || httpStatus == 403 || httpStatus == 404;
}

// nothing of the builder's sign-in, and no redirect followed but by this file's own hand
inline QNetworkRequest plainRequest(const QUrl& address) {
    QNetworkRequest request(address);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    return request;
}

inline QNetworkRequest headerRequest(const QUrl& address) {
    QNetworkRequest request = plainRequest(address);
    request.setRawHeader("Range", QByteArray("bytes=0-") + QByteArray::number((int)hfm::collisionfile::HEADER_BYTES - 1));
    return request;
}

// the whole file, not from the cache and not into it
inline QNetworkRequest signedOutRequest(const QUrl& address) {
    QNetworkRequest request = plainRequest(address);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(SIGNED_OUT_TIMEOUT_MSECS);
    return request;
}

// One address, then the addresses its redirects name, each asked of allowed first. headerOnly: the first
// HEADER_BYTES are kept and the fetch stops there (a host that ignores the range sends the whole file); otherwise
// the whole file, stopped once it is longer than a collision file may be. What arrives is read once.
inline void fetch(QNetworkAccessManager& manager, const QUrl& address, const Allowed& allowed, bool headerOnly,
                  int hopsLeft, QObject* context, std::function<void(const Fetched&)> done) {
    if (hopsLeft <= 0 || !address.isValid() || !allowed(address)) {
        Fetched result;
        result.refused = true;
        result.error = hopsLeft <= 0 ? QStringLiteral("too many redirects") : QStringLiteral("not an address to fetch from");
        // as every other answer: never before this call returns
        QMetaObject::invokeMethod(context, [done, result] { done(result); }, Qt::QueuedConnection);
        return;
    }
    const qint64 wanted = (qint64)hfm::collisionfile::HEADER_BYTES;
    QNetworkReply* reply = manager.get(headerOnly ? headerRequest(address) : signedOutRequest(address));
    QObject::connect(reply, &QNetworkReply::readyRead, context, [reply, headerOnly, wanted] {
        if (reply->property("stopped").toBool()) {
            return;
        }
        if (headerOnly && reply->bytesAvailable() >= wanted) {
            reply->setProperty("header", reply->read(wanted));
            reply->setProperty("stopped", true);
            reply->abort();
        } else if (!headerOnly && reply->bytesAvailable() > (qint64)hfm::collisionfile::MAX_BYTES) {
            reply->setProperty("tooLong", true);
            reply->setProperty("stopped", true);
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, context,
            [reply, &manager, address, allowed, headerOnly, hopsLeft, context, done, wanted] {
        reply->deleteLater();
        Fetched result;
        result.httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QUrl next = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (result.httpStatus >= 300 && result.httpStatus < 400 && !next.isEmpty()) {
            fetch(manager, address.resolved(next), allowed, headerOnly, hopsLeft - 1, context, done);
            return;
        }
        const bool stopped = reply->property("stopped").toBool();
        result.tooLong = reply->property("tooLong").toBool();
        result.networkError = !stopped && reply->error() != QNetworkReply::NoError;
        result.error = reply->errorString();
        const bool answered = result.httpStatus == 200 || (headerOnly && result.httpStatus == 206);
        if (answered && !result.tooLong) {
            result.bytes = stopped ? reply->property("header").toByteArray() : reply->read(headerOnly ? wanted : reply->bytesAvailable());
        }
        done(result);
    });
}

// The file's first HEADER_BYTES in bytes, or fewer (none) when the address didn't give them.
inline void header(QNetworkAccessManager& manager, const QUrl& address, const Allowed& allowed, QObject* context,
                   std::function<void(const Fetched&)> done) {
    fetch(manager, address, allowed, true, MAX_HOPS, context, done);
}

// The whole file, read as the world's server reads it.
inline void signedOut(QNetworkAccessManager& manager, const QUrl& address, const Allowed& allowed, QObject* context,
                      std::function<void(const Fetched&)> done) {
    fetch(manager, address, allowed, false, MAX_HOPS, context, done);
}

// true when the signed-out fetch brought a file whose bytes are worth holding against its name
// (collisionfile::matchesName: a hash of the whole file, so on a worker thread)
inline bool gaveFile(const Fetched& fetched) {
    return fetched.httpStatus == 200 && !fetched.networkError && !fetched.refused && !fetched.tooLong;
}

// What the signed-out fetch came to, in plain words for the builder; empty when the world can read the file the
// address names. bytesMatchName: the bytes are the content their name promises (asked only when gaveFile()).
inline QString problem(const Fetched& fetched, bool bytesMatchName) {
    if (fetched.refused) {
        return QStringLiteral("Saved, but at an address the world won't read.");
    }
    if (saysPrivateOrGone(fetched.httpStatus)) {
        return QStringLiteral("Saved, but the file is private in My Files: make it public, then try again.");
    }
    if (fetched.tooLong || (gaveFile(fetched) && !bytesMatchName)) {
        return QStringLiteral("Saved, but the world reads a different file there. Try again in a moment.");
    }
    if (!gaveFile(fetched)) {
        return QStringLiteral("Saved, but the world can't read it yet. Try again in a moment.");
    }
    return QString();
}

}   // namespace collisionfetch

#endif // hifi_CollisionFetch_h
