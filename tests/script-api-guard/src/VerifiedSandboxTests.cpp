//
//  VerifiedSandboxTests.cpp
//  tests/script-api-guard
//
//  Created by scripting on 2026-10-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Which entity script is running, as the WebAssembly engine's host records it (WasmScriptEngine::verifiedSandbox).
//  The JavaScript guest passes the running entity script's address with every include, require, script fetch and web
//  request; the host goes by the entity scripts it loaded itself and still runs, and any other address counts as the
//  entities engine itself, about:Entities, which is never local. Checked for each caller: Script.include's resolver,
//  Script.require's resolver, the script fetch both use, Http.createRequest and Sockets.createWebSocket. The guest's
//  __darkride helpers (includeFrom, resolvePathFrom, requireFrom, requireResolveFrom) pass a parent URL, never the
//  entity script's address, and come to these same calls.
//

#include "VerifiedSandboxTests.h"

#include <QtNetwork/QHostInfo>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QNetworkReply>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QMetaMethod>
#include <QtCore/QProcess>

#include <atomic>
#include <thread>

#include <AccountManager.h>
#include <AddressManager.h>
#include <AssetScriptingInterface.h>
#include <AudioScriptingInterface.h>
#include <DependencyManager.h>
#include <NodeList.h>
#include <PathUtils.h>
#include <ResourceCache.h>
#include <ResourceManager.h>
#include <RecordingScriptingInterface.h>
#include <AnimationCacheScriptingInterface.h>
#include <SoundCacheScriptingInterface.h>
#include <model-networking/ModelCacheScriptingInterface.h>
#include <ResourceScriptingInterface.h>
#include <platform/Platform.h>

#include <HttpRequestObject.h>
#include <ScriptApiPolicy.h>
#include <ConsoleScriptingInterface.h>
#include <controllers/impl/endpoints/InputEndpoint.h>
#include <controllers/impl/endpoints/ActionEndpoint.h>
#include <controllers/impl/RouteBuilderProxy.h>
#include <controllers/UserInputMapper.h>
#include <ScriptCache.h>
#include <ResourceRequestObserver.h>
#include <StatTracker.h>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <ScriptCaller.h>
#include <controllers/ScriptingInterface.h>
#include <ScriptNetworkPolicy.h>
#include <WasmScriptEngine.h>
#include <WebSocketObject.h>

QTEST_GUILESS_MAIN(VerifiedSandboxTests)

namespace {

const QUrl ENTITIES("about:Entities");
// a world on the internet: its entity script
const QUrl NETWORK_SCRIPT("https://example.invalid/world/entity.js");

// an entities engine with entity scripts recorded as the engine records them when it loads one (no guest is run)
class EntitiesEngine : public WasmScriptEngine {
public:
    EntitiesEngine() : WasmScriptEngine(ENTITY_CLIENT_SCRIPT, NO_SCRIPT, "about:Entities 1") {}
    void addEntityScript(const QUrl& sandbox, EntityScriptStatus status) {
        EntityScriptDetails details;
        details.status = status;
        details.scriptText = sandbox.toString();
        details.definingSandboxURL = sandbox;
        setEntityScriptDetails(EntityItemID(QUuid::createUuid()), details);
    }
};

// the same, with a call running from the instance named: a .wasm entity script's at the address given, the main (the
// JavaScript guest), a host the engine does not know, or none (no module is run)
class EntitiesEngineCalledByModule : public EntitiesEngine {
public:
    using Caller = WasmScriptEngine::Caller;  // an alias: MSVC refuses a using-declaration here (C2248)
    Caller caller { Caller::None };
    QUrl module;
    void calledBy(Caller by, const QUrl& moduleUrl = QUrl()) { caller = by; module = moduleUrl; }
protected:
    Caller callingInstance(QUrl& moduleUrl) const override { moduleUrl = module; return caller; }
};

// the engine's warning lines, as the script log shows them
class Warnings {
public:
    explicit Warnings(ScriptEngine& engine) {
        QObject::connect(&engine, &ScriptEngine::warningMessage, &_context,
                         [this](const QString& message, const QString&) { lines.append(message); });
    }
    QStringList lines;
private:
    QObject _context;
};

// the world the client is in, by its server's address: on the internet, on this machine, on another computer of the
// home network, and on one the person trusts (on the LAN world allow list, given by the environment in initTestCase)
const char* PUBLIC_WORLD = "203.0.113.5";
const char* THIS_MACHINE_WORLD = "127.0.0.1";
const char* HOME_NETWORK_WORLD = "192.168.1.20";
const char* TRUSTED_NETWORK_WORLD = "192.168.1.30";

// the world's server, at a port of the scripting sandbox's (nothing of a world that runs on this computer); no name, so
// the connection asks the server for nothing
// Whether the engine's scripts are judged in a world of this computer (the only place that lifts the network rule).
bool inAWorldOfThisComputer(const ScriptEngine& engine) {
    return engine.worldPlace() == ScriptNetworkPolicy::Place::ThisComputer;
}

void setWorldAddress(const char* address) {
    DependencyManager::get<NodeList>()->getDomainHandler().setSockAddr(HifiSockAddr(QHostAddress(address), 43102), QString());
}

// a world counts as local only once its server answered: connected, as the client is once it is in
void setWorld(const char* address) {
    setWorldAddress(address);
    // as NodeList does when the server's list arrives: the connection's copy begins, then the handler is connected
    DependencyManager::get<NodeList>()->getDomainHandler().takeDomainList();
    DependencyManager::get<NodeList>()->getDomainHandler().setIsConnected(true);
}

bool writeFile(const QString& path, const QByteArray& contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QString refusedFrom(const QUrl& origin, const QString& target) {
    return origin.toDisplayString() + " may not reach " + target + ":";
}

} // namespace

void VerifiedSandboxTests::initTestCase() {
    DependencyManager::set<ResourceManager>(false);
    // a real download (testRuledWaitersKeepTheirOwnRule fetches from a server of its own) reports to these two
    DependencyManager::set<ResourceRequestObserver>();
    DependencyManager::set<StatTracker>();
    QVERIFY(_dir.isValid());
    _root = QFileInfo(_dir.path()).canonicalFilePath();
    // a world served from this machine (its entity script a file here), and a folder beside it
    QVERIFY(QDir(_root).mkpath("world"));
    QVERIFY(QDir(_root).mkpath("outside"));
    QVERIFY(writeFile(_root + "/world/entity.js", "(function () {});"));
    QVERIFY(writeFile(_root + "/world/lib.js", "module.exports = 1;"));
    QVERIFY(writeFile(_root + "/outside/other.js", "module.exports = 2;"));
    // the app's own scripts, in a folder of the test's own
    QVERIFY(QDir(_root).mkpath("app/scripts/entities"));
    QVERIFY(writeFile(_root + "/app/scripts/entities/example.js", "(function () {});"));
    QVERIFY(writeFile(_root + "/app/scripts/entities/helper.js", "var helper = 1;"));
    PathUtils::defaultScriptsLocation(_root + "/app/scripts");
    // a world on the internet, unless a test says otherwise. The node list reaches for the account manager and the
    // platform description when it tries the world's domain server (its connect timer fires inside a test's wait on
    // a slow, unoptimized build), so both exist before it, as in the client
    platform::create();
    // read once, at the first world of the network the rule judges
    qputenv(ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_ENV, TRUSTED_NETWORK_WORLD);
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    setWorld(PUBLIC_WORLD);
}

void VerifiedSandboxTests::testClaims() {
    EntitiesEngine engine;
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    const QUrl loading("https://example.invalid/world/loading.js");
    const QUrl failed = QUrl::fromLocalFile(_root + "/outside/failed.js");
    const QUrl unloaded("http://127.0.0.1:8000/unloaded.js");
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);
    engine.addEntityScript(loading, EntityScriptStatus::LOADING);
    engine.addEntityScript(failed, EntityScriptStatus::ERROR_RUNNING_SCRIPT);
    engine.addEntityScript(unloaded, EntityScriptStatus::UNLOADED);

    // an entity script this engine runs, or is loading, is believed (a local one only in a world on this machine: the
    // world rule, testWorldRule)
    QCOMPARE(engine.verifiedSandbox(NETWORK_SCRIPT.toString()), NETWORK_SCRIPT);
    setWorld(THIS_MACHINE_WORLD);
    {
        EntitiesEngine local;
        local.addEntityScript(localScript, EntityScriptStatus::RUNNING);
        QCOMPARE(local.verifiedSandbox(localScript.toString()), localScript);
    }
    setWorld(PUBLIC_WORLD);
    QCOMPARE(engine.verifiedSandbox(loading.toString()), loading);
    QCOMPARE(engine.verifiedScriptOrigin(NETWORK_SCRIPT.toString()), NETWORK_SCRIPT);
    // no address: the engine itself; an entity script given as code keeps its about: name (never local)
    QCOMPARE(engine.verifiedSandbox(QString()), ENTITIES);
    QCOMPARE(engine.verifiedSandbox("about:EmbeddedEntityScript"), QUrl("about:EmbeddedEntityScript"));
    QVERIFY(!engine.verifiedSandbox("about:blank").isLocalFile());

    // addresses of no running entity script: files and folders here, this machine's and its network's, stopped scripts
    const QStringList unrecorded {
        "file:///",
        "file:///a/b.js",
        "file:///x.js",
        QUrl::fromLocalFile(_root + "/outside/").toString(),
        QUrl::fromLocalFile(_root + "/outside/other.js").toString(),
        QUrl::fromLocalFile(_root + "/world/").toString(),                    // the folder of a real one
        QUrl::fromLocalFile(_root + "/world/./entity.js").toString(),         // a real one, spelled otherwise
        localScript.toString() + "?x",
        failed.toString(),
        unloaded.toString(),
        "http://127.0.0.1:8000/entity.js",
        "http://localhost/entity.js",
        "http://192.168.1.10/entity.js",
        "https://example.invalid/world/",
        "qrc:///qml/Browser.qml",
        "not a url at all",
    };
    for (const QString& claim : unrecorded) {
        QCOMPARE(engine.verifiedSandbox(claim), ENTITIES);
        QCOMPARE(engine.verifiedScriptOrigin(claim), ENTITIES);
    }
}

void VerifiedSandboxTests::testAModuleNamesNoOrigin() {
    // a .wasm entity script is one script in an instance of its own: its requests count as its own address's,
    // whatever address it names; the JavaScript guest, which hosts many entity scripts, names the one running
    EntitiesEngineCalledByModule engine;
    const QUrl moduleScript("https://example.invalid/world/door.wasm");
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    engine.addEntityScript(moduleScript, EntityScriptStatus::RUNNING);
    engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);

    // control: no module calling (the guest), a running entity script's address is believed
    QCOMPARE(engine.verifiedSandbox(NETWORK_SCRIPT.toString()), NETWORK_SCRIPT);
    QCOMPARE(engine.verifiedScriptOrigin(NETWORK_SCRIPT.toString()), NETWORK_SCRIPT);

    engine.calledBy(EntitiesEngineCalledByModule::Caller::Main);
    QCOMPARE(engine.verifiedSandbox(NETWORK_SCRIPT.toString()), NETWORK_SCRIPT);

    engine.calledBy(EntitiesEngineCalledByModule::Caller::EntityModule, moduleScript);
    const QStringList named {
        NETWORK_SCRIPT.toString(),      // another running entity script's
        localScript.toString(),
        moduleScript.toString(),        // its own
        QString(),
        "about:EmbeddedEntityScript",
        "about:Entities",
        "file:///a/b.js",
        "http://127.0.0.1:8000/entity.js",
    };
    for (const QString& name : named) {
        QCOMPARE(engine.verifiedSandbox(name), moduleScript);
        QCOMPARE(engine.verifiedScriptOrigin(name), moduleScript);
    }
    // a module from this machine's files, in a world on the internet: no more than the engine itself (the world rule)
    const QUrl localModule = QUrl::fromLocalFile(_root + "/world/door.wasm");
    engine.calledBy(EntitiesEngineCalledByModule::Caller::EntityModule, localModule);
    QCOMPARE(engine.verifiedSandbox(NETWORK_SCRIPT.toString()), ENTITIES);
    QCOMPARE(engine.verifiedSandbox(localModule.toString()), ENTITIES);

    // a host the engine does not know (on none of its lists): the entities engine itself, whatever it names
    engine.calledBy(EntitiesEngineCalledByModule::Caller::Unknown);
    for (const QString& name : named) {
        QCOMPARE(engine.verifiedSandbox(name), ENTITIES);
        QCOMPARE(engine.verifiedScriptOrigin(name), ENTITIES);
    }

    // the guest calling again: as before
    engine.calledBy(EntitiesEngineCalledByModule::Caller::Main);
    QCOMPARE(engine.verifiedSandbox(NETWORK_SCRIPT.toString()), NETWORK_SCRIPT);
    QCOMPARE(engine.verifiedSandbox("file:///a/b.js"), ENTITIES);
}

