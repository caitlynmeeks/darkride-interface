//
//  HTTPRequestGuard.h
//  libraries/embedded-webserver/src
//
//  The checks a world server's settings page makes on every request before anything else.
//
//  Until the page is protected (a settings password, or an admin sign-in with an admin list), it answers only its
//  own computer: the peer must be a loopback address, and the Host header must name this computer (localhost,
//  127.0.0.1 or [::1], any port). Protected or not, a request that changes something (POST, PUT, DELETE) must come
//  from the page itself: a Sec-Fetch-Site that's present must be "same-origin" or "none", and an Origin ("null"
//  included) or a Referer that's present must be the page's own. A request with neither Origin nor Referer comes
//  from a program, not a browser page, and goes on to the password check like any other.
//
//  Kept apart from the domain server so the tests can call it.
//
//  Created by servers on 2026-11-11.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_HTTPRequestGuard_h
#define hifi_HTTPRequestGuard_h

#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkAccessManager>

namespace http_request_guard {

enum class Verdict {
    Allow,
    NotThisComputer,  // the page isn't protected and the request came from another computer
    NotLocalHost,     // the page isn't protected and the Host header names something other than this computer
    CrossSite,        // a request that changes something didn't come from the page itself
};

struct Request {
    QHostAddress peer;
    QNetworkAccessManager::Operation operation { QNetworkAccessManager::GetOperation };
    QByteArray host;
    QByteArray origin;
    QByteArray referer;
    QByteArray secFetchSite;
};

/// The one test for "protected": an admin sign-in with an admin list, or a username with a non-empty stored password
/// hash. A username alone isn't a password.
bool pageIsProtected(bool adminSignInWithAdminList, const QString& username, const QString& storedPasswordHash);

/// Where the page listens: every IPv4 address when it's protected, 127.0.0.1 otherwise.
QHostAddress listenAddressFor(bool isProtected);

/// The Basic sign-in compare. Refuses when the stored username or password hash is empty, or when no password was
/// given.
bool basicCredentialsMatch(const QString& username, const QString& password,
                           const QString& storedUsername, const QString& storedPasswordHash);

/// 127.0.0.0/8 or ::1, also written as an IPv4-mapped IPv6 address (::ffff:127.0.0.1).
bool isLoopbackPeer(const QHostAddress& peer);

/// The Host header names this computer: localhost, 127.0.0.1 or [::1], with or without a port.
bool hostIsThisComputer(const QByteArray& hostHeader);

/// POST, PUT and DELETE change something; GET and HEAD only read.
bool isStateChanging(QNetworkAccessManager::Operation operation);

/// True unless the request changes something and its Sec-Fetch-Site, Origin or Referer shows another site.
bool comesFromThePageItself(const Request& request);

/// All of the checks, in order.
Verdict check(const Request& request, bool isProtected);

}  // namespace http_request_guard

#endif  // hifi_HTTPRequestGuard_h
