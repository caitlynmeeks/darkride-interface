//
//  ScriptNetworkPolicyTests.cpp
//
//  Created by scripting on 2026-10-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "ScriptNetworkPolicyTests.h"
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QHostInfo>
#include <QtNetwork/QNetworkInterface>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>

#include <memory>

#include <AccountManager.h>
#include <SettingKey.h>
#include <DependencyManager.h>
#include <HTTPResourceRequest.h>
#include <OAuthAccessToken.h>
#include <PathUtils.h>
#include <ResourceManager.h>
#include <ResourceRequest.h>
#include <ScriptCaller.h>
#include <ScriptNetworkPolicy.h>
#include <StatTracker.h>

QTEST_MAIN(ScriptNetworkPolicyTests)

void ScriptNetworkPolicyTests::privateAddresses_data() {
    QTest::addColumn<QString>("address");
    QTest::addColumn<bool>("isPrivate");
    QTest::newRow("loopback") << "127.0.0.1" << true;
    QTest::newRow("loopback, another") << "127.3.4.5" << true;
    QTest::newRow("this network") << "0.0.0.0" << true;
    QTest::newRow("10/8") << "10.20.30.40" << true;
    QTest::newRow("172.16/12 low") << "172.16.0.1" << true;
    QTest::newRow("172.16/12 high") << "172.31.255.254" << true;
    QTest::newRow("just past 172.16/12") << "172.32.0.1" << false;
    QTest::newRow("192.168/16") << "192.168.1.1" << true;
    QTest::newRow("link-local, cloud metadata") << "169.254.169.254" << true;
    QTest::newRow("carrier-grade NAT") << "100.64.0.1" << true;
    QTest::newRow("just past carrier-grade NAT") << "100.128.0.1" << false;
    QTest::newRow("benchmarking") << "198.18.0.1" << true;
    QTest::newRow("multicast") << "224.0.0.1" << true;
    QTest::newRow("broadcast") << "255.255.255.255" << true;
    QTest::newRow("public") << "8.8.8.8" << false;
    QTest::newRow("public, another") << "46.224.99.35" << false;
    QTest::newRow("IPv6 loopback") << "::1" << true;
    QTest::newRow("IPv6 unspecified") << "::" << true;
    QTest::newRow("IPv6 link-local") << "fe80::1" << true;
    QTest::newRow("IPv6 unique local") << "fd12:3456::1" << true;
    QTest::newRow("IPv6 site-local") << "fec0::1" << true;
    QTest::newRow("IPv6 multicast") << "ff02::1" << true;
    QTest::newRow("IPv4-mapped private") << "::ffff:10.0.0.1" << true;
    QTest::newRow("IPv4-mapped public") << "::ffff:8.8.8.8" << false;
    QTest::newRow("NAT64 private") << "64:ff9b::7f00:1" << true;
    QTest::newRow("NAT64 public") << "64:ff9b::808:808" << false;
    QTest::newRow("IPv6 public") << "2606:4700::6810:84e5" << false;
}

void ScriptNetworkPolicyTests::privateAddresses() {
    QFETCH(QString, address);
    QFETCH(bool, isPrivate);
    QHostAddress parsed(address);
    QVERIFY2(!parsed.isNull(), "the test's address did not parse");
    QCOMPARE(ScriptNetworkPolicy::isPrivateAddress(parsed), isPrivate);
}

void ScriptNetworkPolicyTests::localHostNames_data() {
    QTest::addColumn<QString>("host");
    QTest::addColumn<bool>("isLocal");
    QTest::newRow("localhost") << "localhost" << true;
    QTest::newRow("LOCALHOST") << "LOCALHOST" << true;
    QTest::newRow("under .localhost") << "app.localhost" << true;
    QTest::newRow(".local") << "printer.local" << true;
    QTest::newRow(".lan") << "nas.lan" << true;
    QTest::newRow(".home.arpa") << "router.home.arpa" << true;
    QTest::newRow("no dot") << "nas" << true;
    QTest::newRow("empty") << "" << true;
    QTest::newRow("public") << "api.example.com" << false;
    QTest::newRow("public with local-looking label") << "local.example.com" << false;
}

void ScriptNetworkPolicyTests::localHostNames() {
    QFETCH(QString, host);
    QFETCH(bool, isLocal);
    QCOMPARE(ScriptNetworkPolicy::isLocalHostName(host), isLocal);
}

void ScriptNetworkPolicyTests::localOrigins_data() {
    QTest::addColumn<QString>("origin");
    QTest::addColumn<bool>("isLocal");
    QTest::newRow("a file") << "file:///Users/someone/scripts/test.js" << true;
    QTest::newRow("a resource of the app") << "qrc:///scripts/system/x.js" << true;
    QTest::newRow("a bare path") << "/Users/someone/scripts/test.js" << false;    // not a URL: the engines give file URLs
    QTest::newRow("an embedded entity script's code") << "(function () { print('x'); })" << false;
    QTest::newRow("an embedded entity script") << "about:EmbeddedEntityScript" << false;
    QTest::newRow("served from this machine") << "http://127.0.0.1:8080/test.js" << true;
    QTest::newRow("served from localhost") << "http://localhost:8080/test.js" << true;
    QTest::newRow("served from the home network") << "http://192.168.1.10/test.js" << true;
    QTest::newRow("served from the internet") << "https://cdn.example.com/worlds/x.js" << false;
    QTest::newRow("served from a public address") << "http://46.224.99.35/x.js" << false;
    QTest::newRow("the world's asset server") << "atp:/scripts/x.js" << false;
    QTest::newRow("an entities engine itself") << "about:Entities" << false;
    QTest::newRow("unknown") << "" << false;
}

