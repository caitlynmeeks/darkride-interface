//
//  WorldContentRuleTests.cpp
//
//  Created by servers on 2026-11-10.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "WorldContentRuleTests.h"
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QtCore/QDir>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <memory>
#include <DependencyManager.h>
#include <HTTPResourceRequest.h>
#include <NetworkingConstants.h>
#include <ResourceManager.h>
#include <ResourceRequest.h>
#include <StatTracker.h>

QTEST_MAIN(WorldContentRuleTests)

void WorldContentRuleTests::ourContentHosts_data() {
    QTest::addColumn<QString>("url");
    QTest::addColumn<bool>("ours");
    QTest::newRow("files host") << "https://files.vr.darkride.ai/f/abc/model.fbx" << true;
    QTest::newRow("CDN") << "https://cdn.darkride.ai/6ac7d393f04d7e7bd3da8994/t.ktx" << true;
    QTest::newRow("CDN, any case") << "https://CDN.Darkride.AI/a.png" << true;
    QTest::newRow("CDN, its port") << "https://cdn.darkride.ai:443/a.png" << true;
    QTest::newRow("CDN over plain http") << "http://cdn.darkride.ai/a.png" << false;
    QTest::newRow("CDN, another port") << "https://cdn.darkride.ai:8443/a.png" << false;
    QTest::newRow("files host over plain http") << "http://files.vr.darkride.ai/a.png" << false;
    QTest::newRow("a user name") << "https://cdn.darkride.ai@evil.example/a.png" << false;
    QTest::newRow("user info on ours") << "https://x@cdn.darkride.ai/a.png" << false;
    QTest::newRow("a longer name") << "https://cdn.darkride.ai.evil.example/a.png" << false;
    QTest::newRow("a name ending in ours") << "https://evilcdn.darkride.ai/a.png" << false;
    QTest::newRow("the metaverse itself") << "https://vr.darkride.ai/api/v1/places" << false;
    QTest::newRow("anyone's") << "https://raw.githubusercontent.com/a/b/c.png" << false;
    QTest::newRow("a file") << "file:///etc/hosts" << false;
    // builders' public files: one host, https on its default port, the exact name
    QTest::newRow("builders' host") << "https://files.darkrideusercontent.com/6ac7d393f04d7e7bd3da8994/model.fbx" << true;
    QTest::newRow("builders' host, any case") << "https://Files.DarkrideUserContent.COM/a.png" << true;
    QTest::newRow("builders' host, its port") << "https://files.darkrideusercontent.com:443/a.png" << true;
    QTest::newRow("builders' host over plain http") << "http://files.darkrideusercontent.com/a.png" << false;
    QTest::newRow("builders' host, another port") << "https://files.darkrideusercontent.com:8443/a.png" << false;
    QTest::newRow("user info on the builders' host") << "https://x@files.darkrideusercontent.com/a.png" << false;
    QTest::newRow("the builders' host as a user name") << "https://files.darkrideusercontent.com@evil.example/a.png"
                                                       << false;
    QTest::newRow("a longer builders' name") << "https://files.darkrideusercontent.com.evil.example/a.png" << false;
    QTest::newRow("a name ending in the builders' host") << "https://evilfiles.darkrideusercontent.com/a.png" << false;
    QTest::newRow("the builders' domain itself") << "https://darkrideusercontent.com/a.png" << false;
    QTest::newRow("another name in the builders' domain") << "https://www.darkrideusercontent.com/a.png" << false;
    QTest::newRow("the builders' name, another ending") << "https://files.darkrideusercontent.net/a.png" << false;
    QTest::newRow("the builders' name with a trailing dot") << "https://files.darkrideusercontent.com./a.png" << false;
    // Qt reads a percent-encoded dot in a host name as the dot: the address names the builders' host itself, and a
    // request for it goes there
    QTest::newRow("the builders' name, a dot percent-encoded") << "https://files%2Edarkrideusercontent.com/a.png"
                                                               << true;
}

