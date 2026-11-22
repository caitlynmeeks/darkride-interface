//
//  SignInFailureTests.cpp
//  tests/networking/src
//
//  Created by servers on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SignInFailureTests.h"

#include <memory>

#include <QtCore/QElapsedTimer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <AccountManager.h>

QTEST_MAIN(SignInFailureTests)

namespace {

const int WAIT_MS = 5000;
const int SETTLE_MS = 400;  // time for anything that would follow an answer to go out

const QByteArray TOKEN = "/oauth/token";
const QByteArray REFUSED_GRANT =
    R"({"error":"invalid_grant","error_description":"Invalid username or password"})";
const QByteArray NEW_TOKEN =
    R"({"access_token":"tok-2","refresh_token":"ref-2","expires_in":2592000,"token_type":"Bearer"})";
const QByteArray WEB_PAGE = "<!doctype html><html><body>Welcome to the hotel's network. Sign in here.</body></html>";

struct Answer {
    int status { 404 };
    QByteArray body { "{}" };
    bool drop { false };    // close without an answer
    bool silent { false };  // keep the connection open and never answer
};

// A stand-in sign-in server on 127.0.0.1: every request gets the token path's answer (others a 404).
class StandIn {
public:
    explicit StandIn(const Answer& tokenAnswer) : _token(tokenAnswer) {
        _server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&_server, &QTcpServer::newConnection, [this] {
            while (QTcpSocket* socket = _server.nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
                    buffer->append(socket->readAll());
                    const int end = buffer->indexOf("\r\n\r\n");
                    if (end < 0) {
                        return;
                    }
                    const QList<QByteArray> lines = buffer->left(end).split('\n');
                    const QByteArray path = lines.value(0).trimmed().split(' ').value(1).split('?').value(0);
                    int length = 0;
                    for (int i = 1; i < lines.size(); ++i) {
                        const QByteArray line = lines[i].trimmed();
                        const int colon = line.indexOf(':');
                        if (line.left(colon).trimmed().toLower() == "content-length") {
                            length = line.mid(colon + 1).trimmed().toInt();
                        }
                    }
                    if (buffer->size() < end + 4 + length) {
                        return;
                    }
                    buffer->clear();
                    const Answer answer = path == TOKEN ? _token : Answer();
                    if (answer.silent) {
                        return;
                    }
                    if (answer.drop) {
                        socket->abort();
                        return;
                    }
                    socket->write("HTTP/1.1 " + QByteArray::number(answer.status) + " Stand-in\r\n"
                                  "Content-Length: " + QByteArray::number(answer.body.size()) + "\r\n"
                                  "Connection: close\r\n\r\n" + answer.body);
                    socket->disconnectFromHost();
                });
            }
        });
    }

    QUrl url() const { return QUrl(QString("http://127.0.0.1:%1").arg(_server.serverPort())); }

private:
    Answer _token;
    QTcpServer _server;
};

Answer answer(int status, const QByteArray& body) {
    Answer a;
    a.status = status;
    a.body = body;
    return a;
}

// a password sign-in against `url`: what the account manager said, in order ("because N", "failed", "complete")
QStringList signInAt(const QUrl& url, int waitMs = WAIT_MS) {
    AccountManager accountManager;
    accountManager.setAuthURL(url);
    QStringList said;
    QObject::connect(&accountManager, &AccountManager::loginFailedBecause,
                     [&said](int reason) { said << QString("because %1").arg(reason); });
    QObject::connect(&accountManager, &AccountManager::loginFailed, [&said] { said << "failed"; });
    QObject::connect(&accountManager, &AccountManager::loginComplete, [&said] { said << "complete"; });
    accountManager.requestAccessToken("someone", "not-their-password");
    QElapsedTimer timer;
    timer.start();
    while (said.isEmpty() && timer.elapsed() < waitMs) {
        QTest::qWait(10);
    }
    QTest::qWait(SETTLE_MS);
    return said;
}

// tokens given at launch (--tokens), with `url` as the account's address: what the account manager said, in order
QStringList tokensAtLaunch(const QUrl& url, const QString& tokens, bool* signedIn = nullptr) {
    // a path of its own for each call: the account file is keyed by the address, so no account another row saved
    // (a stand-in's port can come round again) is loaded here
    static int launches = 0;
    QUrl ownURL = url;
    ownURL.setPath(QString("/launch-%1").arg(++launches));
    AccountManager accountManager;
    accountManager.setAuthURL(ownURL);
    QStringList said;
    QObject::connect(&accountManager, &AccountManager::loginFailedBecause,
                     [&said](int reason) { said << QString("because %1").arg(reason); });
    QObject::connect(&accountManager, &AccountManager::loginFailed, [&said] { said << "failed"; });
    QObject::connect(&accountManager, &AccountManager::loginComplete, [&said] { said << "complete"; });
    accountManager.setAccessTokens(tokens);
    QTest::qWait(SETTLE_MS);
    if (signedIn) {
        *signedIn = accountManager.isLoggedIn();
    }
    return said;
}