void ScriptNetworkPolicyTests::localOrigins() {
    QFETCH(QString, origin);
    QFETCH(bool, isLocal);
    QCOMPARE(ScriptNetworkPolicy::isLocalOrigin(QUrl(origin)), isLocal);
}

void ScriptNetworkPolicyTests::requestsFromTheNetwork_data() {
    QTest::addColumn<QString>("target");
    QTest::addColumn<bool>("allowed");
    QTest::addColumn<bool>("needsLookup");
    QTest::newRow("a public name") << "https://api.example.com/v1" << false << true;
    QTest::newRow("a public address") << "https://8.8.8.8/" << true << false;
    QTest::newRow("a public websocket") << "wss://api.example.com/socket" << false << true;
    QTest::newRow("the asset server") << "atp:/sounds/x.wav" << true << false;
    QTest::newRow("a local file") << "file:///etc/hosts" << false << false;
    QTest::newRow("ftp") << "ftp://example.com/x" << false << false;
    QTest::newRow("data") << "data:text/plain,hello" << false << false;
    QTest::newRow("no scheme") << "/api/x" << false << false;
    QTest::newRow("loopback") << "http://127.0.0.1:8798/mood" << false << false;
    QTest::newRow("IPv6 loopback") << "http://[::1]:8080/" << false << false;
    QTest::newRow("the home network") << "http://192.168.1.1/" << false << false;
    QTest::newRow("link-local") << "http://169.254.169.254/latest/meta-data/" << false << false;
    QTest::newRow("localhost") << "ws://localhost:43100/" << false << false;
    QTest::newRow("a .local name") << "http://printer.local/" << false << false;
    QTest::newRow("a name without a dot") << "http://nas/" << false << false;
    QTest::newRow("a decimal address") << "http://2130706433/" << false << false;    // QUrl reads it as 127.0.0.1
}

void ScriptNetworkPolicyTests::requestsFromTheNetwork() {
    QFETCH(QString, target);
    QFETCH(bool, allowed);
    QFETCH(bool, needsLookup);
    const QUrl origin("https://cdn.example.com/worlds/x.js");
    const auto decision = ScriptNetworkPolicy::check(QUrl(target), origin, ScriptNetworkPolicy::worldPlace());
    QCOMPARE(decision.allowed, allowed);
    QCOMPARE(decision.needsLookup, needsLookup);
    if (!allowed && !needsLookup) {
        QVERIFY2(!decision.reason.isEmpty(), "a refusal needs a reason");
    }
}

void ScriptNetworkPolicyTests::requestsFromLocalScripts() {
    // a local script keeps every address, the local ones and the files included; nothing is looked up first
    const QStringList origins { "file:///Users/someone/test.js", "http://127.0.0.1:8080/test.js",
                                "http://192.168.1.10/test.js" };
    const QStringList targets { "http://127.0.0.1:8798/mood", "ws://localhost:43100/", "file:///etc/hosts",
                                "https://api.example.com/v1", "http://192.168.1.1/" };
    for (const QString& origin : origins) {
        for (const QString& target : targets) {
            const auto decision = ScriptNetworkPolicy::check(QUrl(target), QUrl(origin), ScriptNetworkPolicy::worldPlace());
            QVERIFY2(decision.allowed && !decision.needsLookup,
                     qPrintable(origin + " -> " + target + " should be allowed at once"));
        }
    }
    // the same requests from a script on the network
    for (const QString& target : targets) {
        const auto decision = ScriptNetworkPolicy::check(QUrl(target), QUrl("https://cdn.example.com/x.js"), ScriptNetworkPolicy::worldPlace());
        QVERIFY2(!decision.allowed, qPrintable(target + " should not be allowed at once from the network"));
    }
}

void ScriptNetworkPolicyTests::resolvedAddresses() {
    QVERIFY(ScriptNetworkPolicy::checkAddresses({ QHostAddress("93.184.216.34") }, ScriptNetworkPolicy::Place::Remote).allowed);
    QVERIFY(ScriptNetworkPolicy::checkAddresses({ QHostAddress("93.184.216.34"), QHostAddress("2606:2800:220:1::1") }, ScriptNetworkPolicy::Place::Remote).allowed);
    // one private address among public ones refuses the name (a name may be made to answer with both)
    const auto mixed = ScriptNetworkPolicy::checkAddresses({ QHostAddress("93.184.216.34"), QHostAddress("127.0.0.1") }, ScriptNetworkPolicy::Place::Remote);
    QVERIFY(!mixed.allowed);
    QVERIFY(mixed.reason.contains("127.0.0.1"));
    QVERIFY(!ScriptNetworkPolicy::checkAddresses({}, ScriptNetworkPolicy::Place::Remote).allowed);
}

