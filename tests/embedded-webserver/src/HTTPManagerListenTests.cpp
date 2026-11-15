//
//  HTTPManagerListenTests.cpp
//  tests/embedded-webserver/src
//
//  Created by servers on 2026-11-11.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "HTTPManagerListenTests.h"

#include <QtNetwork/QNetworkInterface>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <HTTPConnection.h>
#include <HTTPManager.h>

QTEST_MAIN(HTTPManagerListenTests)

namespace {

const int WAIT_MS = 3000;

quint16 freePort() {
    QTcpServer probe;
    if (!probe.listen(QHostAddress::AnyIPv4, 0)) {
        return 0;
    }
    const quint16 port = probe.serverPort();
    probe.close();
    return port;
}

// this computer's own network address (not loopback), or a null address
QHostAddress networkAddress() {
    for (const QNetworkInterface& networkInterface : QNetworkInterface::allInterfaces()) {
        const auto flags = networkInterface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning) ||
            (flags & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : networkInterface.addressEntries()) {
            const QHostAddress address = entry.ip();
            if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback()) {
                return address;
            }
        }
    }
    return QHostAddress();
}

bool connects(const QHostAddress& address, quint16 port) {
    QTcpSocket socket;
    socket.connectToHost(address, port);
    const bool connected = socket.waitForConnected(WAIT_MS);
    socket.abort();
    return connected;
}

int connectionCount(const HTTPManager& manager) {
    return manager.findChildren<HTTPConnection*>(QString(), Qt::FindDirectChildrenOnly).size();
}

}  // namespace

void HTTPManagerListenTests::movesBetweenAddresses() {
    const quint16 port = freePort();
    QVERIFY(port != 0);

    HTTPManager manager(QHostAddress::LocalHost, port, QString());
    QVERIFY(manager.isListening());
    QCOMPARE(manager.serverAddress(), QHostAddress(QHostAddress::LocalHost));

    QVERIFY(manager.setListenAddress(QHostAddress::AnyIPv4));
    QVERIFY(manager.isListening());
    QCOMPARE(manager.serverAddress(), QHostAddress(QHostAddress::AnyIPv4));
    QCOMPARE(manager.serverPort(), port);

    QVERIFY(manager.setListenAddress(QHostAddress::LocalHost));
    QCOMPARE(manager.serverAddress(), QHostAddress(QHostAddress::LocalHost));
    QCOMPARE(manager.serverPort(), port);

    // the same address again: nothing to do
    QVERIFY(manager.setListenAddress(QHostAddress::LocalHost));
    QVERIFY(manager.isListening());
}

void HTTPManagerListenTests::networkAddressReachesOnlyOnEveryAddress() {
    const QHostAddress lan = networkAddress();
    if (lan.isNull()) {
        QSKIP("no network address on this machine");
    }
    const quint16 port = freePort();
    QVERIFY(port != 0);

    HTTPManager manager(QHostAddress::LocalHost, port, QString());
    QVERIFY(connects(QHostAddress::LocalHost, port));
    QVERIFY(!connects(lan, port));

    QVERIFY(manager.setListenAddress(QHostAddress::AnyIPv4));
    QVERIFY(connects(lan, port));

    // and an answer comes back over it (no handler, no files: 404)
    QTcpSocket socket;
    socket.connectToHost(lan, port);
    QVERIFY(socket.waitForConnected(WAIT_MS));
    socket.write("GET / HTTP/1.1\r\nHost: " + lan.toString().toLatin1() + "\r\n\r\n");
    QTRY_VERIFY_WITH_TIMEOUT(socket.bytesAvailable() > 0, WAIT_MS);
    QVERIFY(socket.readAll().startsWith("HTTP/1.1 404"));

    QVERIFY(manager.setListenAddress(QHostAddress::LocalHost));
    QVERIFY(!connects(lan, port));
    QVERIFY(connects(QHostAddress::LocalHost, port));
}

void HTTPManagerListenTests::moveClosesOtherComputersConnections() {
    const QHostAddress lan = networkAddress();
    if (lan.isNull()) {
        QSKIP("no network address on this machine");
    }
    const quint16 port = freePort();
    QVERIFY(port != 0);

    HTTPManager manager(QHostAddress::AnyIPv4, port, QString());

    // two requests not yet finished (no blank line after the headers): one from the network, one from this computer
    QTcpSocket fromLan;
    fromLan.connectToHost(lan, port);
    QVERIFY(fromLan.waitForConnected(WAIT_MS));
    fromLan.write("GET / HTTP/1.1\r\n");

    QTcpSocket fromHere;
    fromHere.connectToHost(QHostAddress::LocalHost, port);
    QVERIFY(fromHere.waitForConnected(WAIT_MS));
    fromHere.write("GET / HTTP/1.1\r\n");

    QTRY_COMPARE_WITH_TIMEOUT(connectionCount(manager), 2, WAIT_MS);

    QVERIFY(manager.setListenAddress(QHostAddress::LocalHost));

    // the network one is closed; the local one stays and gets its answer
    QTRY_COMPARE_WITH_TIMEOUT(fromLan.state(), QAbstractSocket::UnconnectedState, WAIT_MS);
    QTRY_COMPARE_WITH_TIMEOUT(connectionCount(manager), 1, WAIT_MS);
    QCOMPARE(fromHere.state(), QAbstractSocket::ConnectedState);

    fromHere.write("Host: localhost\r\n\r\n");
    QTRY_VERIFY_WITH_TIMEOUT(fromHere.bytesAvailable() > 0, WAIT_MS);
    QVERIFY(fromHere.readAll().startsWith("HTTP/1.1 404"));
}

void HTTPManagerListenTests::failedListenLeavesNothingListening() {
    const quint16 port = freePort();
    QVERIFY(port != 0);

    HTTPManager manager(QHostAddress::LocalHost, port, QString());
    QVERIFY(manager.isListening());

    // 192.0.2.1 (TEST-NET-1) isn't this machine's, so the listen fails: logged, nothing listens, no quit
    QTest::ignoreMessage(QtCriticalMsg, QRegularExpression("Can't listen on"));
    QVERIFY(!manager.setListenAddress(QHostAddress("192.0.2.1")));
    QVERIFY(!manager.isListening());
    QVERIFY(!connects(QHostAddress::LocalHost, port));  // never left on the old address

    // a later move listens again
    QVERIFY(manager.setListenAddress(QHostAddress::LocalHost));
    QVERIFY(manager.isListening());
    QVERIFY(connects(QHostAddress::LocalHost, port));
}