void VerifiedSandboxTests::testClientEngineIgnoresClaims() {
    // a client script or an agent has no entity scripts, and its code is the engine's own: the address passed changes nothing
    WasmScriptEngine engine(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, "https://example.invalid/client.js");
    QVERIFY(engine.verifiedSandbox("file:///a/b.js").isEmpty());
    QCOMPARE(engine.verifiedScriptOrigin("file:///a/b.js"), QUrl("https://example.invalid/client.js"));
    QCOMPARE(engine.verifiedScriptOrigin("http://127.0.0.1/x.js"), QUrl("https://example.invalid/client.js"));
}

void VerifiedSandboxTests::testInclude() {
    EntitiesEngine engine;
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);
    const QString outside = QUrl::fromLocalFile(_root + "/outside/other.js").toString();
    const QString outsideFolder = QUrl::fromLocalFile(_root + "/outside/").toString();

    // with an unrecorded local address, a file outside the entity script's folder isn't included, by full URL or relative to a parent
    for (const QString& claim : { outside, outsideFolder, QString("file:///") }) {
        QVariantMap result = engine.resolveInclude(outside, NETWORK_SCRIPT.toString(), claim);
        QVERIFY2(!result.contains("url"), qPrintable(claim));
        QCOMPARE(result.value("reason").toString(), QString("outside of original entity script about:Entities"));
        result = engine.resolveInclude("other.js", outsideFolder, claim);
        QVERIFY2(!result.contains("url"), qPrintable(claim));
        QCOMPARE(result.value("reason").toString(), QString("outside of original entity script about:Entities"));
    }
    // the network script's own address: the same answer, under its own name
    QCOMPARE(engine.resolveInclude(outside, NETWORK_SCRIPT.toString(), NETWORK_SCRIPT.toString()).value("reason").toString(),
             "outside of original entity script " + NETWORK_SCRIPT.toString());
    // the control: in a world on this machine, the world's real local entity script includes its neighbour
    setWorld(THIS_MACHINE_WORLD);
    EntitiesEngine local;
    local.addEntityScript(localScript, EntityScriptStatus::RUNNING);
    const QVariantMap result = local.resolveInclude("lib.js", localScript.toString(), localScript.toString());
    QCOMPARE(result.value("url").toString(), QUrl::fromLocalFile(_root + "/world/lib.js").toString());
    setWorld(PUBLIC_WORLD);
}

void VerifiedSandboxTests::testRequire() {
    EntitiesEngine engine;
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);
    const QString outside = QUrl::fromLocalFile(_root + "/outside/other.js").toString();
    const QString outsideFolder = QUrl::fromLocalFile(_root + "/outside/").toString();

    for (const QString& claim : { outside, outsideFolder, QString("file:///") }) {
        // by full URL, relative to a parent, and relative to relativeTo
        for (const QVariantMap& result : { engine.resolveModule(outside, QString(), NETWORK_SCRIPT.toString(), claim),
                                           engine.resolveModule("./other.js", QString(), outside, claim),
                                           engine.resolveModule("./other.js", outsideFolder, NETWORK_SCRIPT.toString(), claim) }) {
            QVERIFY2(!result.contains("url"), qPrintable(claim));
            QVERIFY2(result.value("error").toString().contains("outside of origin script 'about:"),
                     qPrintable(result.value("error").toString()));
        }
    }
    // the control: in a world on this machine, the world's real local entity script requires its neighbour
    setWorld(THIS_MACHINE_WORLD);
    EntitiesEngine local;
    local.addEntityScript(localScript, EntityScriptStatus::RUNNING);
    const QVariantMap result = local.resolveModule("./lib.js", QString(), localScript.toString(), localScript.toString());
    QCOMPARE(result.value("url").toString(), QUrl::fromLocalFile(_root + "/world/lib.js").toString());
    setWorld(PUBLIC_WORLD);
}

void VerifiedSandboxTests::testFetch() {
    EntitiesEngine engine;
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    const QString outside = QUrl::fromLocalFile(_root + "/outside/other.js").toString();
    const QString outsideFolder = QUrl::fromLocalFile(_root + "/outside/").toString();

    // the fetch decides again, as it is reachable by name: refused, and the log names the engine as the asker
    for (const QString& claim : { outside, outsideFolder, QString("file:///") }) {
        warnings.lines.clear();
        const QVariantMap result = engine.fetchScript(outside, false, claim);
        QCOMPARE(result.value("status").toString(), QString("Refused"));
        QVERIFY(!result.value("success").toBool());
        QVERIFY(!result.contains("contents"));
        QCOMPARE(warnings.lines.size(), 1);
        QVERIFY2(warnings.lines[0].startsWith(refusedFrom(ENTITIES, QUrl(outside).toDisplayString())), qPrintable(warnings.lines[0]));
    }
    // the control: a recorded address is believed (the line names the entity script), and refused all the same
    warnings.lines.clear();
    QCOMPARE(engine.fetchScript(outside, false, NETWORK_SCRIPT.toString()).value("status").toString(), QString("Refused"));
    QCOMPARE(warnings.lines.size(), 1);
    QVERIFY2(warnings.lines[0].startsWith(refusedFrom(NETWORK_SCRIPT, QUrl(outside).toDisplayString())), qPrintable(warnings.lines[0]));
}

void VerifiedSandboxTests::testHttpRequest() {
    EntitiesEngine engine;
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    HttpRequestFactory factory(&engine);    // the engine's Http, as the guest's XMLHttpRequest calls it
    const QString outside = QUrl::fromLocalFile(_root + "/outside/other.js").toString();

    struct Case {
        QString claim;
        QUrl origin;    // what the request is judged as
        QString target;
    };
    const QList<Case> cases {
        { "file:///", ENTITIES, outside },
        { "file:///x.js", ENTITIES, "file:///a/b.js" },
        { outside, ENTITIES, "http://127.0.0.1:9/" },
        { "http://127.0.0.1:8000/entity.js", ENTITIES, "http://localhost:9/" },
        { "http://192.168.1.10/entity.js", ENTITIES, "http://192.168.1.1/" },
        { NETWORK_SCRIPT.toString(), NETWORK_SCRIPT, "http://127.0.0.1:9/" },     // the control
    };
    for (const Case& c : cases) {
        warnings.lines.clear();
        HttpRequestObject* request = factory.createRequest(c.claim);
        bool completed = false;
        QObject guard;   // the connection ends with this case: a late signal of the deferred-deleted sender cannot write to the dead flag
        QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
        request->open("GET", c.target);
        request->send();
        QTRY_VERIFY(completed);
        QCOMPARE(request->errorCode(), int(QNetworkReply::ContentAccessDenied));
        QCOMPARE(warnings.lines.size(), 1);
        QVERIFY2(warnings.lines[0].startsWith(refusedFrom(c.origin, QUrl(c.target).toDisplayString())), qPrintable(warnings.lines[0]));
        factory.dispose(request);
    }
}

void VerifiedSandboxTests::testHttpRequestAssetMethodAndFailureLine() {
    // in a world on this machine, so the network rule keeps every address and only the request's own outcome shows;
    // back to the internet world however the test ends
    setWorld(THIS_MACHINE_WORLD);
    struct BackToPublicWorld {
        ~BackToPublicWorld() { setWorld(PUBLIC_WORLD); }
    } backToPublicWorld;
    EntitiesEngine engine;
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    HttpRequestFactory factory(&engine);
    const QString local = "file:///x.js";

    int errorCode = 0;
    int status = 0;
    bool completedInSend = false;
    auto run = [&](const QString& method, const QString& target) {
        warnings.lines.clear();
        HttpRequestObject* request = factory.createRequest(local);
        bool completed = false;
        QObject guard;
        QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
        request->open(method, target);
        request->send();
        completedInSend = completed;
        QTRY_VERIFY_WITH_TIMEOUT(completed, 10000);
        errorCode = request->errorCode();
        status = request->status();
        factory.dispose(request);
    };

    // an atp: file is only read: another method fails after send() has returned, with one line that says so
    // (before: it went to Qt, which has no atp:, and failed with no line)
    run("POST", "atp:/folder/file.txt");
    if (QTest::currentTestFailed()) {
        return;
    }
    QVERIFY(!completedInSend);
    QCOMPARE(errorCode, int(QNetworkReply::ProtocolInvalidOperationError));
    QCOMPARE(warnings.lines.size(), 1);
    QCOMPARE(warnings.lines[0], QString("XMLHttpRequest: an atp: address can only be read (GET); other methods are not "
                                        "supported."));

    // no answer at all: one line with the scheme and the host only (the path and the query stay out of the log)
    QTcpServer closed;
    QVERIFY(closed.listen(QHostAddress::LocalHost));
    const quint16 closedPort = closed.serverPort();
    closed.close();
    run("GET", QString("http://127.0.0.1:%1/private/path?key=secret").arg(closedPort));
    if (QTest::currentTestFailed()) {
        return;
    }
    QCOMPARE(errorCode, int(QNetworkReply::ConnectionRefusedError));
    QCOMPARE(status, 0);
    QCOMPARE(warnings.lines.size(), 1);
    QCOMPARE(warnings.lines[0], QString("XMLHttpRequest to http://127.0.0.1:%1 failed: the connection was refused.").arg(closedPort));

    // an HTTP error is an answer the script reads: no line
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    connect(&server, &QTcpServer::newConnection, &server, [&server] {
        while (QTcpSocket* socket = server.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                socket->readAll();
                socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        }
    });
    run("GET", QString("http://127.0.0.1:%1/missing.json").arg(server.serverPort()));
    if (QTest::currentTestFailed()) {
        return;
    }
    QCOMPARE(status, 404);
    QCOMPARE(warnings.lines.size(), 0);
}