void ScriptNetworkPolicyTests::lookupOfAPublicName() {
    // decide() answers at once without a lookup, and later with one; here a name that is an address already
    bool called = false;
    ScriptNetworkPolicy::Decision got;
    ScriptNetworkPolicy::decide(QUrl("https://8.8.8.8/"), QUrl("https://cdn.example.com/x.js"), this,
                                [&](const ScriptNetworkPolicy::Decision& decision) { called = true; got = decision; },
                                ScriptNetworkPolicy::worldPlace());
    QVERIFY(called);
    QVERIFY(got.allowed);
    // localhost by name resolves to loopback: refused after the lookup, on this thread
    called = false;
    QEventLoop loop;
    ScriptNetworkPolicy::decide(QUrl("http://127.0.0.1.nip.io/"), QUrl("https://cdn.example.com/x.js"), this,
                                [&](const ScriptNetworkPolicy::Decision& decision) { called = true; got = decision; loop.quit(); },
                                ScriptNetworkPolicy::worldPlace());
    if (!called) {
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (!called) {
        QSKIP("no name lookup possible here (offline)");
    }
    QVERIFY(!got.allowed);     // either the lookup failed (refused) or it led to 127.0.0.1 (refused)
}

void ScriptNetworkPolicyTests::blockingDecisions() {
    QString reason;
    QVERIFY(ScriptNetworkPolicy::decideBlocking(QUrl("http://127.0.0.1:8080/x.json"), QUrl("file:///Users/someone/test.js"), reason, ScriptNetworkPolicy::worldPlace()));
    QVERIFY(!ScriptNetworkPolicy::decideBlocking(QUrl("http://127.0.0.1:8080/x.json"), QUrl("https://cdn.example.com/x.js"), reason, ScriptNetworkPolicy::worldPlace()));
    QVERIFY(!reason.isEmpty());
    QVERIFY(ScriptNetworkPolicy::decideBlocking(QUrl("https://8.8.8.8/x.json"), QUrl("https://cdn.example.com/x.js"), reason, ScriptNetworkPolicy::worldPlace()));
    QVERIFY(!ScriptNetworkPolicy::decideBlocking(QUrl("file:///etc/hosts"), QUrl("https://cdn.example.com/x.js"), reason, ScriptNetworkPolicy::worldPlace()));
    // a name: looked up here, on this thread; refused when it leads home or cannot be found
    QVERIFY(!ScriptNetworkPolicy::decideBlocking(QUrl("http://127.0.0.1.nip.io/"), QUrl("https://cdn.example.com/x.js"), reason, ScriptNetworkPolicy::worldPlace()));
}

// The app's own scripts: qrc, or a file in the app's scripts folder once both paths are canonical, so that a path which
// only starts in the folder, however it is spelled, doesn't count.
void ScriptNetworkPolicyTests::appScripts() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = QFileInfo(dir.path()).canonicalFilePath();
    QVERIFY(QDir(root).mkpath("app/scripts/sub"));
    QVERIFY(QDir(root).mkpath("app/scripts-other"));
    QVERIFY(QDir(root).mkpath("outside"));
    for (const QString& name : { "app/scripts/x.js", "app/scripts/sub/y.js", "app/scripts-other/x.js", "outside/z.js" }) {
        QFile file(root + "/" + name);
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const QString folder = root + "/app/scripts";
#ifdef Q_OS_WIN
    QProcess makeLink;
    makeLink.start("cmd.exe", { "/c", "mklink", "/J", QDir::toNativeSeparators(folder + "/link"),
                                QDir::toNativeSeparators(root + "/outside") });
    QVERIFY(makeLink.waitForFinished(10000));
    QVERIFY2(makeLink.exitStatus() == QProcess::NormalExit && makeLink.exitCode() == 0,
             makeLink.readAllStandardError().constData());
#else
    QVERIFY(QFile::link(root + "/outside", folder + "/link"));
#endif
    QVERIFY(QFileInfo::exists(folder + "/link/z.js"));  // the file is there through the link: the row tests what it says
    PathUtils::defaultScriptsLocation(folder);
    auto file = [](const QString& path) { return QUrl::fromLocalFile(path); };

    QVERIFY(ScriptNetworkPolicy::isAppScript(QUrl("qrc:///scripts/x.js")));
    QVERIFY(ScriptNetworkPolicy::isAppScript(file(folder)));
    QVERIFY(ScriptNetworkPolicy::isAppScript(file(folder + "/x.js")));
    QVERIFY(ScriptNetworkPolicy::isAppScript(file(folder + "/sub/y.js")));
    QVERIFY(ScriptNetworkPolicy::isAppScript(file(folder + "/sub/../x.js")));
    QVERIFY(ScriptNetworkPolicy::isAppScript(file(folder + "/not-there.js")));

    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(folder + "/../../outside/z.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(folder + "/sub/../../../outside/z.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(folder + "/../../outside/not-there.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(QUrl("file://" + folder + "/%2e%2e/%2E%2E/outside/z.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(QUrl("file://" + folder + "/..%2f..%2foutside/z.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(folder + "/..\\..\\outside\\z.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(QUrl("file://" + folder + "/..%5c..%5coutside%5cz.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(folder + "/link/z.js")));        // a link out of the folder
    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(folder + "/link")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(root + "/app/scripts-other/x.js")));   // a folder beside it, same start
    QVERIFY(!ScriptNetworkPolicy::isAppScript(file(root + "/outside/z.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(QUrl("https://example.invalid/scripts/x.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(QUrl("http://127.0.0.1/x.js")));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(QUrl()));
#ifdef Q_OS_WIN
    QVERIFY(QDir().rmdir(folder + "/link"));  // the link only; its target stays
#endif
}

void ScriptNetworkPolicyTests::testRequestsGoToTheCheckedAddress() {
    // a name's answers: all public, the first is the address; one private among them refuses the name
    const QHostAddress publicV4("93.184.216.34"), publicV6("2606:2800:220:1::1");
    ScriptNetworkPolicy::Decision decision = ScriptNetworkPolicy::checkAddresses({ publicV4, publicV6 }, ScriptNetworkPolicy::Place::Remote);
    QVERIFY(decision.allowed);
    QCOMPARE(decision.address, publicV4);
    QVERIFY(!ScriptNetworkPolicy::checkAddresses({ publicV4, QHostAddress("127.0.0.1") }, ScriptNetworkPolicy::Place::Remote).allowed);
    QVERIFY(!ScriptNetworkPolicy::checkAddresses({ publicV6, QHostAddress("::ffff:192.168.1.1") }, ScriptNetworkPolicy::Place::Remote).allowed);
    QVERIFY(!ScriptNetworkPolicy::checkAddresses({ QHostAddress("fe80::1") }, ScriptNetworkPolicy::Place::Remote).allowed);

    // pinned: the address in the URL, the name in the Host header (with a port that isn't the default) and for the
    // certificate and the handshake's name
    QNetworkRequest https(QUrl("https://example.com:8443/a?b=1"));
    ScriptNetworkPolicy::pin(https, decision);
    QCOMPARE(https.url().toString(), QString("https://93.184.216.34:8443/a?b=1"));
    QCOMPARE(https.rawHeader("Host"), QByteArray("example.com:8443"));
    QCOMPARE(https.peerVerifyName(), QString("example.com"));
    // the name goes in the Host header, so the request stays on HTTP/1.1 (Qt 6 would ask for HTTP/2)
    QCOMPARE(https.attribute(QNetworkRequest::Http2AllowedAttribute).toBool(), false);
    ScriptNetworkPolicy::Decision v6 = ScriptNetworkPolicy::checkAddresses({ publicV6 }, ScriptNetworkPolicy::Place::Remote);
    QNetworkRequest http(QUrl("http://example.com/"));
    ScriptNetworkPolicy::pin(http, v6);
    QCOMPARE(http.url().toString(), QString("http://[2606:2800:220:1::1]/"));
    QCOMPARE(http.rawHeader("Host"), QByteArray("example.com"));
    QVERIFY(http.peerVerifyName().isEmpty());
    // an address, a refusal, or a judgement without a lookup leave the request as it is
    QNetworkRequest literal(QUrl("http://93.184.216.34/"));
    ScriptNetworkPolicy::pin(literal, decision);
    QCOMPARE(literal.url().toString(), QString("http://93.184.216.34/"));
    QVERIFY(!literal.hasRawHeader("Host"));
    QNetworkRequest unjudged(QUrl("https://example.com/"));
    ScriptNetworkPolicy::pin(unjudged, ScriptNetworkPolicy::Decision());
    QCOMPARE(unjudged.url().toString(), QString("https://example.com/"));
}

void ScriptNetworkPolicyTests::testPinnedNameIsCheckedOnEveryRequest() {
    // two requests to one address, the second under a name its certificate doesn't carry: the connection the first
    // left open is not reused for it, and its certificate check fails (the connection cache is keyed on the name)
    const QHostInfo info = QHostInfo::fromName("example.com");
    if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
        QSKIP("no network");
    }
    const ScriptNetworkPolicy::Decision decision = ScriptNetworkPolicy::checkAddresses(info.addresses(), ScriptNetworkPolicy::Place::Remote);
    QVERIFY(decision.allowed);
    QNetworkAccessManager manager;
    auto fetch = [&manager](QNetworkRequest request) {
        QNetworkReply* reply = manager.get(request);
        QEventLoop loop;
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(15000, &loop, &QEventLoop::quit);
        loop.exec();
        const QNetworkReply::NetworkError error = reply->isFinished() ? reply->error() : QNetworkReply::TimeoutError;
        reply->deleteLater();
        return error;
    };
    QNetworkRequest good(QUrl("https://example.com/"));
    ScriptNetworkPolicy::pin(good, decision);
    const QNetworkReply::NetworkError first = fetch(good);
    if (first == QNetworkReply::TimeoutError || first == QNetworkReply::HostNotFoundError) {
        QSKIP("example.com not reachable");
    }
    QCOMPARE(first, QNetworkReply::NoError);
    QNetworkRequest wrong(QUrl("https://example.com/"));
    ScriptNetworkPolicy::pin(wrong, decision);
    wrong.setPeerVerifyName("not-example.invalid");
    QCOMPARE(fetch(wrong), QNetworkReply::SslHandshakeFailedError);
}

void ScriptNetworkPolicyTests::everyWebRequestRuled() {
    // a process whose web requests are all its scripts' (the entity script server): every http, https and ftp request
    // is held to the rule as from the network; its own files are not web requests
    ResourceManager manager(false);
    const QUrl origin("about:entity-server");
    auto made = [&manager](const QString& url) {
        return std::unique_ptr<ResourceRequest>(manager.createResourceRequest(nullptr, QUrl(url), false));
    };
    QVERIFY(!made("http://127.0.0.1:1/sound.wav")->isNetworkRuled());
    manager.ruleEveryWebRequest(origin);
    for (const char* url : { "http://127.0.0.1:1/sound.wav", "https://example.com/script.js", "ftp://example.com/a.wav" }) {
        auto request = made(url);
        QVERIFY2(request && request->isNetworkRuled(), url);
        QCOMPARE(request->networkRuleOrigin(), origin);
    }
}

void ScriptNetworkPolicyTests::worldLeft() {
    // security #32: a script of a world that was left reaches nothing more, wherever it came from (a local one too,
    // which keeps every address while its world is there)
    const int LEFT = 9301;
    const QUrl target("https://example.com/data");
    const QUrl local("file:///tmp/world/script.js");
    QVERIFY(ScriptNetworkPolicy::check(target, local, ScriptNetworkPolicy::Place::ThisComputer).allowed);
    ScriptCaller::retireWorld(LEFT);
    {
        ScriptCaller::WorldScope world(LEFT);
        for (const QUrl& origin : { local, QUrl("https://cdn.example.com/x.js") }) {
            const auto decision = ScriptNetworkPolicy::check(target, origin, ScriptNetworkPolicy::Place::ThisComputer);
            QVERIFY(!decision.allowed);
            QVERIFY(!decision.needsLookup);
            QVERIFY(decision.reason.contains("was left"));
        }
        QString reason;
        QVERIFY(!ScriptNetworkPolicy::decideBlocking(target, local, reason, ScriptNetworkPolicy::Place::ThisComputer));
        QVERIFY(reason.contains("was left"));
    }
    {
        ScriptCaller::WorldScope world(LEFT + 1);
        QVERIFY(ScriptNetworkPolicy::check(target, local, ScriptNetworkPolicy::Place::ThisComputer).allowed);
    }
}

void ScriptNetworkPolicyTests::ruledDownloadNeverCarriesTheLogin() {
    // security finding #82, with scripting: a download our files host refused (403) is asked again with the visitor's
    // login only when it is the client's own; a script's download (ruled) never is, whatever world the script is from
    if (!DependencyManager::isSet<StatTracker>()) {
        DependencyManager::set<StatTracker>();
    }
    DependencyManager::set<AccountManager>();
    // a stand-in files host, reached as the application's web proxy so that its name needs no lookup: it refuses a
    // request without the login and answers one with it, and keeps the login header of every request it saw
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QList<QByteArray> logins;
    const QByteArray body = "var secret = 1;";
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (QTcpSocket* socket = server.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            auto head = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, head, body, &logins] {
                head->append(socket->readAll());
                const int end = head->indexOf("\r\n\r\n");
                if (end < 0) {
                    return;
                }
                QByteArray login;
                for (const QByteArray& line : head->left(end).split('\n')) {
                    if (line.toLower().startsWith("authorization:")) {
                        login = line.mid(line.indexOf(':') + 1).trimmed();
                    }
                }
                logins.append(login);
                socket->write(login.isEmpty()
                    ? QByteArray("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                    : QByteArray("HTTP/1.1 200 OK\r\nContent-Type: application/javascript\r\nContent-Length: " +
                                 QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body));
                socket->disconnectFromHost();
            });
        }
    });
    qputenv("HIFI_METAVERSE_URL", "http://meta.test");
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", server.serverPort()));
    // a signed-in visitor
    OAuthAccessToken token;
    token.token = "visitor-token";
    DependencyManager::get<AccountManager>()->getAccountInfo().setAccessToken(token);
    const QUrl privateFile("http://files.meta.test/f/0123456789abcdef/secret.js");
    auto download = [&privateFile](bool ruled) {
        HTTPResourceRequest request(privateFile, ResourceRequest::IS_NOT_OBSERVABLE);
        if (ruled) {
            // a script's download (ruled)
            request.setNetworkRule(QUrl("https://example.invalid/world/entity.js"), ScriptNetworkPolicy::Place::ThisComputer);
        }
        QEventLoop loop;
        connect(&request, &ResourceRequest::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        request.send();
        loop.exec();
        return request.getState() == ResourceRequest::Finished ? request.getResult() : ResourceRequest::Timeout;
    };
    // the client's own download (a model the visitor placed): refused once, then asked again with the login
    QCOMPARE(download(false), ResourceRequest::Success);
    QCOMPARE(logins.size(), 2);
    QVERIFY(logins[0].isEmpty());
    QCOMPARE(logins[1], QByteArray("Bearer visitor-token"));
    // a script's download: refused, asked once, never with the login
    logins.clear();
    QCOMPARE(download(true), ResourceRequest::AccessDenied);
    QCOMPARE(logins.size(), 1);
    QVERIFY(logins[0].isEmpty());
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    qunsetenv("HIFI_METAVERSE_URL");
    DependencyManager::destroy<AccountManager>();
}