void WorldContentRuleTests::ourContentHosts() {
    QFETCH(QString, url);
    QFETCH(bool, ours);
    QCOMPARE(NetworkingConstants::isOurContentHost(QUrl(url)), ours);
}

void WorldContentRuleTests::loginGoesOnlyToTheFilesHost() {
    // a private file's login (HTTPResourceRequest) goes to the files host and nowhere else: never to the CDN
    QVERIFY(NetworkingConstants::isMetaverseFilesHost(QUrl("https://files.vr.darkride.ai/f/abc/secret.js")));
    QVERIFY(!NetworkingConstants::isMetaverseFilesHost(QUrl("https://cdn.darkride.ai/f/abc/secret.js")));
    QVERIFY(!NetworkingConstants::isMetaverseFilesHost(QUrl("https://u@files.vr.darkride.ai/f/abc/secret.js")));
    // nor to the builders' host, which serves public files only
    QVERIFY(!NetworkingConstants::isMetaverseFilesHost(QUrl("https://files.darkrideusercontent.com/f/abc/secret.js")));
    QCOMPARE(NetworkingConstants::METAVERSE_FILES_HOST(), QString("files.vr.darkride.ai"));
}

void WorldContentRuleTests::worldContentSchemes() {
    // a server's world content: the web (ruled), the world's asset server and the program's own files are made;
    // a file of this computer, ftp and anything else are not made at all
    for (const char* scheme : { "http", "https", "atp", "qrc" }) {
        QVERIFY2(ResourceManager::isWorldContentScheme(scheme), scheme);
    }
    for (const char* scheme : { "file", "ftp", "tea", "data", "", "gopher" }) {
        QVERIFY2(!ResourceManager::isWorldContentScheme(scheme), scheme);
    }
    ResourceManager manager(false);
    auto made = [&manager](const QString& url) {
        return std::unique_ptr<ResourceRequest>(manager.createResourceRequest(nullptr, QUrl(url), false));
    };
    const QString localFile = QUrl::fromLocalFile(QDir::tempPath() + "/terrain.r16").toString();
    // before the rule: as always
    QVERIFY(made(localFile) != nullptr);
    QVERIFY(made("ftp://example.com/terrain.r16") != nullptr);
    manager.ruleWorldContent(QUrl("about:physics-server"));
    QVERIFY(manager.isWorldContentRuled());
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^Refused a world's file: address on this server"));
    QVERIFY(made(localFile) == nullptr);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^Refused a world's ftp: address on this server"));
    QVERIFY(made("ftp://example.com/terrain.r16") == nullptr);
    // a bare path is read as a file (ResourceManager::normalizeURL): refused too
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^Refused a world's"));
    QVERIFY(made("/etc/hosts") == nullptr);
    for (const char* url : { "http://127.0.0.1:1/terrain.r16", "https://example.com/zone.fbx" }) {
        auto request = made(url);
        QVERIFY2(request && request->isNetworkRuled(), url);
        QCOMPARE(request->networkRuleOrigin(), QUrl("about:physics-server"));
    }
}

void WorldContentRuleTests::ownerAddressAskedAsBefore() {
    // the entity server's own edit filter (its owner's settings): that one request is made as it always was; a world
    // naming the very same address is held to the rule as any other
    ResourceManager manager(false);
    manager.ruleWorldContent(QUrl("about:entity-server"));
    const QUrl file = QUrl::fromLocalFile(QDir::tempPath() + "/edit-filter.js");
    const QUrl localWeb("http://192.168.1.20/edit-filter.js");
    std::unique_ptr<ResourceRequest> ownerFile(manager.createOwnerResourceRequest(nullptr, file, false));
    QVERIFY(ownerFile != nullptr);
    std::unique_ptr<ResourceRequest> ownerWeb(manager.createOwnerResourceRequest(nullptr, localWeb, false));
    QVERIFY(ownerWeb && !ownerWeb->isNetworkRuled());
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^Refused a world's file: address on this server"));
    QVERIFY(manager.createResourceRequest(nullptr, file, false) == nullptr);
    std::unique_ptr<ResourceRequest> worldWeb(manager.createResourceRequest(nullptr, localWeb, false));
    QVERIFY(worldWeb && worldWeb->isNetworkRuled());
}