void VerifiedSandboxTests::testHttpRequestRedirectStaysOnTheWeb() {
    // a world on the internet, its script's request to a public address (reached through a stand-in web proxy on this
    // machine, so nothing leaves it): the redirect onto atp: is refused before it is followed, and the asset server
    // is never asked (the test's resource manager has no atp:, so a request that got there would fail)
    EntitiesEngine engine;
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    HttpRequestFactory factory(&engine);
    QTcpServer proxy;
    QVERIFY(proxy.listen(QHostAddress::LocalHost));
    int asked = 0;
    connect(&proxy, &QTcpServer::newConnection, &proxy, [&proxy, &asked] {
        while (QTcpSocket* socket = proxy.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            auto head = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, head, &asked] {
                head->append(socket->readAll());
                if (head->indexOf("\r\n\r\n") < 0) {
                    return;
                }
                ++asked;
                socket->write("HTTP/1.1 302 Found\r\nLocation: atp:/folder/file.txt\r\nContent-Length: 0\r\n"
                              "Connection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        }
    });
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", proxy.serverPort()));
    struct NoProxyAfter {
        ~NoProxyAfter() { QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy); }
    } noProxyAfter;

    const QString target = "http://203.0.113.10/start";
    HttpRequestObject* request = factory.createRequest(NETWORK_SCRIPT.toString());
    bool completed = false;
    QObject guard;
    QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
    request->open("GET", target);
    request->send();
    QTRY_VERIFY_WITH_TIMEOUT(completed, 10000);
    QCOMPARE(asked, 1);
    QCOMPARE(request->errorCode(), int(QNetworkReply::ContentAccessDenied));
    QCOMPARE(warnings.lines.size(), 1);
    QVERIFY2(warnings.lines[0].startsWith(refusedFrom(NETWORK_SCRIPT, QUrl(target).toDisplayString())),
             qPrintable(warnings.lines[0]));
    QVERIFY2(warnings.lines[0].contains("a redirect to an address that is not a web address"), qPrintable(warnings.lines[0]));
    factory.dispose(request);
}

void VerifiedSandboxTests::testWebSocket() {
    EntitiesEngine engine;
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    WebSocketFactory factory(&engine);      // the engine's Sockets, as the guest's WebSocket calls it

    struct Case {
        QString claim;
        QUrl origin;
        QString target;
    };
    const QList<Case> cases {
        { "file:///", ENTITIES, "ws://127.0.0.1:9/" },
        { QUrl::fromLocalFile(_root + "/outside/other.js").toString(), ENTITIES, "ws://192.168.1.1:9/" },
        { "http://127.0.0.1:8000/entity.js", ENTITIES, "ws://localhost:9/" },
        { NETWORK_SCRIPT.toString(), NETWORK_SCRIPT, "ws://127.0.0.1:9/" },       // the control
    };
    for (const Case& c : cases) {
        warnings.lines.clear();
        WebSocketObject* socket = factory.createWebSocket(c.target, c.claim);
        bool errored = false;
        QObject guard;   // the connection ends with this case: a late signal of the deferred-deleted sender cannot write to the dead flag
        QObject::connect(socket, &WebSocketObject::errored, &guard, [&errored] { errored = true; });
        QTRY_VERIFY(errored);
        QCOMPARE(warnings.lines.size(), 1);
        QVERIFY2(warnings.lines[0].startsWith(refusedFrom(c.origin, QUrl(c.target).toDisplayString())), qPrintable(warnings.lines[0]));
        factory.dispose(socket);
    }
}


void VerifiedSandboxTests::testWorldRule() {
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    const QUrl appScript = QUrl::fromLocalFile(_root + "/app/scripts/entities/example.js");
    const QUrl machineScript("http://127.0.0.1:8000/entity.js");
    const QString lib = QUrl::fromLocalFile(_root + "/world/lib.js").toString();

    // a world on the internet: no entity script is local, whatever its own address
    {
        EntitiesEngine engine;
        for (const QUrl& url : { localScript, appScript, machineScript, NETWORK_SCRIPT }) {
            engine.addEntityScript(url, EntityScriptStatus::RUNNING);
        }
        QVERIFY(!engine.entityScriptsMayBeLocal());
        QVERIFY(!inAWorldOfThisComputer(engine));
        QCOMPARE(engine.verifiedSandbox(localScript.toString()), ENTITIES);
        QCOMPARE(engine.verifiedSandbox(appScript.toString()), ENTITIES);
        QCOMPARE(engine.verifiedSandbox(machineScript.toString()), ENTITIES);
        QCOMPARE(engine.verifiedSandbox(NETWORK_SCRIPT.toString()), NETWORK_SCRIPT);
        QCOMPARE(engine.verifiedScriptOrigin(localScript.toString()), ENTITIES);
        QCOMPARE(engine.effectiveSandbox(QUrl("qrc:///scripts/x.js")), ENTITIES);
        QCOMPARE(engine.effectiveSandbox(QUrl("about:EmbeddedEntityScript")), QUrl("about:EmbeddedEntityScript"));
        // the local entity script reaches no file beside it
        QCOMPARE(engine.resolveInclude("lib.js", localScript.toString(), localScript.toString()).value("reason").toString(),
                 QString("outside of original entity script about:Entities"));
        QVERIFY(engine.resolveModule("./lib.js", QString(), localScript.toString(), localScript.toString()).contains("error"));
        QCOMPARE(engine.fetchScript(lib, false, localScript.toString()).value("status").toString(), QString("Refused"));
        // an app script run as an entity script has what any script of the world has: no file here (the network rule
        // refuses file addresses, the app's own scripts too, as for every script from the internet since 1.1.1)
        QVERIFY(!engine.resolveInclude("helper.js", appScript.toString(), appScript.toString()).contains("url"));
        QVERIFY(!engine.resolveInclude(lib, appScript.toString(), appScript.toString()).contains("url"));
        QCOMPARE(engine.fetchScript(lib, false, appScript.toString()).value("status").toString(), QString("Refused"));
    }

    // a world on this machine: as before, a local entity script keeps every file
    setWorld(THIS_MACHINE_WORLD);
    {
        EntitiesEngine engine;
        engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);
        QVERIFY(engine.entityScriptsMayBeLocal());
        QVERIFY(inAWorldOfThisComputer(engine));
        QCOMPARE(engine.verifiedSandbox(localScript.toString()), localScript);
        QCOMPARE(engine.resolveInclude("../outside/other.js", localScript.toString(), localScript.toString()).value("url").toString(),
                 QUrl::fromLocalFile(_root + "/outside/other.js").toString());
        // held one way: once the engine has served a world on the internet, a local world doesn't change that
        setWorld(PUBLIC_WORLD);
        QCOMPARE(engine.verifiedSandbox(localScript.toString()), ENTITIES);
        setWorld(THIS_MACHINE_WORLD);
        QCOMPARE(engine.verifiedSandbox(localScript.toString()), ENTITIES);
        QVERIFY(!engine.entityScriptsMayBeLocal());
        QVERIFY(!inAWorldOfThisComputer(engine));
    }
    // a world on another computer of the home network is never local, trusted or not: no entity script of it is a
    // file of this machine
    for (const char* world : { HOME_NETWORK_WORLD, TRUSTED_NETWORK_WORLD }) {
        setWorld(world);
        EntitiesEngine engine;
        QVERIFY2(!engine.entityScriptsMayBeLocal(), world);
        QCOMPARE(engine.verifiedSandbox(localScript.toString()), ENTITIES);
    }
    setWorld(PUBLIC_WORLD);

    // a client script is the visitor's own: its file keeps its rights in any world
    {
        WasmScriptEngine engine(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, localScript.toString());
        QCOMPARE(engine.verifiedScriptOrigin(QString()), localScript);
        QCOMPARE(engine.effectiveSandbox(localScript), localScript);
    }
}

void VerifiedSandboxTests::testWorldRuleOnRequests() {
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    const QUrl appScript = QUrl::fromLocalFile(_root + "/app/scripts/entities/example.js");
    const QStringList targets { "http://127.0.0.1:9/", "http://192.168.1.1/", "file:///a/b.js" };

    // a world on the internet: a local or app entity script's requests are held to the rule, as the entities engine's
    EntitiesEngine engine;
    engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);
    engine.addEntityScript(appScript, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    HttpRequestFactory requests(&engine);
    WebSocketFactory sockets(&engine);
    for (const QUrl& script : { localScript, appScript }) {
        for (const QString& target : targets) {
            warnings.lines.clear();
            HttpRequestObject* request = requests.createRequest(script.toString());
            bool completed = false;
            QObject guard;   // the connection ends with this case: a late signal of the deferred-deleted sender cannot write to the dead flag
            QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
            request->open("GET", target);
            request->send();
            QTRY_VERIFY(completed);
            QCOMPARE(request->errorCode(), int(QNetworkReply::ContentAccessDenied));
            QCOMPARE(warnings.lines.size(), 1);
            QVERIFY2(warnings.lines[0].startsWith(refusedFrom(ENTITIES, QUrl(target).toDisplayString())), qPrintable(warnings.lines[0]));
            requests.dispose(request);
        }
        warnings.lines.clear();
        WebSocketObject* socket = sockets.createWebSocket("ws://127.0.0.1:9/", script.toString());
        bool errored = false;
        QObject guard;   // the connection ends with this case: a late signal of the deferred-deleted sender cannot write to the dead flag
        QObject::connect(socket, &WebSocketObject::errored, &guard, [&errored] { errored = true; });
        QTRY_VERIFY(errored);
        QVERIFY2(warnings.lines.value(0).startsWith(refusedFrom(ENTITIES, "ws://127.0.0.1:9/")), qPrintable(warnings.lines.value(0)));
        sockets.dispose(socket);
    }

    // leaving that world for one on this machine: a request the world's script makes now is still held to the rule,
    // even from a script on the network
    setWorld(THIS_MACHINE_WORLD);
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    for (const QUrl& script : { NETWORK_SCRIPT, localScript }) {
        warnings.lines.clear();
        HttpRequestObject* request = requests.createRequest(script.toString());
        bool completed = false;
        QObject guard;   // the connection ends with this case: a late signal of the deferred-deleted sender cannot write to the dead flag
        QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
        request->open("GET", "http://127.0.0.1:9/");
        request->send();
        QTRY_VERIFY(completed);
        QCOMPARE(request->errorCode(), int(QNetworkReply::ContentAccessDenied));
        QCOMPARE(warnings.lines.size(), 1);
        requests.dispose(request);
    }
    QString reason;
    QVERIFY(!ScriptNetworkPolicy::decideBlocking(QUrl("http://127.0.0.1:9/x.js"), NETWORK_SCRIPT, reason, engine.worldPlace()));
    setWorld(PUBLIC_WORLD);
}

void VerifiedSandboxTests::testRefusalAtLoad() {
    const QString app = _root + "/app/scripts/entities/example.js";
    const QString outside = _root + "/outside/other.js";
    QStringList refused {
        "file:///a/b.js",
        QUrl::fromLocalFile(outside).toString(),
        outside,                                                    // a path: the script cache reads it as a file
        _root.mid(1) + "/outside/other.js",                         // a path without its first slash
        "file://" + _root + "/app/scripts/../../outside/other.js",
        "file://" + _root + "/app/scripts/%2e%2e/%2e%2e/outside/other.js",
        "file://" + _root + "/app/scripts/..%5c..%5coutside%5cother.js",
        "unknown:/a/b.js",                                          // an unknown scheme: read as a file too
    };
    const QStringList allowed {
        QUrl::fromLocalFile(app).toString(),
        app,
        "qrc:///scripts/x.js",
        "https://example.invalid/world/entity.js",
        "http://127.0.0.1:8000/entity.js",                          // held to the network rule instead
        "atp:/entity.js",
        "(function () { return {}; })",
        "javascript:(function () { return {}; })",
    };

    // a world on the internet
    {
        EntitiesEngine engine;
        for (const QString& script : refused) {
            QVERIFY2(!engine.entityScriptRefusal(script).isEmpty(), qPrintable(script));
        }
        for (const QString& script : allowed) {
            QVERIFY2(engine.entityScriptRefusal(script).isEmpty(), qPrintable(script));
        }
    }
    // a world on this machine: a local file runs, as before
    setWorld(THIS_MACHINE_WORLD);
    {
        EntitiesEngine engine;
        for (const QString& script : refused) {
            QVERIFY2(engine.entityScriptRefusal(script).isEmpty(), qPrintable(script));
        }
    }
    setWorld(PUBLIC_WORLD);
    // the entity script server is the world's own machine: not this rule
    {
        WasmScriptEngine engine(ScriptEngine::ENTITY_SERVER_SCRIPT, NO_SCRIPT, "about:Entities 1");
        QVERIFY(engine.entityScriptRefusal("file:///a/b.js").isEmpty());
        QCOMPARE(engine.effectiveSandbox(QUrl("file:///a/b.js")), QUrl("file:///a/b.js"));
    }
}