// The LAN world allow list: the addresses of computers of the person's own network whose worlds count as local.
void ScriptNetworkPolicyTests::lanWorldAllowListEntries_data() {
    QTest::addColumn<QString>("entry");
    QTest::addColumn<QStringList>("kept");      // the addresses the list holds, as QHostAddress writes them
    QTest::newRow("one IPv4 address") << "192.168.1.20" << QStringList { "192.168.1.20" };
    QTest::newRow("10/8, 172.16/12, 100.64/10") << "10.0.0.5, 172.20.1.2 100.100.1.1"
                                                << QStringList { "10.0.0.5", "172.20.1.2", "100.100.1.1" };
    QTest::newRow("IPv6 unique-local") << "fd12:3456::5" << QStringList { "fd12:3456::5" };
    QTest::newRow("IPv6 unique-local, a scope dropped") << "fd12:3456::5%en0" << QStringList { "fd12:3456::5" };
    QTest::newRow("IPv4 carried in IPv6") << "::ffff:192.168.1.20" << QStringList { "192.168.1.20" };
    QTest::newRow("twice, kept once") << "192.168.1.20,192.168.1.20" << QStringList { "192.168.1.20" };
    QTest::newRow("loopback: local anyway") << "127.0.0.1 ::1" << QStringList {};
    QTest::newRow("IPv6 link-local") << "fe80::1%en0" << QStringList {};
    QTest::newRow("IPv4 link-local") << "169.254.10.20" << QStringList {};
    QTest::newRow("public") << "203.0.113.5" << QStringList {};
    QTest::newRow("public IPv6") << "2001:db8::5" << QStringList {};
    QTest::newRow("unspecified") << "0.0.0.0" << QStringList {};
    QTest::newRow("broadcast") << "255.255.255.255" << QStringList {};
    QTest::newRow("multicast") << "224.0.0.1" << QStringList {};
    QTest::newRow("benchmarking") << "198.18.0.1" << QStringList {};
    QTest::newRow("a name") << "nas.local" << QStringList {};
    QTest::newRow("localhost") << "localhost" << QStringList {};
    QTest::newRow("a range") << "192.168.1.0/24" << QStringList {};
    QTest::newRow("a pattern") << "192.168.*.*" << QStringList {};
    QTest::newRow("short IPv4") << "10.1" << QStringList {};
    QTest::newRow("hex IPv4") << "0xC0.0xA8.1.20" << QStringList {};
    QTest::newRow("with a port") << "192.168.1.20:40102" << QStringList {};
    QTest::newRow("all of the network") << "all" << QStringList {};
    QTest::newRow("empty") << "  ,, " << QStringList {};
    QTest::newRow("one good among bad") << "nas.local 192.168.1.20 203.0.113.5" << QStringList { "192.168.1.20" };
}