// password sign-ins against each address in turn, on one account manager: the wait it says at each loginFailedBecause
QList<int> waitsSaid(const QList<QUrl>& urls) {
    AccountManager accountManager;
    QList<int> waits;
    QObject::connect(&accountManager, &AccountManager::loginFailedBecause,
                     [&waits, &accountManager](int) { waits << accountManager.loginRetryAfterSeconds(); });
    for (const auto& url : urls) {
        const int before = waits.size();
        accountManager.setAuthURL(url);
        accountManager.requestAccessToken("someone", "not-their-password");
        QElapsedTimer timer;
        timer.start();
        while (waits.size() == before && timer.elapsed() < WAIT_MS) {
            QTest::qWait(10);
        }
        QTest::qWait(SETTLE_MS);
    }
    return waits;
}

QStringList failedBecause(AccountManager::LoginFailure reason) {
    return { QString("because %1").arg((int)reason), "failed" };
}

}  // namespace

void SignInFailureTests::initTestCase() {
    // the account file stays in a folder of this test's own (PathUtils reads it once, at its first use)
    QVERIFY(_appData.isValid());
    qputenv("TIVOLI_APP_DATA_DIR", _appData.path().toLocal8Bit());
}

void SignInFailureTests::aRefusedNameOrPasswordSaysSo() {
    for (int status : { 400, 401 }) {
        StandIn standIn(answer(status, REFUSED_GRANT));
        QCOMPARE(signInAt(standIn.url()), failedBecause(AccountManager::WrongNameOrPassword));
    }
    // the metaverse's own check of the fields, before any lookup (a password under 6 characters): wrong, not "not ours"
    StandIn tooShort(answer(400, R"({"statusCode":400,"message":["Password cannot be less than 6 characters"],"error":"Bad Request"})"));
    QCOMPARE(signInAt(tooShort.url()), failedBecause(AccountManager::WrongNameOrPassword));
    StandIn plain(answer(401, R"({"statusCode":401,"message":"Unauthorized"})"));
    QCOMPARE(signInAt(plain.url()), failedBecause(AccountManager::WrongNameOrPassword));
}

void SignInFailureTests::nothingAtTheAddressSaysCantReach() {
    quint16 closedPort = 0;
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        closedPort = server.serverPort();
    }
    QCOMPARE(signInAt(QUrl(QString("http://127.0.0.1:%1").arg(closedPort))),
             failedBecause(AccountManager::CantReach));
}

void SignInFailureTests::aDroppedConnectionSaysCantReach() {
    Answer drop;
    drop.drop = true;
    StandIn standIn(drop);
    QCOMPARE(signInAt(standIn.url()), failedBecause(AccountManager::CantReach));
}

void SignInFailureTests::aWebPageSaysNotDarkride() {
    for (int status : { 200, 302, 403 }) {
        StandIn standIn(answer(status, WEB_PAGE));
        QCOMPARE(signInAt(standIn.url()), failedBecause(AccountManager::NotDarkride));
    }
}

void SignInFailureTests::aTokenAnswerMissingItsPartsSaysNotDarkride() {
    // this one used to fail without a word: the form waited for an answer that never came
    StandIn empty(answer(200, "{}"));
    QCOMPARE(signInAt(empty.url()), failedBecause(AccountManager::NotDarkride));
    StandIn noType(answer(200, R"({"access_token":"tok-2","expires_in":2592000})"));
    QCOMPARE(signInAt(noType.url()), failedBecause(AccountManager::NotDarkride));
}

void SignInFailureTests::theServersOwnTroubleSaysSo() {
    StandIn json(answer(500, R"({"statusCode":500,"message":"Internal server error"})"));
    QCOMPARE(signInAt(json.url()), failedBecause(AccountManager::ServerTrouble));
    StandIn page(answer(502, WEB_PAGE));
    QCOMPARE(signInAt(page.url()), failedBecause(AccountManager::ServerTrouble));
    StandIn grant(answer(503, R"({"error":"temporarily_unavailable"})"));
    QCOMPARE(signInAt(grant.url()), failedBecause(AccountManager::ServerTrouble));
    StandIn otherError(answer(200, R"({"error":"unsupported_grant_type"})"));
    QCOMPARE(signInAt(otherError.url()), failedBecause(AccountManager::ServerTrouble));
}

void SignInFailureTests::tooManyTriesSaysSo() {
    StandIn json(answer(429, R"({"statusCode":429,"message":"Too Many Requests"})"));
    QCOMPARE(signInAt(json.url()), failedBecause(AccountManager::TooManyTries));
    StandIn page(answer(429, WEB_PAGE));
    QCOMPARE(signInAt(page.url()), failedBecause(AccountManager::TooManyTries));
}