void VerifiedSandboxTests::testEntityScriptDownloadIsRuled() {
    // an entity script's own download is judged as the world's, as an include is: a scheme or an address refused
    // before any name lookup is never asked for; any other goes to the address judged (ScriptCache::ruleFetch)
    DependencyManager::set<ScriptCache>();
    const QString app = QUrl::fromLocalFile(_root + "/app/scripts/entities/example.js").toString();
    const QStringList privateAddresses { "http://127.0.0.1:8000/entity.js", "http://192.168.1.20/entity.js",
                                         "http://localhost/entity.js", "http://[::1]/entity.js" };
    const QStringList fetched { "https://example.invalid/world/entity.js", "atp:/entity.js",
                                "(function () { return {}; })", "javascript:(function () { return {}; })" };
    // the entity script server: as from the network, whatever the world
    {
        WasmScriptEngine server(ScriptEngine::ENTITY_SERVER_SCRIPT, NO_SCRIPT, "about:Entities 1");
        for (const QString& script : privateAddresses + QStringList { "file:///a/b.js", "ftp://example.com/entity.js" }) {
            QVERIFY2(!server.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
        for (const QString& script : fetched) {
            QVERIFY2(server.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
    }
    // a client in a world on the internet: the same, and the app's own scripts load
    {
        EntitiesEngine engine;
        for (const QString& script : privateAddresses) {
            QVERIFY2(!engine.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
        for (const QString& script : fetched + QStringList { app, "qrc:///scripts/x.js" }) {
            QVERIFY2(engine.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
    }
    // a world on this machine: its scripts keep every address
    setWorld(THIS_MACHINE_WORLD);
    {
        EntitiesEngine engine;
        for (const QString& script : privateAddresses) {
            QVERIFY2(engine.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
    }
    // a world on a computer of the network the person trusts: as one on the internet, with the trusted computers'
    // web addresses added
    setWorld(TRUSTED_NETWORK_WORLD);
    {
        EntitiesEngine engine;
        for (const QString& script : privateAddresses + QStringList { "file:///a/b.js" }) {
            QVERIFY2(!engine.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
        for (const QString& script : fetched + QStringList { app, QString("http://%1/entity.js").arg(TRUSTED_NETWORK_WORLD),
                                                             QString("https://%1:8443/entity.js").arg(TRUSTED_NETWORK_WORLD) }) {
            QVERIFY2(engine.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
    }
    // a world on another computer of the network: as one on the internet
    setWorld(HOME_NETWORK_WORLD);
    {
        EntitiesEngine engine;
        for (const QString& script : privateAddresses) {
            QVERIFY2(!engine.ruleEntityScriptFetch(script).isEmpty(), qPrintable(script));
        }
    }
    setWorld(PUBLIC_WORLD);
    // a visitor's own scripts' engine never loads entity scripts; an operator's own agent keeps every address
    WasmScriptEngine ownAgent(ScriptEngine::AGENT_SCRIPT, NO_SCRIPT, "http://127.0.0.1:8797/body.js");
    QVERIFY(ownAgent.ruleEntityScriptFetch("http://127.0.0.1:8000/entity.js").isEmpty());
    DependencyManager::destroy<ScriptCache>();
}

void VerifiedSandboxTests::testRuledWaitersKeepTheirOwnRule() {
    // two ruled fetches that meet a download of the same address under no rule each re-fetch under their own rule
    // when it ends: one from a world on the internet (this machine's address is refused), one from a world on this
    // machine (allowed), the allowed one asked last, so a single shared rule would have covered the refused one
    DependencyManager::set<ScriptCache>();
    // a slow web server on this machine: it answers each request after a moment, so the fetches queue up behind the
    // first; it counts the requests that reach it
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    int requests = 0;
    const QByteArray body = "var fetched = 1;";
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (QTcpSocket* socket = server.nextPendingConnection()) {
            ++requests;
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(700, socket, [socket, body] {
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/javascript\r\nContent-Length: " +
                              QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        }
    });
    const QUrl url(QString("http://127.0.0.1:%1/entity.js").arg(server.serverPort()));
    auto cache = DependencyManager::get<ScriptCache>();
    int plainAnswers = 0, internetAnswers = 0, localAnswers = 0;
    bool plainOk = false, internetOk = true, localOk = false;
    cache->getScriptContents(url.toString(), [&](const QString&, const QString& contents, bool, bool success, const QString&) {
        ++plainAnswers;
        plainOk = success && contents == body;
    });
    cache->ruleFetch(url, QUrl("about:Entities"), ScriptNetworkPolicy::Place::Remote);
    cache->getScriptContents(url.toString(), [&](const QString&, const QString&, bool, bool success, const QString&) {
        ++internetAnswers;
        internetOk = success;
    });
    cache->ruleFetch(url, QUrl("about:Entities"), ScriptNetworkPolicy::Place::ThisComputer);
    cache->getScriptContents(url.toString(), [&](const QString&, const QString& contents, bool, bool success, const QString&) {
        ++localAnswers;
        localOk = success && contents == body;
    });
    QTRY_COMPARE_WITH_TIMEOUT(plainAnswers, 1, 10000);
    QVERIFY(plainOk);
    // the decisive check: the internet world's fetch is refused under its own rule (with one shared rule both waiters
    // would have re-fetched under the local world's and it would have succeeded); the request count only shows that
    // the refused fetch made no request: the plain download and the local world's own
    QTRY_COMPARE_WITH_TIMEOUT(internetAnswers, 1, 10000);
    QVERIFY2(!internetOk, "a fetch from a world on the internet took this machine's address under another's rule");
    QTRY_COMPARE_WITH_TIMEOUT(localAnswers, 1, 10000);
    QVERIFY(localOk);
    QCOMPARE(requests, 2);
    DependencyManager::destroy<ScriptCache>();
}

void VerifiedSandboxTests::testAppScriptsFolder() {
    // the app's scripts folder is open to every script; a path that only starts there is not. In a world on this
    // machine, so the network rule doesn't stand in front of the folder test (a script from the internet in it)
    setWorld(THIS_MACHINE_WORLD);
    EntitiesEngine engine;
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    const QString network = NETWORK_SCRIPT.toString();
    const QString up = "../../";
    QCOMPARE(engine.resolveInclude("/~/entities/helper.js", network, network).value("url").toString(),
             QUrl::fromLocalFile(_root + "/app/scripts/entities/helper.js").toString());
    QCOMPARE(engine.resolveInclude("/~/" + up + "outside/other.js", network, network).value("reason").toString(),
             QString("outside of standard libraries"));
    // percent signs in a /~/ path are part of a name, not dots: the address stays in the folder, and names nothing
    const QUrl encoded(engine.resolveInclude("/~/%2e%2e/%2e%2e/outside/other.js", network, network).value("url").toString());
    QVERIFY(ScriptNetworkPolicy::isAppScript(encoded));
    QVERIFY(!QFileInfo(encoded.toLocalFile()).exists());
    for (const QString& target : { "file://" + _root + "/app/scripts/" + up + "outside/other.js",
                                   "file://" + _root + "/app/scripts/%2e%2e/%2e%2e/outside/other.js",
                                   "file://" + _root + "/app/scripts/entities/" + up + up + "outside/other.js" }) {
        QVERIFY2(!engine.resolveInclude(target, network, network).contains("url"), qPrintable(target));
        QVERIFY2(!engine.resolveModule(target, QString(), network, network).contains("url"), qPrintable(target));
        QCOMPARE(engine.fetchScript(target, false, network).value("status").toString(), QString("Refused"));
    }
    setWorld(PUBLIC_WORLD);
}

void VerifiedSandboxTests::testResourcesNotForWorlds() {
    // for the visitor's own scripts
    QVERIFY(!ScriptApiPolicy::allowsGlobal("Resources"));
    QVERIFY(!ScriptApiPolicy::allowsClass(&ResourceScriptingInterface::staticMetaObject));
    QVERIFY(ScriptApiPolicy::allowsGlobal("Resource"));
}

void VerifiedSandboxTests::testRecordingNotForWorlds() {
    // recording and playing back the visitor's avatar and voice: for the visitor's own scripts
    QVERIFY(!ScriptApiPolicy::allowsGlobal("Recording"));
    QVERIFY(!ScriptApiPolicy::allowsClass(&RecordingScriptingInterface::staticMetaObject));
}

void VerifiedSandboxTests::testInputAndPrivacyNotForWorlds() {
    // the app's folders (the visitor's account name in them) and every address the app requests
    QVERIFY(!ScriptApiPolicy::allowsGlobal("Paths"));
    QVERIFY(!ScriptApiPolicy::allowsGlobal("ResourceRequestObserver"));
    // taking the visitor's input for itself; hearing and mapping it stay (games)
    const QMetaObject* controller = &controller::ScriptingInterface::staticMetaObject;
    for (const char* member : { "captureMouseEvents", "releaseMouseEvents", "captureTouchEvents", "releaseTouchEvents",
                                "captureWheelEvents", "releaseWheelEvents", "captureActionEvents", "releaseActionEvents" }) {
        QVERIFY2(ScriptApiPolicy::deniesMethod(controller, member), member);
    }
    for (const char* member : { "newMapping", "enableMapping", "getValue", "getActionNames", "getPoseValue" }) {
        QVERIFY2(!ScriptApiPolicy::deniesMethod(controller, member), member);
    }
}

void VerifiedSandboxTests::testSignalsNotForWorlds() {
    // the microphone's samples, and when the visitor speaks or clips (AudioScriptingInterface's, and Audio's on it)
    const QMetaObject* audio = &AudioScriptingInterface::staticMetaObject;
    for (const char* member : { "inputReceived", "noiseGateOpened", "noiseGateClosed" }) {
        QVERIFY2(ScriptApiPolicy::deniesSignal(audio, member), member);
    }
    QVERIFY(!ScriptApiPolicy::deniesSignal(audio, "mutedByMixer"));
    QVERIFY(!ScriptApiPolicy::deniesSignal(audio, "isStereoInputChanged"));
    // the app's Audio: the microphone's level, clipping and volume setting, the noise gate's state, and the device list
    const QMetaObject* appAudio = &scripting::Audio::staticMetaObject;
    QVERIFY(ScriptApiPolicy::allowsClass(appAudio));
    for (const char* member : { "inputLevelChanged", "clippingChanged", "inputVolumeChanged", "noiseGateOpenChanged" }) {
        QVERIFY2(ScriptApiPolicy::deniesSignal(appAudio, member), member);
    }
    for (const char* member : { "devices", "inputVolume", "inputLevel", "clipping", "noiseGateOpen" }) {
        QVERIFY2(ScriptApiPolicy::deniesPropertyRead(appAudio, member), member);
    }
    QVERIFY(!ScriptApiPolicy::deniesSignal(appAudio, "mutedByMixer"));
    QVERIFY(!ScriptApiPolicy::deniesPropertyRead(appAudio, "context"));
    // whether a recording the visitor plays on their own avatar is sending (the mic button's; GitHub #3)
    QVERIFY(ScriptApiPolicy::deniesPropertyRead(appAudio, "playingRecording"));
    QVERIFY(ScriptApiPolicy::deniesSignal(appAudio, "playingRecordingChanged"));
    // the app's own classes are listed by name (the test does not link the app)
    QVERIFY(ScriptApiPolicy::allowsClass(&WindowScriptingInterface::staticMetaObject));
    for (const char* member : { "browseChanged", "browseDirChanged", "saveFileChanged", "assetsDirChanged", "promptTextChanged",
                                "stillSnapshotTaken", "snapshot360Taken", "snapshotShared", "processingGifStarted",
                                "processingGifCompleted" }) {
        QVERIFY2(ScriptApiPolicy::deniesSignal(&WindowScriptingInterface::staticMetaObject, member), member);
    }
    QVERIFY(!ScriptApiPolicy::deniesSignal(&WindowScriptingInterface::staticMetaObject, "domainChanged"));
    QVERIFY(!ScriptApiPolicy::deniesSignal(&WindowScriptingInterface::staticMetaObject, "geometryChanged"));
    // what the tablet's pages send and which page the visitor opens; whether the tablet is shown stays (whiteboards)
    QVERIFY(ScriptApiPolicy::allowsClass(&TabletProxy::staticMetaObject));
    for (const char* member : { "webEventReceived", "fromQml", "screenChanged" }) {
        QVERIFY2(ScriptApiPolicy::deniesSignal(&TabletProxy::staticMetaObject, member), member);
    }
    QVERIFY(!ScriptApiPolicy::deniesSignal(&TabletProxy::staticMetaObject, "tabletShownChanged"));
    QVERIFY(!ScriptApiPolicy::deniesMethod(&TabletProxy::staticMetaObject, "gotoWebScreen"));
    // the tablet's QML pages and buttons are the app's: off the tablet's allow-list
    for (const char* member : { "loadQMLSource", "loadQMLOnTop", "pushOntoStack", "addButton", "emitScriptEvent",
                                "sendToQml" }) {
        QVERIFY2(ScriptApiPolicy::deniesMethod(&TabletProxy::staticMetaObject, member), member);
    }
    // the address of a lookup that found nothing, found it offline or was refused; that a lookup finished, and the
    // rest of the location object's signals, stay (the three are real signals of the class, so a rename fails here)
    const QMetaObject* location = &AddressManager::staticMetaObject;
    QVERIFY(ScriptApiPolicy::allowsClass(location));
    for (const char* member : { "lookupResultIsOffline", "lookupResultIsNotFound", "lookupResultIsRefused" }) {
        QVERIFY2(ScriptApiPolicy::deniesSignal(location, member), member);
        bool found = false;
        for (int i = 0; i < location->methodCount() && !found; i++) {
            found = location->method(i).methodType() == QMetaMethod::Signal && location->method(i).name() == member;
        }
        QVERIFY2(found, member);
    }
    for (const char* member : { "lookupResultsFinished", "hostChanged", "pathChangeRequired", "goBackPossible" }) {
        QVERIFY2(!ScriptApiPolicy::deniesSignal(location, member), member);
    }
    // where the visitor goes next: a world's script may connect to these three (real signals of the class). The
    // two that only carry the address never arrive; hostChanged arrives without it. A path or a position inside
    // the world, that a lookup finished, and the history's two arrive as they are
    const QVariantList carried { QVariant("elsewhere.example"), QVariant(QUuid::createUuid()) };
    for (const char* member : { "hostChanged", "possibleDomainChangeRequired", "possibleDomainChangeRequiredViaICEForID" }) {
        bool found = false;
        for (int i = 0; i < location->methodCount() && !found; i++) {
            found = location->method(i).methodType() == QMetaMethod::Signal && location->method(i).name() == member;
        }
        QVERIFY2(found, member);
        QVERIFY2(!ScriptApiPolicy::deniesSignal(location, member), member);
        QVERIFY2(ScriptApiPolicy::checksDelivery(location, member), member);
        const bool leaving = QByteArray(member) == "hostChanged";
        QCOMPARE(ScriptApiPolicy::deliversBare(location, member), leaving);
        QCOMPARE(ScriptApiPolicy::holdsBackDelivery(location, member, {}), !leaving);
        QCOMPARE(ScriptApiPolicy::holdsBackDelivery(location, member, carried), !leaving);
    }
    for (const char* member : { "lookupResultsFinished", "goBackPossible", "goForwardPossible" }) {
        QVERIFY2(!ScriptApiPolicy::checksDelivery(location, member), member);
        QVERIFY2(!ScriptApiPolicy::deliversBare(location, member), member);
        QVERIFY2(!ScriptApiPolicy::holdsBackDelivery(location, member, carried), member);
    }
    // the app connected to a world: a world's script hears that it did, without the address
    QVERIFY(!ScriptApiPolicy::deniesSignal(&WindowScriptingInterface::staticMetaObject, "domainChanged"));
    QVERIFY(ScriptApiPolicy::checksDelivery(&WindowScriptingInterface::staticMetaObject, "domainChanged"));
    QVERIFY(ScriptApiPolicy::deliversBare(&WindowScriptingInterface::staticMetaObject, "domainChanged"));
    QVERIFY(!ScriptApiPolicy::holdsBackDelivery(&WindowScriptingInterface::staticMetaObject, "domainChanged", carried));
    // the world's chat: a line everyone in the world sees arrives, with what it says; a line shown to the visitor
    // alone never does
    const QMetaObject* chat = &ChatScriptingInterface::staticMetaObject;
    QVERIFY(ScriptApiPolicy::allowsClass(chat));
    QVERIFY(!ScriptApiPolicy::deniesSignal(chat, "messageReceived"));
    QVERIFY(ScriptApiPolicy::checksDelivery(chat, "messageReceived"));
    QVERIFY(!ScriptApiPolicy::deliversBare(chat, "messageReceived"));
    const QVariant sender = QUuid::createUuid();
    QVERIFY(!ScriptApiPolicy::holdsBackDelivery(chat, "messageReceived", { QVariantMap { { "message", "hello" } }, sender }));
    QVERIFY(!ScriptApiPolicy::holdsBackDelivery(chat, "messageReceived",
                                                { QVariantMap { { "message", "is thinking" }, { "me", true } }, sender }));
    QVERIFY(ScriptApiPolicy::holdsBackDelivery(chat, "messageReceived",
                                               { QVariantMap { { "message", "for the visitor" }, { "local", true } }, sender }));
    QVERIFY(ScriptApiPolicy::holdsBackDelivery(chat, "messageReceived", { QVariant(), sender }));
    QVERIFY(ScriptApiPolicy::holdsBackDelivery(chat, "messageReceived", {}));
    // what the visitor sent to the world's chat: as before
    QVERIFY(!ScriptApiPolicy::deniesSignal(chat, "messageSent"));
    QVERIFY(!ScriptApiPolicy::checksDelivery(chat, "messageSent"));
    // a path or a position: checked, never bare, and here (no world whose address is fixed) it arrives
    for (const char* member : { "pathChangeRequired", "locationChangeRequired" }) {
        QVERIFY2(!ScriptApiPolicy::deniesSignal(location, member), member);
        QVERIFY2(ScriptApiPolicy::checksDelivery(location, member), member);
        QVERIFY2(!ScriptApiPolicy::deliversBare(location, member), member);
        QVERIFY2(!ScriptApiPolicy::holdsBackDelivery(location, member, carried), member);
    }
    // a signal that carries an entity's id is never bare
    QVERIFY(ScriptApiPolicy::checksDelivery(&ScriptEngine::staticMetaObject, "entityScriptPreloadFinished"));
    QVERIFY(!ScriptApiPolicy::deliversBare(&ScriptEngine::staticMetaObject, "entityScriptPreloadFinished"));
    // a class a world doesn't get: none of its signals
    QVERIFY(ScriptApiPolicy::deniesSignal(&QObject::staticMetaObject, "destroyed"));
}

// Selection's list changes: a world's script hears only its own lists' (the signal names the world each is for); the
// app's lists (the editor's selection, hover lists) and another world's, never. Selection is the app's class, by name.
void VerifiedSandboxTests::testSelectionChangesOnlyForTheirWorld() {
    const QMetaObject* selection = &SelectionScriptingInterface::staticMetaObject;
    const QByteArray changed = "selectedItemsListChanged";
    QVERIFY(ScriptApiPolicy::allowsClass(selection));
    QVERIFY(ScriptApiPolicy::checksDelivery(selection, changed));
    const int world = ScriptCaller::newWorld();
    const int other = ScriptCaller::newWorld();
    {
        ScriptCaller::WorldScope scope(world);     // delivered to this world's script
        QVERIFY(!ScriptApiPolicy::holdsBackDelivery(selection, changed, { "game", world }));
        QVERIFY(ScriptApiPolicy::holdsBackDelivery(selection, changed, { "editorSelection", 0 }));
        QVERIFY(ScriptApiPolicy::holdsBackDelivery(selection, changed, { "game", other }));
        QVERIFY(ScriptApiPolicy::holdsBackDelivery(selection, changed, { "game" }));   // no world named: held back
    }
    {
        ScriptCaller::WorldScope scope(other);
        QVERIFY(!ScriptApiPolicy::holdsBackDelivery(selection, changed, { "game", other }));
        QVERIFY(ScriptApiPolicy::holdsBackDelivery(selection, changed, { "game", world }));
    }
    // a world that was left hears not even its own
    ScriptCaller::retireWorld(world);
    {
        ScriptCaller::WorldScope scope(world);
        QVERIFY(ScriptApiPolicy::holdsBackDelivery(selection, changed, { "game", world }));
    }
}

void VerifiedSandboxTests::testAnimationOverridesAreNotedWithTheirWorld() {
    // MyAvatar's animation overrides and their restores reach the app's noter with the caller's world (0 for the
    // visitor's own scripts), so that a world's are undone when it is left; any other call doesn't
    struct Noted { int world; QByteArray method; QVariantList arguments; };
    QVector<Noted> noted;
    ScriptApiPolicy::setCallNoter([&noted](int world, const QByteArray& method, const QVariantList& arguments) {
        noted.push_back({ world, method, arguments });
    });
    const QMetaObject* avatar = &MyAvatar::staticMetaObject;
    QVERIFY(ScriptApiPolicy::notesClass(avatar));
    QVERIFY(!ScriptApiPolicy::notesClass(&QObject::staticMetaObject));
    QVERIFY(!ScriptApiPolicy::notesClass(&SelectionScriptingInterface::staticMetaObject));
    const QString clip = "https://cdn.example.com/wave.fbx";
    const int world = ScriptCaller::newWorld();
    {
        ScriptCaller::WorldScope scope(world);
        ScriptApiPolicy::noteCall(avatar, "overrideAnimation", { clip, 30.0f, true, 0.0f, 50.0f });
        ScriptApiPolicy::noteCall(avatar, "overrideRoleAnimation", { "idleStand", clip, 30.0f, true, 0.0f, 50.0f });
        ScriptApiPolicy::noteCall(avatar, "overrideHandAnimation", { true, clip, 30.0f, false, 0.0f, 10.0f });
        ScriptApiPolicy::noteCall(avatar, "goToLocation", { 0, 0, 0 });                 // not an override: not noted
        ScriptApiPolicy::noteCall(&QObject::staticMetaObject, "overrideAnimation", { clip });   // not MyAvatar's
    }
    // the visitor's own script: world 0
    ScriptApiPolicy::noteCall(avatar, "restoreRoleAnimation", { "idleStand" });
    ScriptApiPolicy::setCallNoter(nullptr);
    ScriptApiPolicy::noteCall(avatar, "restoreAnimation", {});                            // no noter: nothing
    QCOMPARE(noted.size(), 4);
    QCOMPARE(noted[0].world, world);
    QCOMPARE(noted[0].method, QByteArray("overrideAnimation"));
    QCOMPARE(noted[0].arguments.value(0).toString(), clip);
    QCOMPARE(noted[1].method, QByteArray("overrideRoleAnimation"));
    QCOMPARE(noted[1].arguments.value(0).toString(), QString("idleStand"));
    QCOMPARE(noted[1].arguments.value(1).toString(), clip);
    QCOMPARE(noted[2].method, QByteArray("overrideHandAnimation"));
    QCOMPARE(noted[2].arguments.value(0).toBool(), true);
    QCOMPARE(noted[3].world, 0);
    QCOMPARE(noted[3].method, QByteArray("restoreRoleAnimation"));
}

void VerifiedSandboxTests::testAvatarMenuParametersAreNotAWorlds() {
    // a world's script reads the avatar's menu and parameters and sets none; the worn avatar's own scripts set them
    // (their engine's gate asks allowsForWornAvatarScripts), and nothing else the list denies
    const QMetaObject* avatar = &MyAvatar::staticMetaObject;
    QVERIFY(ScriptApiPolicy::allowsClass(avatar));
    QVERIFY(ScriptApiPolicy::deniesMethod(avatar, "setAvatarParameter"));
    QVERIFY(!ScriptApiPolicy::deniesMethod(avatar, "getAvatarParameter"));
    QVERIFY(!ScriptApiPolicy::deniesMethod(avatar, "getAvatarMenu"));
    QVERIFY(ScriptApiPolicy::allowsForWornAvatarScripts(avatar, "setAvatarParameter"));
    for (const char* member : { "setDisplayName", "setSkeletonModelURL", "useFullAvatarURL", "setAnimGraphUrl" }) {
        QVERIFY2(ScriptApiPolicy::deniesMethod(avatar, member), member);
        QVERIFY2(!ScriptApiPolicy::allowsForWornAvatarScripts(avatar, member), member);
    }
    QVERIFY(!ScriptApiPolicy::allowsForWornAvatarScripts(&ConsoleScriptingInterface::staticMetaObject, "clear"));
}

void VerifiedSandboxTests::testReadsNotForWorlds() {
    // the app's statistics: a world's script reads the numbers, not the list of what the app is downloading
    QVERIFY(ScriptApiPolicy::allowsClass(&Stats::staticMetaObject));
    QVERIFY(Stats::staticMetaObject.indexOfProperty("downloadUrls") >= 0);
    QVERIFY(ScriptApiPolicy::deniesPropertyRead(&Stats::staticMetaObject, "downloadUrls"));
    QVERIFY(!ScriptApiPolicy::deniesPropertyRead(&Stats::staticMetaObject, "downloads"));
    // the visitor's buttons on the tablet
    QVERIFY(ScriptApiPolicy::deniesPropertyRead(&TabletProxy::staticMetaObject, "buttons"));
    // the caches: a world's script prefetches and reads the counts and sizes, not the list of what a cache holds
    for (const QMetaObject* cache : { &ScriptableResourceCache::staticMetaObject, &ModelCacheScriptingInterface::staticMetaObject,
                                      &AnimationCacheScriptingInterface::staticMetaObject,
                                      &SoundCacheScriptingInterface::staticMetaObject }) {
        QVERIFY2(ScriptApiPolicy::allowsClass(cache), cache->className());
        QVERIFY2(cache->indexOfMethod("getResourceList()") >= 0, cache->className());
        QVERIFY2(ScriptApiPolicy::deniesMethod(cache, "getResourceList"), cache->className());
        QVERIFY2(ScriptApiPolicy::deniesMethod(cache, "updateTotalSize"), cache->className());
        QVERIFY2(!ScriptApiPolicy::deniesMethod(cache, "prefetch"), cache->className());
        for (const char* number : { "numTotal", "numCached", "sizeTotal", "sizeCached" }) {
            QVERIFY2(!ScriptApiPolicy::deniesPropertyRead(cache, number), number);
        }
    }
    // Assets: the world's asset server, not the app's own cache on the visitor's disk
    const QMetaObject* assets = &AssetScriptingInterface::staticMetaObject;
    QVERIFY(ScriptApiPolicy::allowsClass(assets));
    for (const char* member : { "getCacheStatus", "queryCacheMeta", "loadFromCache", "saveToCache", "initializeCache",
                                "canWriteCacheValue", "sendFakedHandshake" }) {
        bool declared = false;
        for (int i = assets->methodOffset(); i < assets->methodCount(); i++) {
            declared = declared || assets->method(i).name() == member;
        }
        // sendFakedHandshake is declared only in development builds (AssetScriptingInterface.h); wherever it is
        // declared, it is not for worlds
        QVERIFY2(declared || qstrcmp(member, "sendFakedHandshake") == 0, member);
        QVERIFY2(ScriptApiPolicy::deniesMethod(assets, member), member);
    }
    for (const char* member : { "getAsset", "putAsset", "getMapping", "setMapping", "downloadData", "uploadData",
                                "resolveAsset", "compressData", "decompressData" }) {
        QVERIFY2(!ScriptApiPolicy::deniesMethod(assets, member), member);
    }
    // a class a world doesn't get: none of its properties
    QVERIFY(ScriptApiPolicy::deniesPropertyRead(&QObject::staticMetaObject, "objectName"));
}

void VerifiedSandboxTests::testWorldReadsItsOwnAddress() {
    auto addressManager = DependencyManager::get<AddressManager>();
    const QMetaObject* location = &AddressManager::staticMetaObject;
    // every property of the location object is read from the world's copy, or is named here as read live: one
    // added later fails here until it is judged
    for (int i = location->propertyOffset(); i < location->propertyCount(); i++) {
        const QByteArray name = location->property(i).name();
        QVERIFY2(ScriptApiPolicy::fixesAddressRead(name) || name == "isConnected" || name == "pathname", name.constData());
    }
    // a world's script may not call for the host either (were getHost made callable, it would read the live one)
    QVERIFY(ScriptApiPolicy::deniesMethod(location, "getHost"));

    auto read = [&](int world, const char* name) {
        ScriptCaller::WorldScope scope(world);
        QVariant value;
        return ScriptApiPolicy::readsWorldAddress(addressManager.data(), location, name, value) ? value : QVariant("not answered");
    };
    auto pathHeld = [&](int world) {
        ScriptCaller::WorldScope scope(world);
        return ScriptApiPolicy::holdsBackDelivery(location, "pathChangeRequired", { QVariant("/somewhere") })
            && ScriptApiPolicy::holdsBackDelivery(location, "locationChangeRequired", {});
    };
    // the visitor is in a world; its entities engine starts; a script of another kind (an avatar's) runs beside it
    QVERIFY(addressManager->handleLookupString("hifi://127.0.0.1:40111"));
    const int world = ScriptCaller::newWorld();
    const int traveller = ScriptCaller::newWorld();
    ScriptApiPolicy::noteEntitiesWorld(world);
    QVERIFY(!ScriptApiPolicy::worldAddressIsFixed(world));
    QCOMPARE(read(world, "hostname").toString(), QString("127.0.0.1"));
    QCOMPARE(read(world, "href").toUrl().port(), 40111);
    QVERIFY(!pathHeld(world));
    // the visitor moves on: the world's script reads its own world's address, the same as before
    const QVariant protocolBefore = read(world, "protocol");
    const QVariant placeBefore = read(world, "placename");
    const QVariant idBefore = read(world, "domainID");
    QVERIFY(addressManager->handleLookupString("hifi://127.0.0.2:40222"));
    QCOMPARE(addressManager->getHost(), QString("127.0.0.2"));
    QVERIFY(ScriptApiPolicy::worldAddressIsFixed(world));
    QCOMPARE(read(world, "hostname").toString(), QString("127.0.0.1"));
    QCOMPARE(read(world, "href").toUrl().host(), QString("127.0.0.1"));
    QCOMPARE(read(world, "href").toUrl().port(), 40111);
    QCOMPARE(read(world, "protocol"), protocolBefore);
    QCOMPARE(read(world, "placename"), placeBefore);
    QCOMPARE(read(world, "domainID"), idBefore);
    QVERIFY(pathHeld(world));
    // the next world's entities engine, and a script that travels with the visitor, read the live address
    const int next = ScriptCaller::newWorld();
    ScriptApiPolicy::noteEntitiesWorld(next);
    QCOMPARE(read(next, "hostname").toString(), QString("127.0.0.2"));
    QCOMPARE(read(traveller, "hostname").toString(), QString("127.0.0.2"));
    QVERIFY(!pathHeld(next));
    QVERIFY(!pathHeld(traveller));
    // a world's first copy stays, whatever follows: another move, and the same address looked up again
    QVERIFY(addressManager->handleLookupString("hifi://127.0.0.3:40333"));
    addressManager->handleLookupString("hifi://127.0.0.3:40333");
    QCOMPARE(read(world, "hostname").toString(), QString("127.0.0.1"));
    QCOMPARE(read(next, "hostname").toString(), QString("127.0.0.2"));
    QCOMPARE(read(next, "href").toUrl().port(), 40222);
    QCOMPARE(read(traveller, "hostname").toString(), QString("127.0.0.3"));
    // the address may change on another thread (a script's own go-to call runs on the script's thread): fixing on
    // one thread while another reads
    const int busy = ScriptCaller::newWorld();
    ScriptApiPolicy::noteEntitiesWorld(busy);
    std::atomic<bool> stop { false };
    std::thread fixer([&stop] {
        while (!stop.load()) {
            ScriptApiPolicy::fixWorldAddresses();
        }
    });
    bool same = true;
    for (int i = 0; i < 2000; i++) {
        same = same && read(busy, "hostname").toString() == "127.0.0.3" && read(busy, "href").toUrl().port() == 40333;
    }
    stop.store(true);
    fixer.join();
    QVERIFY(same);
    ScriptApiPolicy::fixWorldAddresses();
    QVERIFY(ScriptApiPolicy::worldAddressIsFixed(busy));
    // not an address read, or not the location object: read as usual
    QVariant value;
    QVERIFY(!ScriptApiPolicy::readsWorldAddress(addressManager.data(), location, "pathname", value));
    QVERIFY(!ScriptApiPolicy::readsWorldAddress(addressManager.data(), location, "isConnected", value));
    QVERIFY(!ScriptApiPolicy::readsWorldAddress(this, metaObject(), "hostname", value));
    // a world that was left is dropped from the list at the next change; its script, while it still runs, hears
    // nothing of the chat of the world the visitor is in now, and the world the visitor is in hears its own
    const QMetaObject* chat = &ChatScriptingInterface::staticMetaObject;
    const QVariantList publicLine { QVariantMap { { "message", "hello" } }, QVariant(QUuid::createUuid()) };
    auto chatHeld = [&](int asWorld) {
        ScriptCaller::WorldScope scope(asWorld);
        return ScriptApiPolicy::holdsBackDelivery(chat, "messageReceived", publicLine);
    };
    QVERIFY(!chatHeld(world));
    ScriptCaller::retireWorld(world);
    QVERIFY(chatHeld(world));
    QVERIFY(!chatHeld(busy));
    QVERIFY(addressManager->handleLookupString("hifi://127.0.0.4:40444"));
    QVERIFY(!ScriptApiPolicy::worldAddressIsFixed(world));
    // the test ends once the last address answer has arrived
    QTRY_COMPARE(DependencyManager::get<NodeList>()->getDomainHandler().getIP(), QHostAddress("127.0.0.4"));
    QCoreApplication::processEvents();
    setWorld(PUBLIC_WORLD);
}

void VerifiedSandboxTests::testWorldScriptStartsNoScript() {
    // Script.load starts another script; Script.include and the rest of Script stay (an imported avatar's gesture
    // script uses resolvePath and scriptEnding). The policy is asked with the engine's own class, WasmScriptEngine
    for (const QMetaObject* script : { &ScriptEngine::staticMetaObject, &WasmScriptEngine::staticMetaObject }) {
        QVERIFY2(ScriptApiPolicy::deniesMethod(script, "load"), script->className());
        for (const char* member : { "include", "resolvePath", "setTimeout", "setInterval", "clearTimeout", "stop" }) {
            QVERIFY2(!ScriptApiPolicy::deniesMethod(script, member), member);
        }
        QVERIFY(!ScriptApiPolicy::deniesSignal(script, "scriptEnding"));
    }
}

void VerifiedSandboxTests::testWorldScriptKeepsTheScriptLog() {
    // the Script Log is the visitor's record of what scripts printed: a world's script may add to it (print and the
    // rest of console) and may not empty it, by console.clear or through Script
    const QMetaObject* console = &ConsoleScriptingInterface::staticMetaObject;
    QVERIFY(ScriptApiPolicy::allowsClass(console));
    QVERIFY(ScriptApiPolicy::deniesMethod(console, "clear"));
    for (const char* member : { "time", "timeEnd", "trace" }) {
        QVERIFY2(!ScriptApiPolicy::deniesMethod(console, member), member);
    }
    for (const QMetaObject* script : { &ScriptEngine::staticMetaObject, &WasmScriptEngine::staticMetaObject }) {
        QVERIFY2(ScriptApiPolicy::deniesMethod(script, "clearDebugLogWindow"), script->className());
    }
    // the visitor's own script is asked nothing: its console.clear empties the log, once
    {
        WasmScriptEngine own(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, "about:own.js");
        int cleared = 0;
        connect(&own, &ScriptEngine::clearDebugWindow, this, [&cleared] { ++cleared; });
        ConsoleScriptingInterface ownConsole(&own);   // console finds its engine as its parent
        ownConsole.clear();
        QCOMPARE(cleared, 1);
    }
}

void VerifiedSandboxTests::testServerEnginesAreRuled() {
    // the entity script server's engine: always, its scripts counted as the network's whatever their address
    WasmScriptEngine entityServer(ScriptEngine::ENTITY_SERVER_SCRIPT, NO_SCRIPT, "about:Entities 1");
    QVERIFY(entityServer.networkRuled());
    QVERIFY(!inAWorldOfThisComputer(entityServer));
    QCOMPARE(entityServer.ruledOrigin(QUrl("http://127.0.0.1:8797/a.js")), QUrl("about:entity-server"));
    QCOMPARE(entityServer.ruledOrigin(QUrl("https://example.com/a.js")), QUrl("https://example.com/a.js"));
    // an agent: by its assigned script, once; the operator's own (the domain server's upload, this machine, its
    // network) keeps every address
    WasmScriptEngine ownAgent(ScriptEngine::AGENT_SCRIPT, NO_SCRIPT, "http://127.0.0.1:8797/body.js");
    QVERIFY(!ownAgent.networkRuled());
    WasmScriptEngine uploadedAgent(ScriptEngine::AGENT_SCRIPT, NO_SCRIPT, "");
    QVERIFY(!uploadedAgent.networkRuled());
    WasmScriptEngine networkAgent(ScriptEngine::AGENT_SCRIPT, NO_SCRIPT, "https://example.com/agent.js");
    QVERIFY(networkAgent.networkRuled());
    QVERIFY(!inAWorldOfThisComputer(networkAgent));
    QCOMPARE(networkAgent.ruledOrigin(QUrl("http://127.0.0.1/included.js")), QUrl("about:agent"));
    // a client's engines, as before
    WasmScriptEngine client(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, "https://example.invalid/client.js");
    QVERIFY(client.networkRuled());
    QCOMPARE(client.ruledOrigin(QUrl("http://127.0.0.1/x.js")), QUrl("http://127.0.0.1/x.js"));
}

void VerifiedSandboxTests::testAvatarScriptsAreRuledInEveryWorld() {
    // an avatar's scripts run in a client script engine given a world id by the app: the network rule judges them as
    // scripts from elsewhere, whatever world the wearer is in and wherever the avatar's files are
    const QUrl avatarOrigin("about:avatar");
    QVERIFY(!ScriptNetworkPolicy::isLocalOrigin(avatarOrigin));
    QVERIFY(!ScriptNetworkPolicy::isAppScript(avatarOrigin));
    const QList<QUrl> scripts {
        QUrl("https://example.com/avatar/gestures.js"),                    // on the web
        QUrl::fromLocalFile(_root + "/world/entity.js"),                    // a file here
        QUrl::fromLocalFile(_root + "/app/scripts/entities/example.js"),    // one of the app's own scripts
        QUrl("http://localhost:8000/avatar/gestures.js"),                   // this machine, by name
        QUrl("http://192.168.1.20/avatar/gestures.js"),                     // its network
        QUrl("qrc:///scripts/gestures.js"),
    };
    const QList<QUrl> refused {
        QUrl("http://127.0.0.1:8000/status"), QUrl("http://localhost:8000/status"), QUrl("http://192.168.1.1/"),
        QUrl("http://printer.local/"), QUrl::fromLocalFile(_root + "/world/lib.js"), QUrl("ws://127.0.0.1:9000/"),
    };
    for (const char* world : { PUBLIC_WORLD, THIS_MACHINE_WORLD, HOME_NETWORK_WORLD, TRUSTED_NETWORK_WORLD }) {
        setWorld(world);
        for (const QUrl& script : scripts) {
            WasmScriptEngine avatar(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, script.toString());
            avatar.setWorldId(ScriptCaller::newWorld());
            const QByteArray rowText = QByteArray(world) + " " + script.toString().toUtf8();
            const char* row = rowText.constData();
            QVERIFY2(avatar.runsWornScripts(), row);
            QVERIFY2(avatar.networkRuled(), row);
            QVERIFY2(!inAWorldOfThisComputer(avatar), row);
            const QUrl origin = avatar.ruledOrigin(avatar.verifiedScriptOrigin(QString()));
            QVERIFY2(!ScriptNetworkPolicy::isLocalOrigin(origin), row);
            QCOMPARE(origin, script.scheme() == "https" ? script : avatarOrigin);
            QVERIFY2(ScriptNetworkPolicy::applies(origin, avatar.worldPlace()), row);
            for (const QUrl& target : refused) {
                const auto decision = ScriptNetworkPolicy::check(target, origin, avatar.worldPlace());
                QVERIFY2(!decision.allowed && !decision.needsLookup, (rowText + " -> " + target.toString().toUtf8()).constData());
            }
            // a public address is not refused (a name is looked up first, then judged by its address)
            QVERIFY2(ScriptNetworkPolicy::check(QUrl("https://203.0.113.9/data.json"), origin, avatar.worldPlace()).allowed, row);
            const auto named = ScriptNetworkPolicy::check(QUrl("https://example.com/data.json"), origin, avatar.worldPlace());
            QVERIFY2(named.allowed || named.needsLookup, row);
            // a file beside the script is a request too (the app's own scripts are no request, for any script)
            const QString beside = script.resolved(QUrl("lib.js")).toString();
            if (QUrl(beside).isLocalFile() && !ScriptNetworkPolicy::isAppScript(QUrl(beside))) {
                QVERIFY2(!avatar.resolveInclude("lib.js", script.toString(), QString()).contains("url"), row);
                QCOMPARE(avatar.fetchScript(beside, false, QString()).value("status").toString(), QString("Refused"));
            }
        }
    }
    // the visitor's own scripts (no world id), as before: a local one, or any in a local world, keeps every address
    setWorld(PUBLIC_WORLD);
    const QUrl ownFile = QUrl::fromLocalFile(_root + "/world/entity.js");
    WasmScriptEngine own(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, ownFile.toString());
    QVERIFY(!own.runsWornScripts());
    QCOMPARE(own.ruledOrigin(own.verifiedScriptOrigin(QString())), ownFile);
    QVERIFY(!ScriptNetworkPolicy::applies(own.ruledOrigin(ownFile), own.worldPlace()));
    WasmScriptEngine ownFromWeb(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, "https://example.com/client.js");
    QVERIFY(!inAWorldOfThisComputer(ownFromWeb));
    QVERIFY(ScriptNetworkPolicy::applies(ownFromWeb.ruledOrigin(QUrl("https://example.com/client.js")), ownFromWeb.worldPlace()));
    setWorld(THIS_MACHINE_WORLD);
    QVERIFY(inAWorldOfThisComputer(ownFromWeb));
    QVERIFY(!ScriptNetworkPolicy::applies(ownFromWeb.ruledOrigin(QUrl("https://example.com/client.js")), ownFromWeb.worldPlace()));
    // an entities engine's own world, as before
    {
        EntitiesEngine entities;
        QVERIFY(!entities.runsWornScripts());
        QVERIFY(inAWorldOfThisComputer(entities));
    }
    setWorld(PUBLIC_WORLD);
}

void VerifiedSandboxTests::testAppScriptsForAWorldFromTheNetwork() {
    // a world from the network may include and require the app's own libraries (the seats' utils.js): they are no
    // request to the network; anything else of this machine stays refused, a path that climbs out of the folder too
    setWorld(PUBLIC_WORLD);
    EntitiesEngine engine;
    engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
    Warnings warnings(engine);
    const QString network = NETWORK_SCRIPT.toString();
    const QString appLibrary = QUrl::fromLocalFile(_root + "/app/scripts/entities/helper.js").toString();
    QCOMPARE(engine.resolveInclude("/~/entities/helper.js", network, network).value("url").toString(), appLibrary);
    QCOMPARE(engine.resolveModule(appLibrary, QString(), network, network).value("url").toString(), appLibrary);
    // (the fetch itself is shown in-engine: a fetch that downloads runs an event loop this fixture can't host)
    // refused: a file outside the folder, and a path that only starts in it
    const QString outside = QUrl::fromLocalFile(_root + "/outside/other.js").toString();
    for (const QString& target : { outside, "file://" + _root + "/app/scripts/../../outside/other.js" }) {
        QCOMPARE(engine.fetchScript(target, false, network).value("status").toString(), QString("Refused"));
    }
    QVERIFY(!engine.resolveInclude("/~/../../outside/other.js", network, network).contains("url"));
    // a backslash spelling: where it is a separator it climbs and is refused; where it is a name it stays in the folder
    const QVariantMap backslashed = engine.resolveInclude("/~/..\\..\\outside/other.js", network, network);
    if (backslashed.contains("url")) {
        QVERIFY2(ScriptNetworkPolicy::isAppScript(QUrl(backslashed.value("url").toString())),
                 qPrintable(backslashed.value("url").toString()));
    }
    // a link in the folder that points out of it: refused (compared on canonical paths)
    const QString outLink = _root + "/app/scripts/out-link";
#ifdef Q_OS_WIN
    QProcess makeLink;
    makeLink.start("cmd.exe", { "/c", "mklink", "/J", QDir::toNativeSeparators(outLink),
                                QDir::toNativeSeparators(_root + "/outside") });
    QVERIFY(makeLink.waitForFinished(10000));
    QVERIFY2(makeLink.exitStatus() == QProcess::NormalExit && makeLink.exitCode() == 0,
             makeLink.readAllStandardError().constData());
#else
    QVERIFY(QFile::link(_root + "/outside", outLink));
#endif
    QVERIFY(QFileInfo::exists(outLink + "/other.js"));  // the file is there through the link: the row tests what it says
    QVERIFY(!engine.resolveInclude("/~/out-link/other.js", network, network).contains("url"));
    QCOMPARE(engine.fetchScript(QUrl::fromLocalFile(outLink + "/other.js").toString(), false, network)
                 .value("status").toString(), QString("Refused"));
#ifdef Q_OS_WIN
    QVERIFY(QDir().rmdir(outLink));  // the link only; its target stays
#else
    QFile::remove(outLink);
#endif
}

void VerifiedSandboxTests::testWorldMappingDestinations() {
    // a world's mapping routes to its functions and the movement, vehicle, pose and face actions; never to the app's
    // own UI actions or a device's endpoint (security finding #29)
    using namespace controller;
    auto action = [](Action a) {
        return Endpoint::Pointer(std::make_shared<ActionEndpoint>(Input(UserInputMapper::ACTIONS_DEVICE, toInt(a), ChannelType::AXIS)));
    };
    for (Action a : { Action::TOGGLE_MUTE, Action::TOGGLE_PUSHTOTALK, Action::CONTEXT_MENU, Action::CYCLE_CAMERA,
                      Action::TOGGLE_OVERLAY, Action::RETICLE_CLICK, Action::RETICLE_X, Action::RETICLE_Y, Action::RETICLE_LEFT,
                      Action::RETICLE_DOWN, Action::UI_NAV_LATERAL, Action::UI_NAV_SELECT, Action::UI_NAV_BACK,
                      Action::LEFT_HAND_CLICK, Action::RIGHT_HAND_CLICK }) {
        QVERIFY2(!RouteBuilderProxy::worldMayRouteTo(action(a)), qPrintable(QString::number(toInt(a))));
    }
    for (Action a : { Action::TRANSLATE_Z, Action::YAW, Action::DELTA_YAW, Action::STEP_YAW, Action::LONGITUDINAL_FORWARD,
                      Action::YAW_LEFT, Action::BOOM_IN, Action::SPRINT, Action::LEFT_HAND, Action::HEAD, Action::LEFT_ARM,
                      Action::RIGHT_HAND_INDEX1, Action::TRACKED_OBJECT_03, Action::EYEBLINK_L, Action::HEAD_TURN,
                      Action::ACTION1, Action::ACTION2, Action::SHIFT }) {
        QVERIFY2(RouteBuilderProxy::worldMayRouteTo(action(a)), qPrintable(QString::number(toInt(a))));
    }
    // a device's endpoint (the visitor's own controller scripts read the Standard ones), and nothing
    QVERIFY(!RouteBuilderProxy::worldMayRouteTo(std::make_shared<InputEndpoint>(Input(UserInputMapper::STANDARD_DEVICE, 0, ChannelType::BUTTON))));
    QVERIFY(!RouteBuilderProxy::worldMayRouteTo(Endpoint::Pointer()));

    // the guards' mark of a world's call: nested, and gone after
    QVERIFY(!ScriptCaller::isWorld());
    {
        ScriptCaller::WorldScope world(true);
        QVERIFY(ScriptCaller::isWorld());
        {
            ScriptCaller::WorldScope inner(false);
            QVERIFY(ScriptCaller::isWorld());   // an inner call of a world's call is still the world's
        }
        QVERIFY(ScriptCaller::isWorld());
    }
    QVERIFY(!ScriptCaller::isWorld());
}

void VerifiedSandboxTests::testLanWorlds() {
    struct BackToPublicWorld {
        ~BackToPublicWorld() { setWorld(PUBLIC_WORLD); }
    } backToPublicWorld;
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");

    // before its server answers, a world is only what its link says: an address of this computer isn't local yet
    setWorld(PUBLIC_WORLD);
    setWorldAddress(THIS_MACHINE_WORLD);
    QVERIFY(!ScriptNetworkPolicy::isWorldLocal());
    {
        EntitiesEngine engine;
        QVERIFY(!engine.entityScriptsMayBeLocal());
    }
    setWorld(THIS_MACHINE_WORLD);
    QVERIFY(ScriptNetworkPolicy::isWorldLocal());
    QVERIFY(ScriptNetworkPolicy::untrustedLanWorldAddress().isNull());
    QVERIFY(ScriptNetworkPolicy::untrustedLanWorldHint().isEmpty());

    // another computer of the network: judged as a world from the internet, and the builder's line says what
    // happened, why, and how to trust it
    setWorld(HOME_NETWORK_WORLD);
    QVERIFY(!ScriptNetworkPolicy::isWorldLocal());
    QCOMPARE(ScriptNetworkPolicy::untrustedLanWorldAddress(), QHostAddress(HOME_NETWORK_WORLD));
    const QString hint = "This world runs on another computer on your network (192.168.1.20), so it's treated like "
                         "a world from the internet. If that computer is yours, you can trust it: start Darkride "
                         "with the environment variable DARKRIDE_LAN_WORLD_ALLOW_LIST=192.168.1.20. Its scripts can "
                         "then reach the computers you trust, but never this computer's files or "
                         "services.";
    QCOMPARE(ScriptNetworkPolicy::untrustedLanWorldHint(), hint);
    {
        EntitiesEngine engine;
        engine.addEntityScript(NETWORK_SCRIPT, EntityScriptStatus::RUNNING);
        Warnings warnings(engine);
        HttpRequestFactory factory(&engine);
        HttpRequestObject* request = factory.createRequest(NETWORK_SCRIPT.toString());
        bool completed = false;
        QObject guard;
        QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
        request->open("GET", "http://192.168.1.1:9/");
        request->send();
        QTRY_VERIFY(completed);
        QCOMPARE(request->errorCode(), int(QNetworkReply::ContentAccessDenied));
        QCOMPARE(warnings.lines.size(), 1);
        QVERIFY2(warnings.lines[0].endsWith(" " + hint), qPrintable(warnings.lines[0]));
        factory.dispose(request);
        // an entity script that is a file of this computer is refused, and not with the line about trusting the
        // computer: trusting it opens no file of this machine
        const QString refusal = engine.entityScriptRefusal(localScript.toString());
        QVERIFY2(refusal.startsWith("it's a file on this computer"), qPrintable(refusal));
        QVERIFY2(!refusal.contains(ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_ENV), qPrintable(refusal));
    }

    // a computer of the network the person trusts: a trusted computer's world, not this computer's, and no line
    setWorld(TRUSTED_NETWORK_WORLD);
    QVERIFY(ScriptNetworkPolicy::worldPlace() == ScriptNetworkPolicy::Place::TrustedLan);
    QVERIFY(!ScriptNetworkPolicy::isWorldLocal());
    QVERIFY(ScriptNetworkPolicy::untrustedLanWorldAddress().isNull());
    QVERIFY(ScriptNetworkPolicy::untrustedLanWorldHint().isEmpty());
    {
        EntitiesEngine engine;
        QVERIFY(engine.entityWorldPlace() == ScriptNetworkPolicy::Place::TrustedLan);
        QVERIFY(!engine.entityScriptsMayBeLocal());
        QVERIFY(engine.entityScriptRefusal(localScript.toString()).startsWith("it's a file on this computer"));
    }

    // a world on the internet: no line (trusting is for computers of the person's own network)
    setWorld(PUBLIC_WORLD);
    QVERIFY(ScriptNetworkPolicy::untrustedLanWorldHint().isEmpty());
    QVERIFY(!ScriptNetworkPolicy::refusalLine(NETWORK_SCRIPT, QUrl("http://192.168.1.1/"), "x")
                 .contains(ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_ENV));
}

void VerifiedSandboxTests::testATrustedComputersWorldKeepsNoFileAndNoServiceOfThisComputer() {
    using Place = ScriptNetworkPolicy::Place;
    struct BackToPublicWorld {
        ~BackToPublicWorld() { setWorld(PUBLIC_WORLD); }
    } backToPublicWorld;
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    const QUrl appScript = QUrl::fromLocalFile(_root + "/app/scripts/entities/example.js");
    const QUrl fromTheComputer(QString("http://%1/world/entity.js").arg(TRUSTED_NETWORK_WORLD));
    const QUrl listedTarget(QString("http://%1:8080/data.json").arg(TRUSTED_NETWORK_WORLD));
    const QList<QUrl> closed { QUrl("http://127.0.0.1:9/"), QUrl("http://[::1]:9/"), QUrl("http://localhost:9/"),
                               QUrl("ws://127.0.0.1:9/"), QUrl(QString("http://%1/").arg(HOME_NETWORK_WORLD)),
                               QUrl("http://169.254.169.254/"), QUrl("http://printer.local/"),
                               QUrl::fromLocalFile(_root + "/world/lib.js") };
    QVERIFY(ScriptNetworkPolicy::lanWorldAllowList().contains(QHostAddress(TRUSTED_NETWORK_WORLD)));

    setWorld(TRUSTED_NETWORK_WORLD);
    // the name every reader of "a file of this machine" asks by keeps its narrow meaning
    QVERIFY(!ScriptNetworkPolicy::isWorldLocal());
    QVERIFY(ScriptNetworkPolicy::worldPlace() == Place::TrustedLan);
    {
        EntitiesEngine engine;
        for (const QUrl& url : { localScript, appScript, fromTheComputer, NETWORK_SCRIPT }) {
            engine.addEntityScript(url, EntityScriptStatus::RUNNING);
        }
        QVERIFY(engine.worldPlace() == Place::TrustedLan);
        QVERIFY(!inAWorldOfThisComputer(engine));
        // files: as in a world on the internet
        QVERIFY(!engine.entityScriptsMayBeLocal());
        QCOMPARE(engine.verifiedSandbox(localScript.toString()), ENTITIES);
        QCOMPARE(engine.effectiveSandbox(localScript), ENTITIES);
        QVERIFY(!engine.entityScriptRefusal(localScript.toString()).isEmpty());
        QCOMPARE(engine.resolveInclude("lib.js", localScript.toString(), localScript.toString()).value("reason").toString(),
                 QString("outside of original entity script about:Entities"));
        QCOMPARE(engine.fetchScript(QUrl::fromLocalFile(_root + "/world/lib.js").toString(), false, localScript.toString())
                     .value("status").toString(), QString("Refused"));
        // every entity script of it is the world's, wherever it was loaded from: one from the trusted computer's own
        // web address is held to the rule as the engine is
        for (const QUrl& script : { localScript, fromTheComputer, QUrl("http://127.0.0.1:8000/entity.js") }) {
            const QUrl origin = engine.ruledOrigin(script);
            QCOMPARE(origin, ENTITIES);
            QVERIFY2(ScriptNetworkPolicy::applies(origin, engine.worldPlace()), qPrintable(script.toString()));
        }
        QCOMPARE(engine.ruledOrigin(NETWORK_SCRIPT), NETWORK_SCRIPT);
        // the network: this computer and the rest of the network stay closed; the listed computer's web address opens
        for (const QUrl& script : { fromTheComputer, NETWORK_SCRIPT, localScript }) {
            const QUrl origin = engine.ruledOrigin(script);
            for (const QUrl& target : closed) {
                const auto decision = ScriptNetworkPolicy::check(target, origin, engine.worldPlace());
                QVERIFY2(!decision.allowed && !decision.needsLookup,
                         qPrintable(script.toString() + " -> " + target.toString()));
            }
            QVERIFY2(ScriptNetworkPolicy::check(listedTarget, origin, engine.worldPlace()).allowed,
                     qPrintable(script.toString()));
        }
        // a request made by such a script ends refused, as in a world on the internet
        Warnings warnings(engine);
        HttpRequestFactory factory(&engine);
        HttpRequestObject* request = factory.createRequest(fromTheComputer.toString());
        bool completed = false;
        QObject guard;
        QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
        request->open("GET", "http://127.0.0.1:9/");
        request->send();
        QTRY_VERIFY(completed);
        QCOMPARE(request->errorCode(), int(QNetworkReply::ContentAccessDenied));
        QCOMPARE(warnings.lines.size(), 1);
        factory.dispose(request);
        // held one way, to the lowest place: after another world, this engine is in none of the visitor's
        setWorld(THIS_MACHINE_WORLD);
        QVERIFY(engine.worldPlace() == Place::Remote);
        QVERIFY(!engine.entityScriptsMayBeLocal());
        QVERIFY(!ScriptNetworkPolicy::check(listedTarget, engine.ruledOrigin(fromTheComputer), engine.worldPlace()).allowed);
        setWorld(TRUSTED_NETWORK_WORLD);
        QVERIFY(engine.worldPlace() == Place::Remote);
    }
    // the visitor's own script isn't the world's: it goes by the world the client is in, and its own file keeps
    // every address in any of them
    {
        setWorld(TRUSTED_NETWORK_WORLD);
        WasmScriptEngine own(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, localScript.toString());
        QVERIFY(own.worldPlace() == Place::TrustedLan);
        QVERIFY(!ScriptNetworkPolicy::applies(own.ruledOrigin(localScript), own.worldPlace()));
        WasmScriptEngine ownFromWeb(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, "https://example.com/client.js");
        QVERIFY(ScriptNetworkPolicy::applies(ownFromWeb.ruledOrigin(QUrl("https://example.com/client.js")), ownFromWeb.worldPlace()));
    }
    // the control: the same asks in a world of this computer
    setWorld(THIS_MACHINE_WORLD);
    QVERIFY(ScriptNetworkPolicy::isWorldLocal());
    {
        EntitiesEngine engine;
        engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);
        QVERIFY(engine.worldPlace() == Place::ThisComputer);
        QVERIFY(engine.entityScriptsMayBeLocal());
        QCOMPARE(engine.verifiedSandbox(localScript.toString()), localScript);
        QCOMPARE(engine.ruledOrigin(localScript), localScript);
        QVERIFY(engine.entityScriptRefusal(localScript.toString()).isEmpty());
        for (const QUrl& target : closed) {
            QVERIFY2(ScriptNetworkPolicy::check(target, engine.ruledOrigin(localScript), engine.worldPlace()).allowed,
                     qPrintable(target.toString()));
        }
    }
    // the script cache keeps the three places apart, with one key form
    const QUrl origin("about:Entities");
    QCOMPARE(ScriptCache::ruleKey(origin, Place::Remote), QString("about:Entities|remote"));
    QCOMPARE(ScriptCache::ruleKey(origin, Place::TrustedLan), QString("about:Entities|lan"));
    QCOMPARE(ScriptCache::ruleKey(origin, Place::ThisComputer), QString("about:Entities|local"));
}

void VerifiedSandboxTests::testWorldScriptReadsNoFiles() {
    // in a world on this computer, where the network rule keeps every address: a world's script still reads no file
    // through a request (before, only the network library's lack of file: for such a request stopped it)
    setWorld(THIS_MACHINE_WORLD);
    struct BackToPublicWorld {
        ~BackToPublicWorld() { setWorld(PUBLIC_WORLD); }
    } backToPublicWorld;
    const QUrl localScript = QUrl::fromLocalFile(_root + "/world/entity.js");
    const QUrl file = QUrl::fromLocalFile(_root + "/world/lib.js");

    auto run = [&](ScriptEngine& engine, HttpRequestFactory& factory, const QString& claim, int& errorCode) {
        HttpRequestObject* request = factory.createRequest(claim);
        bool completed = false;
        QObject guard;
        QObject::connect(request, &HttpRequestObject::requestComplete, &guard, [&completed] { completed = true; });
        request->open("GET", file.toString());
        request->send();
        QVERIFY(!completed);    // ends after send() has returned, as a refused request does
        QTRY_VERIFY_WITH_TIMEOUT(completed, 10000);
        errorCode = request->errorCode();
        factory.dispose(request);
        Q_UNUSED(engine);
    };
    {
        EntitiesEngine engine;
        engine.addEntityScript(localScript, EntityScriptStatus::RUNNING);
        QVERIFY(inAWorldOfThisComputer(engine));
        Warnings warnings(engine);
        HttpRequestFactory factory(&engine);
        int errorCode = 0;
        run(engine, factory, localScript.toString(), errorCode);
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(errorCode, int(QNetworkReply::ContentAccessDenied));
        QCOMPARE(warnings.lines.size(), 1);
        QCOMPARE(warnings.lines[0], localScript.toDisplayString() + " may not read " + file.toDisplayString() +
                                        ": a world's script reads no files of this computer through a request.");
    }
    // the control: the visitor's own script isn't a world's, and this rule doesn't speak for it
    {
        WasmScriptEngine engine(ScriptEngine::CLIENT_SCRIPT, NO_SCRIPT, localScript.toString());
        Warnings warnings(engine);
        HttpRequestFactory factory(&engine);
        int errorCode = 0;
        run(engine, factory, localScript.toString(), errorCode);
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY(errorCode != int(QNetworkReply::ContentAccessDenied));
        QVERIFY2(!warnings.lines.join("\n").contains("reads no files"), qPrintable(warnings.lines.join("\n")));
    }
}

void VerifiedSandboxTests::testStrictWinsOverTheAllowList() {
    if (!ScriptNetworkPolicy::isStrict()) {
        // the strict switch is read once, at start: this test runs again in a process of its own with it on
        QProcess child;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert("DARKRIDE_SCRIPT_NETWORK_STRICT", "1");
        child.setProcessEnvironment(environment);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(), { "testStrictWinsOverTheAllowList" });
        QVERIFY(child.waitForStarted(30000));
        QVERIFY(child.waitForFinished(300000));
        const QByteArray output = child.readAll();
        QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.right(4000).constData());
        QVERIFY2(output.contains("PASS   : VerifiedSandboxTests::testStrictWinsOverTheAllowList()"),
                 output.right(4000).constData());
        return;
    }
    // every world counts as remote, the trusted computer's and this computer's too: nothing loosens the switch
    struct BackToPublicWorld {
        ~BackToPublicWorld() { setWorld(PUBLIC_WORLD); }
    } backToPublicWorld;
    QVERIFY(ScriptNetworkPolicy::lanWorldAllowList().contains(QHostAddress(TRUSTED_NETWORK_WORLD)));
    for (const char* world : { TRUSTED_NETWORK_WORLD, THIS_MACHINE_WORLD }) {
        setWorld(world);
        QVERIFY2(!ScriptNetworkPolicy::isWorldLocal(), world);
        QVERIFY2(ScriptNetworkPolicy::worldPlace() == ScriptNetworkPolicy::Place::Remote, world);
        QVERIFY2(ScriptNetworkPolicy::applies(ENTITIES, ScriptNetworkPolicy::worldPlace()), world);
        QVERIFY2(ScriptNetworkPolicy::untrustedLanWorldHint().isEmpty(), world);
        EntitiesEngine engine;
        QVERIFY2(!engine.entityScriptsMayBeLocal(), world);
        QVERIFY2(!inAWorldOfThisComputer(engine), world);
    }
}

// An entity script's error text is kept whole when it fits in MAX_ENTITY_SCRIPT_ERROR_INFO characters; a longer one
// is kept by its beginning and ends in "…", and no character is cut in half.
void VerifiedSandboxTests::testAnEntityScriptsErrorTextIsKeptShort() {
    const int max = ScriptEngine::MAX_ENTITY_SCRIPT_ERROR_INFO;
    QCOMPARE(max, 4096);
    const QString fits(max, 'a');
    QCOMPARE(ScriptEngine::entityScriptErrorInfo(QString()), QString());
    QCOMPARE(ScriptEngine::entityScriptErrorInfo("Error: no such thing"), QString("Error: no such thing"));
    QCOMPARE(ScriptEngine::entityScriptErrorInfo(fits), fits);
    const QString cut = ScriptEngine::entityScriptErrorInfo(fits + "b");
    QCOMPARE(cut.size(), max);
    QCOMPARE(cut, QString(max - 1, 'a') + QChar(0x2026));
    // a pair (one character in two halves) that straddles the cut is left out whole
    const QString pair = QString::fromUcs4(U"\U0001F600");
    QCOMPARE(pair.size(), 2);
    const QString straddles = QString(max - 2, 'a') + pair + "tail";
    const QString cutBeforePair = ScriptEngine::entityScriptErrorInfo(straddles);
    QCOMPARE(cutBeforePair, QString(max - 2, 'a') + QChar(0x2026));

    // the details an engine keeps, set whole or by status
    class Engine : public EntitiesEngine {
    public:
        QString kept(const EntityItemID& id) const {
            EntityScriptDetails details;
            return getEntityScriptDetails(id, details) ? details.errorInfo : QString("none");
        }
        void setWhole(const EntityItemID& id, const QString& errorInfo) {
            EntityScriptDetails details;
            details.status = EntityScriptStatus::ERROR_RUNNING_SCRIPT;
            details.errorInfo = errorInfo;
            setEntityScriptDetails(id, details);
        }
        void setByStatus(const EntityItemID& id, const QString& errorInfo) {
            updateEntityScriptStatus(id, EntityScriptStatus::ERROR_RUNNING_SCRIPT, errorInfo);
        }
    } engine;
    const QString huge(1024 * 1024, 'x');
    const EntityItemID first(QUuid::createUuid());
    const EntityItemID second(QUuid::createUuid());
    engine.setWhole(first, huge);
    QCOMPARE(engine.kept(first), QString(max - 1, 'x') + QChar(0x2026));
    engine.setByStatus(second, huge);
    QCOMPARE(engine.kept(second), QString(max - 1, 'x') + QChar(0x2026));
    engine.setWhole(first, "short");
    QCOMPARE(engine.kept(first), QString("short"));
    engine.setByStatus(second, "short");
    QCOMPARE(engine.kept(second), QString("short"));
}