void ScriptNetworkPolicyTests::lanWorldAllowListEntries() {
    QFETCH(QString, entry);
    QFETCH(QStringList, kept);
    QStringList shown;
    for (const QHostAddress& address : ScriptNetworkPolicy::parseLanWorldAllowList({ entry })) {
        shown.append(address.toString());
    }
    QCOMPARE(shown, kept);
}

void ScriptNetworkPolicyTests::lanWorldAllowListRefusals() {
    // a list from the setting (several entries, as the console gives an array), and a line for each entry left out
    // (none for loopback, which needs no place on the list)
    QStringList refused;
    const QList<QHostAddress> list = ScriptNetworkPolicy::parseLanWorldAllowList(
        { "192.168.1.20", "fe80::1%en0", "nas.local", "203.0.113.5", "127.0.0.1" }, &refused);
    QCOMPARE(list, QList<QHostAddress> { QHostAddress("192.168.1.20") });
    QCOMPARE(refused.size(), 3);
    QVERIFY2(refused[0].startsWith("\"fe80::1%en0\" left out: a link-local address"), qPrintable(refused[0]));
    QVERIFY2(refused[1].startsWith("\"nas.local\" left out: it isn't one computer's address"), qPrintable(refused[1]));
    QVERIFY2(refused[2].startsWith("\"203.0.113.5\" left out: only an address on a private network"), qPrintable(refused[2]));
}

