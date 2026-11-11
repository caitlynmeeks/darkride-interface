//
//  HTTPRequestGuardTests.cpp
//  tests/embedded-webserver/src
//
//  Created by servers on 2026-11-11.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "HTTPRequestGuardTests.h"

#include <QtCore/QCryptographicHash>

#include <HTTPRequestGuard.h>

QTEST_MAIN(HTTPRequestGuardTests)

using namespace http_request_guard;

namespace {

const QByteArray PAGE_HOST = "localhost:40100";

QString sha256Hex(const QString& text) {
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex());
}

Request post(const QByteArray& origin = QByteArray(), const QByteArray& referer = QByteArray(),
             const QByteArray& secFetchSite = QByteArray(), const QByteArray& host = PAGE_HOST) {
    Request request;
    request.peer = QHostAddress(QHostAddress::LocalHost);
    request.operation = QNetworkAccessManager::PostOperation;
    request.host = host;
    request.origin = origin;
    request.referer = referer;
    request.secFetchSite = secFetchSite;
    return request;
}

}  // namespace

void HTTPRequestGuardTests::protectedNeedsAPasswordHash() {
    QVERIFY(!pageIsProtected(false, "", ""));
    QVERIFY(!pageIsProtected(false, "user", ""));  // a username alone isn't a password
    QVERIFY(!pageIsProtected(false, "", sha256Hex("secret")));
    QVERIFY(pageIsProtected(false, "user", sha256Hex("secret")));
    QVERIFY(pageIsProtected(true, "", ""));  // an admin sign-in with an admin list
}

void HTTPRequestGuardTests::listenAddressChoice() {
    QCOMPARE(listenAddressFor(true), QHostAddress(QHostAddress::AnyIPv4));
    QCOMPARE(listenAddressFor(false), QHostAddress(QHostAddress::LocalHost));
}

void HTTPRequestGuardTests::emptyStoredHashRefuses() {
    const QString hash = sha256Hex("secret");

    // "user:" against a username with no password: QString() == "" is true in Qt, and this let it in before
    QVERIFY(!basicCredentialsMatch("user", "", "user", ""));
    QVERIFY(!basicCredentialsMatch("user", "anything", "user", ""));
    QVERIFY(!basicCredentialsMatch("user", "", "user", QString()));

    QVERIFY(basicCredentialsMatch("user", "secret", "user", hash));
    QVERIFY(!basicCredentialsMatch("user", "Secret", "user", hash));
    QVERIFY(!basicCredentialsMatch("other", "secret", "user", hash));
    QVERIFY(!basicCredentialsMatch("user", "", "user", hash));
    QVERIFY(!basicCredentialsMatch("", "secret", "", hash));
}

void HTTPRequestGuardTests::loopbackPeers() {
    QVERIFY(isLoopbackPeer(QHostAddress("127.0.0.1")));
    QVERIFY(isLoopbackPeer(QHostAddress("127.5.6.7")));
    QVERIFY(isLoopbackPeer(QHostAddress("::1")));
    QVERIFY(isLoopbackPeer(QHostAddress("::ffff:127.0.0.1")));

    QVERIFY(!isLoopbackPeer(QHostAddress("192.168.1.5")));
    QVERIFY(!isLoopbackPeer(QHostAddress("::ffff:192.168.1.5")));
    QVERIFY(!isLoopbackPeer(QHostAddress("10.0.0.1")));
    QVERIFY(!isLoopbackPeer(QHostAddress("fe80::1")));
    QVERIFY(!isLoopbackPeer(QHostAddress("0.0.0.0")));
    QVERIFY(!isLoopbackPeer(QHostAddress()));
}

void HTTPRequestGuardTests::hostNames() {
    QVERIFY(hostIsThisComputer("localhost:40100"));
    QVERIFY(hostIsThisComputer("127.0.0.1:40100"));
    QVERIFY(hostIsThisComputer("[::1]:40100"));
    QVERIFY(hostIsThisComputer("LocalHost:40100"));
    QVERIFY(hostIsThisComputer("localhost"));
    QVERIFY(hostIsThisComputer("localhost:8080"));  // an SSH tunnel to another port
    QVERIFY(hostIsThisComputer(" localhost:40100 "));

    QVERIFY(!hostIsThisComputer(""));
    QVERIFY(!hostIsThisComputer("other.example:40100"));  // a name that isn't this computer
    QVERIFY(!hostIsThisComputer("localhost.other.example:40100"));
    QVERIFY(!hostIsThisComputer("127.0.0.1.nip.io:40100"));
    QVERIFY(!hostIsThisComputer("192.168.1.5:40100"));
    QVERIFY(!hostIsThisComputer("localhost:"));
    QVERIFY(!hostIsThisComputer("localhost:abc"));
    QVERIFY(!hostIsThisComputer("localhost:+40100"));
    QVERIFY(!hostIsThisComputer("localhost:0"));
    QVERIFY(!hostIsThisComputer("localhost:70000"));
    QVERIFY(!hostIsThisComputer("localhost:40100@other.example"));
    QVERIFY(!hostIsThisComputer("[::1"));
    QVERIFY(!hostIsThisComputer("[::1]x"));
    QVERIFY(!hostIsThisComputer("::1"));
}

void HTTPRequestGuardTests::anotherSitesOriginIsRefused() {
    QVERIFY(!comesFromThePageItself(post("http://other.example")));
    QCOMPARE(check(post("http://other.example"), true), Verdict::CrossSite);
    QCOMPARE(check(post("http://other.example"), false), Verdict::CrossSite);
}

