//
//  HTTPRequestGuard.cpp
//  libraries/embedded-webserver/src
//
//  Created by servers on 2026-11-11.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "HTTPRequestGuard.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QUrl>

namespace http_request_guard {

bool pageIsProtected(bool adminSignInWithAdminList, const QString& username, const QString& storedPasswordHash) {
    return adminSignInWithAdminList || (!username.isEmpty() && !storedPasswordHash.isEmpty());
}

QHostAddress listenAddressFor(bool isProtected) {
    return isProtected ? QHostAddress(QHostAddress::AnyIPv4) : QHostAddress(QHostAddress::LocalHost);
}

bool basicCredentialsMatch(const QString& username, const QString& password,
                           const QString& storedUsername, const QString& storedPasswordHash) {
    // an empty stored hash never matches: QString() == "" is true in Qt, so without this a username with no password
    // let an empty password in
    if (storedUsername.isEmpty() || storedPasswordHash.isEmpty() || password.isEmpty()) {
        return false;
    }
    const QString passwordHash =
        QString::fromLatin1(QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Sha256).toHex());
    return username == storedUsername && passwordHash == storedPasswordHash;
}

bool isLoopbackPeer(const QHostAddress& peer) {
    if (peer.isLoopback()) {
        return true;
    }
    // ::ffff:127.0.0.1, in case this Qt doesn't count a mapped address as loopback
    bool isIPv4Mapped = false;
    const quint32 ipv4 = peer.toIPv4Address(&isIPv4Mapped);
    return isIPv4Mapped && QHostAddress(ipv4).isLoopback();
}

bool hostIsThisComputer(const QByteArray& hostHeader) {
    const QString host = QString::fromLatin1(hostHeader.trimmed()).toLower();
    if (host.isEmpty()) {
        return false;
    }

    QString name;
    QString rest;
    if (host.startsWith('[')) {
        const int end = host.indexOf(']');
        if (end < 0) {
            return false;
        }
        name = host.left(end + 1);
        rest = host.mid(end + 1);
    } else {
        const int colon = host.indexOf(':');
        name = colon < 0 ? host : host.left(colon);
        rest = colon < 0 ? QString() : host.mid(colon);
    }

    // any port: an SSH tunnel brings the page to another port on the owner's computer
    if (!rest.isEmpty()) {
        if (!rest.startsWith(':') || rest.size() == 1) {
            return false;
        }
        for (int i = 1; i < rest.size(); ++i) {
            if (!rest.at(i).isDigit()) {
                return false;
            }
        }
        bool isNumber = false;
        const int port = rest.mid(1).toInt(&isNumber);
        if (!isNumber || port < 1 || port > 65535) {
            return false;
        }
    }

    return name == QLatin1String("localhost") || name == QLatin1String("127.0.0.1") || name == QLatin1String("[::1]");
}

bool isStateChanging(QNetworkAccessManager::Operation operation) {
    return operation == QNetworkAccessManager::PostOperation || operation == QNetworkAccessManager::PutOperation ||
           operation == QNetworkAccessManager::DeleteOperation;
}

namespace {

// The URL's host and port, written as a Host header writes them, equals the request's Host header. Origin and
// Referer are compared this way: a page's origin carries the same host and port its requests carry in Host.
bool isTheRequestsOwnHost(const QByteArray& originOrReferer, const QByteArray& hostHeader) {
    const QUrl url(QString::fromLatin1(originOrReferer.trimmed()), QUrl::StrictMode);
    if (!url.isValid()) {
        return false;
    }
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https")) {
        return false;  // "null" lands here: no scheme
    }
    if (!url.userInfo().isEmpty()) {
        return false;
    }
    const QString urlHost = url.host(QUrl::FullyEncoded).toLower();
    if (urlHost.isEmpty()) {
        return false;
    }
    QString authority = urlHost.contains(':') ? "[" + urlHost + "]" : urlHost;
    if (url.port() != -1) {
        authority += ":" + QString::number(url.port());
    }
    const QString host = QString::fromLatin1(hostHeader.trimmed()).toLower();
    return !host.isEmpty() && authority == host;
}

}  // namespace

bool comesFromThePageItself(const Request& request) {
    if (!isStateChanging(request.operation)) {
        return true;
    }

    // a page can't set Sec-Fetch-Site, so it catches a browser that leaves Origin out
    const QByteArray site = request.secFetchSite.trimmed().toLower();
    if (!site.isEmpty() && site != "same-origin" && site != "none") {
        return false;
    }

    // each one that's present must be the page's own
    if (!request.origin.isEmpty() && !isTheRequestsOwnHost(request.origin, request.host)) {
        return false;
    }
    if (!request.referer.isEmpty() && !isTheRequestsOwnHost(request.referer, request.host)) {
        return false;
    }

    // both the page's own, or neither header: a program (curl, our scripts), not a page in a browser; it still needs
    // the password when the page is protected
    return true;
}

Verdict check(const Request& request, bool isProtected) {
    if (!isProtected) {
        if (!isLoopbackPeer(request.peer)) {
            return Verdict::NotThisComputer;
        }
        if (!hostIsThisComputer(request.host)) {
            return Verdict::NotLocalHost;
        }
    }
    if (!comesFromThePageItself(request)) {
        return Verdict::CrossSite;
    }
    return Verdict::Allow;
}

}  // namespace http_request_guard