// An address of a private network that is none of this computer's own (the rows below need another computer's).
static QString addressOfAnotherComputer(const QList<QHostAddress>& taken = {}) {
    const QList<QHostAddress> own = QNetworkInterface::allAddresses();
    for (const char* candidate : { "192.168.77.20", "10.77.77.20", "172.20.77.20", "192.168.78.21" }) {
        const QHostAddress address(candidate);
        if (!own.contains(address) && !taken.contains(address)) {
            return candidate;
        }
    }
    return QString();
}

void ScriptNetworkPolicyTests::worldAddresses() {
    using Place = ScriptNetworkPolicy::Place;
    const QList<QHostAddress> none;
    const QList<QHostAddress> trusted { QHostAddress("192.168.1.20"), QHostAddress("fd12:3456::5") };
    // this computer: with no list, and whatever a list holds
    for (const char* address : { "127.0.0.1", "127.3.4.5", "::1", "::ffff:127.0.0.1" }) {
        QVERIFY2(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress(address), none) == Place::ThisComputer, address);
        QVERIFY2(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress(address), trusted) == Place::ThisComputer, address);
    }
    // a computer of the network: trusted only when the person put it on the list (matched to the address, an IPv4
    // address carried in IPv6 as the IPv4 one), and then a trusted computer of the network, never this computer
    for (const char* address : { "192.168.1.20", "::ffff:192.168.1.20", "fd12:3456::5" }) {
        QVERIFY2(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress(address), none) == Place::Remote, address);
        QVERIFY2(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress(address), trusted) == Place::TrustedLan, address);
    }
    // another of the network, the network's other kinds, and the internet: remote, whatever the list holds
    for (const char* address : { "192.168.1.21", "10.0.0.5", "100.64.0.1", "169.254.169.254", "fe80::1", "fd12:3456::6",
                                 "203.0.113.5", "0.0.0.0" }) {
        QVERIFY2(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress(address), trusted) == Place::Remote, address);
    }
    QVERIFY(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress(), trusted) == Place::Remote);
}