void HTTPRequestGuardTests::nullOriginIsRefused() {
    QVERIFY(!comesFromThePageItself(post("null")));
    QCOMPARE(check(post("null"), true), Verdict::CrossSite);
}

void HTTPRequestGuardTests::crossSiteFetchWithoutOriginIsRefused() {
    QVERIFY(!comesFromThePageItself(post("", "", "cross-site")));
    QVERIFY(!comesFromThePageItself(post("", "", "same-site")));
    // Sec-Fetch-Site wins over a matching Origin
    QVERIFY(!comesFromThePageItself(post("http://localhost:40100", "", "cross-site")));
}

void HTTPRequestGuardTests::anotherSitesRefererIsRefused() {
    QVERIFY(!comesFromThePageItself(post("", "http://other.example/page.html")));
    // a Referer that's present is checked beside a matching Origin too
    QVERIFY(!comesFromThePageItself(post("http://localhost:40100", "http://other.example/page.html")));
}

void HTTPRequestGuardTests::noOriginOrRefererGoesOnToThePassword() {
    // a program, not a page: allowed here; the password check comes after (DomainServer::isAuthenticatedRequest)
    QVERIFY(comesFromThePageItself(post()));
    QCOMPARE(check(post(), false), Verdict::Allow);
    QCOMPARE(check(post(), true), Verdict::Allow);
}

void HTTPRequestGuardTests::thePagesOwnOriginPasses() {
    QVERIFY(comesFromThePageItself(post("http://localhost:40100")));
    QVERIFY(comesFromThePageItself(post("http://LOCALHOST:40100")));
    QVERIFY(comesFromThePageItself(post("http://localhost:40100", "http://localhost:40100/settings/")));
    QVERIFY(comesFromThePageItself(post("", "http://localhost:40100/settings/?action=sign-in")));
    QVERIFY(comesFromThePageItself(post("http://localhost:40100", "", "same-origin")));
    QVERIFY(comesFromThePageItself(post("", "", "none")));
    QVERIFY(comesFromThePageItself(post("http://[::1]:40100", "", "", "[::1]:40100")));
    QVERIFY(comesFromThePageItself(post("http://world.example", "", "", "world.example")));  // port 80
    QVERIFY(comesFromThePageItself(post("http://localhost:40140", "", "", "localhost:40140")));  // a tunnel
}

void HTTPRequestGuardTests::otherCrossSiteCases() {
    QVERIFY(!comesFromThePageItself(post("http://localhost:40101")));  // another port is another site
    QVERIFY(!comesFromThePageItself(post("http://127.0.0.1:40100")));  // the page was opened as localhost
    QVERIFY(!comesFromThePageItself(post("file://")));
    QVERIFY(!comesFromThePageItself(post("chrome-extension://abcdef")));
    QVERIFY(!comesFromThePageItself(post("http://user@localhost:40100")));
    QVERIFY(!comesFromThePageItself(post("not a url")));
    QVERIFY(!comesFromThePageItself(post("http://localhost:40100", "", "", "")));  // no Host to match

    Request put = post("http://other.example");
    put.operation = QNetworkAccessManager::PutOperation;
    QVERIFY(!comesFromThePageItself(put));
    Request remove = post("http://other.example");
    remove.operation = QNetworkAccessManager::DeleteOperation;
    QVERIFY(!comesFromThePageItself(remove));
}

void HTTPRequestGuardTests::readsAreNotChecked() {
    // GET and HEAD only read; another site can't read the answer
    Request get = post("http://other.example", "http://other.example/", "cross-site");
    get.operation = QNetworkAccessManager::GetOperation;
    QVERIFY(comesFromThePageItself(get));
    Request head = get;
    head.operation = QNetworkAccessManager::HeadOperation;
    QVERIFY(comesFromThePageItself(head));
}

void HTTPRequestGuardTests::checksInOrder() {
    Request fromLan;
    fromLan.peer = QHostAddress("192.168.1.5");
    fromLan.host = "192.168.1.20:40100";
    QCOMPARE(check(fromLan, false), Verdict::NotThisComputer);
    QCOMPARE(check(fromLan, true), Verdict::Allow);

    Request mapped = fromLan;
    mapped.peer = QHostAddress("::ffff:127.0.0.1");
    mapped.host = "localhost:40100";
    QCOMPARE(check(mapped, false), Verdict::Allow);

    Request otherName;
    otherName.peer = QHostAddress(QHostAddress::LocalHost);
    otherName.host = "other.example:40100";
    QCOMPARE(check(otherName, false), Verdict::NotLocalHost);
    QCOMPARE(check(otherName, true), Verdict::Allow);  // protected: the password stands in the way

    Request local;
    local.peer = QHostAddress(QHostAddress::LocalHost);
    local.host = PAGE_HOST;
    QCOMPARE(check(local, false), Verdict::Allow);

    // a restart is a change like any other
    Request restart = post("http://other.example");
    QCOMPARE(check(restart, false), Verdict::CrossSite);
    QCOMPARE(check(restart, true), Verdict::CrossSite);

    // from another computer before the page is protected: refused before the Origin is looked at
    Request lanPost = post("http://other.example");
    lanPost.peer = QHostAddress("192.168.1.5");
    QCOMPARE(check(lanPost, false), Verdict::NotThisComputer);
}