void SignInFailureTests::tooManyTriesSaysTheWaitAsked() {
    // the sign-in limit's answer: its whole seconds, at most 900; anything else says no wait (0)
    StandIn limit(answer(429, R"({"error":"too_many_tries","reason":"sign-in-limit","retry_after":120})"));
    StandIn long_(answer(429, R"({"error":"too_many_tries","retry_after":5000})"));
    StandIn fraction(answer(429, R"({"error":"too_many_tries","retry_after":12.5})"));
    StandIn text(answer(429, R"({"error":"too_many_tries","retry_after":"120"})"));
    StandIn zero(answer(429, R"({"error":"too_many_tries","retry_after":0})"));
    StandIn none(answer(429, R"({"statusCode":429,"message":"Too Many Requests"})"));
    StandIn page(answer(429, WEB_PAGE));
    QCOMPARE(waitsSaid({ limit.url(), long_.url(), fraction.url(), text.url(), zero.url(), none.url(), page.url() }),
             QList<int>({ 120, 900, 0, 0, 0, 0, 0 }));
    // read at loginFailedBecause, and back to 0 for the next try's other failure
    StandIn refused(answer(401, REFUSED_GRANT));
    QCOMPARE(waitsSaid({ limit.url(), refused.url() }), QList<int>({ 120, 0 }));
}

void SignInFailureTests::aBusyServerSaysSoWithItsWait() {
    // the metaverse's busy answer, as a 503 and as a 429: Busy, with the wait it asks
    const char* busy = R"({"error":"temporarily_unavailable","reason":"busy","retry_after":5,"error_description":"busy"})";
    StandIn busy503(answer(503, busy));
    QCOMPARE(signInAt(busy503.url()), failedBecause(AccountManager::Busy));
    StandIn busy429(answer(429, busy));
    QCOMPARE(signInAt(busy429.url()), failedBecause(AccountManager::Busy));
    QCOMPARE(waitsSaid({ busy503.url(), busy429.url() }), QList<int>({ 5, 5 }));
}

void SignInFailureTests::onlyABusyReasonOnA429Or5xxSaysBusy() {
    StandIn trouble(answer(503, R"({"error":"temporarily_unavailable"})"));
    QCOMPARE(signInAt(trouble.url()), failedBecause(AccountManager::ServerTrouble));
    StandIn limit(answer(429, R"({"error":"too_many_tries","reason":"sign-in-limit","retry_after":120})"));
    QCOMPARE(signInAt(limit.url()), failedBecause(AccountManager::TooManyTries));
    QCOMPARE(waitsSaid({ limit.url() }), QList<int>({ 120 }));
    // a refusal stays a refusal whatever reason it gives
    StandIn refused(answer(401, R"({"error":"invalid_grant","reason":"busy","retry_after":5})"));
    QCOMPARE(signInAt(refused.url()), failedBecause(AccountManager::WrongNameOrPassword));
    QCOMPARE(waitsSaid({ refused.url() }), QList<int>({ 0 }));
}

void SignInFailureTests::aGoodAnswerSignsIn() {
    StandIn standIn(answer(200, NEW_TOKEN));
    QCOMPARE(signInAt(standIn.url()), QStringList { "complete" });
}

void SignInFailureTests::aServerThatNeverAnswersSaysCantReachInTime() {
    Answer silent;
    silent.silent = true;
    StandIn standIn(silent);
    QElapsedTimer timer;
    timer.start();
    QStringList said = signInAt(standIn.url(), AccountManager::SIGN_IN_TIMEOUT_MS + 5000);
    const qint64 took = timer.elapsed();
    QCOMPARE(said, failedBecause(AccountManager::CantReach));
    QVERIFY2(took >= AccountManager::SIGN_IN_TIMEOUT_MS - 500 && took <= AccountManager::SIGN_IN_TIMEOUT_MS + 3000,
             qPrintable(QString("took %1 ms").arg(took)));
}

void SignInFailureTests::tokensAtLaunchWithoutAllTheirPartsSayNothing() {
    // the test harnesses start with --tokens "{}": signed out, no sign-in screen, and no "Sign-in failed" (#187)
    StandIn standIn(answer(200, NEW_TOKEN));
    for (const QString& tokens : { QString("{}"), QString(), QString("not json"),
                                   QString(R"({"access_token":"tok-2","expires_in":2592000})") }) {
        bool signedIn = true;
        QCOMPARE(tokensAtLaunch(standIn.url(), tokens, &signedIn), QStringList());
        QVERIFY2(!signedIn, qPrintable(tokens));
    }
}

void SignInFailureTests::wholeTokensAtLaunchSignIn() {
    StandIn standIn(answer(200, NEW_TOKEN));
    bool signedIn = false;
    QCOMPARE(tokensAtLaunch(standIn.url(), NEW_TOKEN, &signedIn), QStringList { "complete" });
    QVERIFY(signedIn);
}

void SignInFailureTests::tokensAtLaunchWithAnErrorStillFail() {
    StandIn standIn(answer(200, NEW_TOKEN));
    QCOMPARE(tokensAtLaunch(standIn.url(), REFUSED_GRANT), failedBecause(AccountManager::WrongNameOrPassword));
    QCOMPARE(tokensAtLaunch(standIn.url(), R"({"error":"temporarily_unavailable"})"),
             failedBecause(AccountManager::ServerTrouble));
}