void ScriptNetworkPolicyTests::worldAddressKindsAreJudgedBeforeTheList() {
    using Place = ScriptNetworkPolicy::Place;
    // a list made by hand, holding what parseLanWorldAllowList never lets in: no entry of these kinds makes a
    // trusted computer, and none makes this computer less than itself
    const QList<QHostAddress> made { QHostAddress("127.0.0.1"), QHostAddress("::1"), QHostAddress("169.254.10.10"),
                                     QHostAddress("fe80::1"), QHostAddress("0.0.0.0"), QHostAddress("224.0.0.251"),
                                     QHostAddress("203.0.113.5") };
    QVERIFY(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress("127.0.0.1"), made) == Place::ThisComputer);
    QVERIFY(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress("::1"), made) == Place::ThisComputer);
    for (const char* address : { "169.254.10.10", "fe80::1", "0.0.0.0", "224.0.0.251", "203.0.113.5" }) {
        QVERIFY2(ScriptNetworkPolicy::placeOfWorldAddress(QHostAddress(address), made) == Place::Remote, address);
    }
    // one of this computer's own addresses on its network is never another computer, listed or not
    int checked = 0;
    for (const QHostAddress& own : QNetworkInterface::allAddresses()) {
        QHostAddress plain(own);
        plain.setScopeId(QString());
        if (plain.isLoopback() || plain.isLinkLocal() || ScriptNetworkPolicy::parseLanWorldAllowList({ plain.toString() }).isEmpty()) {
            continue;
        }
        QVERIFY2(ScriptNetworkPolicy::placeOfWorldAddress(plain, { plain }) == Place::Remote, qPrintable(plain.toString()));
        ++checked;
    }
    if (checked == 0) {
        qInfo() << "no address of a private network on this computer: the own-address part ran on none";
    }
}

void ScriptNetworkPolicyTests::placesAreOrderedAndKeyed() {
    using Place = ScriptNetworkPolicy::Place;
    QVERIFY(static_cast<int>(Place::Remote) < static_cast<int>(Place::TrustedLan));
    QVERIFY(static_cast<int>(Place::TrustedLan) < static_cast<int>(Place::ThisComputer));
    QCOMPARE(ScriptNetworkPolicy::placeKey(Place::Remote), QString("remote"));
    QCOMPARE(ScriptNetworkPolicy::placeKey(Place::TrustedLan), QString("lan"));
    QCOMPARE(ScriptNetworkPolicy::placeKey(Place::ThisComputer), QString("local"));
}

void ScriptNetworkPolicyTests::onlyThisComputerLiftsTheRule() {
    using Place = ScriptNetworkPolicy::Place;
    const QUrl world("about:Entities");
    const QUrl fromTheWeb("https://cdn.example.com/x.js");
    const QUrl ownFile("file:///Users/someone/test.js");
    for (const QUrl& origin : { world, fromTheWeb }) {
        QVERIFY(ScriptNetworkPolicy::applies(origin, Place::Remote));
        QVERIFY(ScriptNetworkPolicy::applies(origin, Place::TrustedLan));
        QVERIFY(!ScriptNetworkPolicy::applies(origin, Place::ThisComputer));
    }
    // the person's own script keeps every address in every world
    for (Place place : { Place::Remote, Place::TrustedLan, Place::ThisComputer }) {
        QVERIFY(!ScriptNetworkPolicy::applies(ownFile, place));
    }
    // with no world (this test has none) the narrow name says no, and the place is Remote
    QVERIFY(!ScriptNetworkPolicy::isWorldLocal());
    QVERIFY(ScriptNetworkPolicy::worldPlace() == Place::Remote);
}

void ScriptNetworkPolicyTests::aTrustedComputersWorldIsHeldToTheRule() {
    using Place = ScriptNetworkPolicy::Place;
    // TrustedLan is judged as Remote for everything that isn't a web address of a listed computer: with no list set
    // in this test's environment, every row below is refused in both places and allowed for this computer's world
    if (!ScriptNetworkPolicy::lanWorldAllowList().isEmpty()) {
        QSKIP("this run has a LAN world allow list of its own; the row is for a run without one");
    }
    const QUrl origin("about:Entities");
    for (const char* target : { "http://127.0.0.1:8080/", "http://[::1]/", "http://localhost/", "http://192.168.1.20/",
                                "http://10.0.0.5:8080/x", "http://169.254.169.254/latest/", "http://[fe80::1]/",
                                "http://0.0.0.0/", "http://printer.local/", "http://nas/", "file:///etc/hosts",
                                "ws://127.0.0.1:9000/", "ws://192.168.1.20:9000/", "ftp://192.168.1.20/a" }) {
        for (Place place : { Place::Remote, Place::TrustedLan }) {
            const auto decision = ScriptNetworkPolicy::check(QUrl(target), origin, place);
            QVERIFY2(!decision.allowed && !decision.needsLookup, target);
        }
        QVERIFY2(ScriptNetworkPolicy::check(QUrl(target), origin, Place::ThisComputer).allowed, target);
    }
    for (const char* address : { "127.0.0.1", "::1", "192.168.1.20", "169.254.10.10", "fe80::1", "0.0.0.0", "10.0.0.5" }) {
        QVERIFY2(ScriptNetworkPolicy::isRefusedAddress(QHostAddress(address), Place::Remote), address);
        QVERIFY2(ScriptNetworkPolicy::isRefusedAddress(QHostAddress(address), Place::TrustedLan), address);
        QVERIFY2(!ScriptNetworkPolicy::checkAddresses({ QHostAddress("93.184.216.34"), QHostAddress(address) },
                                                      Place::TrustedLan).allowed, address);
    }
    // a public address: as for any world
    QVERIFY(!ScriptNetworkPolicy::isRefusedAddress(QHostAddress("93.184.216.34"), Place::TrustedLan));
    QVERIFY(ScriptNetworkPolicy::check(QUrl("https://203.0.113.9/x"), origin, Place::TrustedLan).allowed);
    QVERIFY(ScriptNetworkPolicy::check(QUrl("https://example.com/x"), origin, Place::TrustedLan).needsLookup);
    QVERIFY(ScriptNetworkPolicy::check(QUrl("atp:/scripts/x.js"), origin, Place::TrustedLan).allowed);
}