void WorldContentRuleTests::ourHostsOnlyNeedsTheRule() {
    // its redirects are judged only on the ruled path, so without the rule it is refused before anything is sent
    if (!DependencyManager::isSet<StatTracker>()) {
        DependencyManager::set<StatTracker>();
    }
    HTTPResourceRequest request(QUrl("https://cdn.darkride.ai/a.png"), ResourceRequest::IS_NOT_OBSERVABLE);
    request.setOurHostsOnly(true);
    QEventLoop loop;
    connect(&request, &ResourceRequest::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    request.send();
    if (request.getState() != ResourceRequest::Finished) {
        loop.exec();
    }
    QCOMPARE(request.getState(), ResourceRequest::Finished);
    QCOMPARE(request.getResult(), ResourceRequest::AccessDenied);
}

void WorldContentRuleTests::ourHostsOnlyJudgesEveryHop() {
    // a stand-in files host (files.meta.test, reached as the application's web proxy so that no name is looked up):
    // /start redirects to the path asked for in its query; every other path answers 200
    if (!DependencyManager::isSet<StatTracker>()) {
        DependencyManager::set<StatTracker>();
    }
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QList<QByteArray> asked;
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (QTcpSocket* socket = server.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            auto head = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, head, &asked] {
                head->append(socket->readAll());
                const int end = head->indexOf("\r\n\r\n");
                if (end < 0) {
                    return;
                }
                const QByteArray target = head->left(head->indexOf("\r\n")).split(' ').value(1);
                asked.append(target);
                const int to = target.indexOf("?to=");
                if (to >= 0) {
                    socket->write("HTTP/1.1 302 Found\r\nLocation: " + QByteArray::fromPercentEncoding(target.mid(to + 4)) +
                                  "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: 4\r\n"
                                  "Connection: close\r\n\r\nDATA");
                }
                socket->disconnectFromHost();
            });
        }
    });
    qputenv("HIFI_METAVERSE_URL", "http://meta.test");
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", server.serverPort()));
    auto fetch = [](const QUrl& url) {
        HTTPResourceRequest request(url, ResourceRequest::IS_NOT_OBSERVABLE);
        // judged as a world on this machine, so that the network rule itself allows every address here and only the
        // our-hosts test decides
        request.setNetworkRule(QUrl("about:physics-server"), ScriptNetworkPolicy::Place::ThisComputer);
        request.setOurHostsOnly(true);
        QEventLoop loop;
        connect(&request, &ResourceRequest::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        request.send();
        if (request.getState() != ResourceRequest::Finished) {   // a refusal before sending finishes at once
            loop.exec();
        }
        return request.getState() == ResourceRequest::Finished ? request.getResult() : ResourceRequest::Timeout;
    };
    // not ours at the first address: nothing is asked
    QCOMPARE(fetch(QUrl("http://elsewhere.test/a.r16")), ResourceRequest::AccessDenied);
    QCOMPARE(asked.size(), 0);
    // ours, redirected to ours: both hops asked, the file arrives
    QCOMPARE(fetch(QUrl("http://files.meta.test/start?to=" +
                        QUrl::toPercentEncoding("http://files.meta.test/landed.r16"))), ResourceRequest::Success);
    QCOMPARE(asked.size(), 2);
    // ours, redirected elsewhere: the first hop asked, the second refused before it is sent
    asked.clear();
    QCOMPARE(fetch(QUrl("http://files.meta.test/start?to=" +
                        QUrl::toPercentEncoding("http://elsewhere.test/b.r16"))), ResourceRequest::AccessDenied);
    QCOMPARE(asked.size(), 1);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    qunsetenv("HIFI_METAVERSE_URL");
}