void ScriptNetworkPolicyTests::aTrustedComputersWorldReachesListedComputers() {
    using Place = ScriptNetworkPolicy::Place;
    // the list is read from the environment once per process: this row runs itself again as a child with one
    static const char* CHILD = "DARKRIDE_TEST_LISTED_COMPUTER";
    const QString listed = qEnvironmentVariable(CHILD);
    if (listed.isEmpty()) {
        const QString other = addressOfAnotherComputer();
        if (other.isEmpty()) {
            QSKIP("every candidate address is one of this computer's own");
        }
        QProcess child;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(CHILD, other);
        environment.insert(ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_ENV, QString("%1 127.0.0.1 169.254.10.10").arg(other));
        environment.remove("DARKRIDE_SCRIPT_NETWORK_STRICT");
        child.setProcessEnvironment(environment);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(), { "aTrustedComputersWorldReachesListedComputers" });
        QVERIFY(child.waitForFinished(60000));
        const QByteArray output = child.readAll();
        QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.constData());
        QVERIFY2(output.contains("PASS   : ScriptNetworkPolicyTests::aTrustedComputersWorldReachesListedComputers()"),
                 output.constData());
        return;
    }
    const QUrl origin("about:Entities");
    const QHostAddress computer(listed);
    QVERIFY(ScriptNetworkPolicy::lanWorldAllowList().contains(computer));
    const QString unlisted = addressOfAnotherComputer({ computer });
    QVERIFY(!unlisted.isEmpty());
    // the one thing more: the web schemes to a listed computer, by address
    for (const char* scheme : { "http", "https", "ws", "wss" }) {
        const QUrl target(QString("%1://%2:8080/x").arg(scheme, listed));
        QVERIFY2(ScriptNetworkPolicy::check(target, origin, Place::TrustedLan).allowed, qPrintable(target.toString()));
        // not for a world from anywhere else
        QVERIFY2(!ScriptNetworkPolicy::check(target, origin, Place::Remote).allowed, qPrintable(target.toString()));
    }
    QVERIFY(!ScriptNetworkPolicy::isRefusedAddress(computer, Place::TrustedLan));
    QVERIFY(!ScriptNetworkPolicy::isRefusedAddress(QHostAddress(QString("::ffff:%1").arg(listed)), Place::TrustedLan));
    QVERIFY(ScriptNetworkPolicy::isRefusedAddress(computer, Place::Remote));
    // a name: allowed when every answer is public or listed, and sent to the checked address
    const auto named = ScriptNetworkPolicy::checkAddresses({ computer }, Place::TrustedLan);
    QVERIFY(named.allowed);
    QCOMPARE(named.address, computer);
    QVERIFY(ScriptNetworkPolicy::checkAddresses({ QHostAddress("93.184.216.34"), computer }, Place::TrustedLan).allowed);
    QVERIFY(!ScriptNetworkPolicy::checkAddresses({ computer, QHostAddress(unlisted) }, Place::TrustedLan).allowed);
    QVERIFY(!ScriptNetworkPolicy::checkAddresses({ computer, QHostAddress("127.0.0.1") }, Place::TrustedLan).allowed);
    QVERIFY(!ScriptNetworkPolicy::checkAddresses({ computer }, Place::Remote).allowed);
    // everything else stays as for a world from the internet: another computer of the network, this computer, its
    // files, the other schemes, names that mean the network by their spelling
    const QStringList refused { QString("http://%1/").arg(unlisted), "http://127.0.0.1:8080/", "http://[::1]/",
                                "http://localhost/", "http://169.254.10.10/", "http://printer.local/", "http://nas/",
                                "file:///etc/hosts", QString("ftp://%1/a").arg(listed),
                                QString("file://%1/share/a").arg(listed) };
    for (const QString& target : refused) {
        const auto decision = ScriptNetworkPolicy::check(QUrl(target), origin, Place::TrustedLan);
        QVERIFY2(!decision.allowed && !decision.needsLookup, qPrintable(target));
    }
    // entries of the kinds the list never holds were left out of it, and stay refused
    QVERIFY(ScriptNetworkPolicy::isRefusedAddress(QHostAddress("127.0.0.1"), Place::TrustedLan));
    QVERIFY(ScriptNetworkPolicy::isRefusedAddress(QHostAddress("169.254.10.10"), Place::TrustedLan));
    // a file of this machine is never read by a ruled download of such a world
    QVERIFY(ScriptNetworkPolicy::applies(origin, Place::TrustedLan));
}

void ScriptNetworkPolicyTests::lanWorldAllowListSettingIsProtected() {
    // kept where no world's script reads or writes it (SettingKeyTests::protectedKeys: any spelling)
    QVERIFY(Setting::normalizedKey(ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_SETTING).startsWith("private/"));
    QVERIFY(Setting::isProtected(ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_SETTING));
    QCOMPARE(QString(ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_ENV), QString("DARKRIDE_LAN_WORLD_ALLOW_LIST"));
}
