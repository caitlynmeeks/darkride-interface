//
//  AgentScriptPeerTests.cpp
//  tests/networking/src
//
//  Created by servers on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AgentScriptPeerTests.h"

#include <HifiSockAddr.h>

QTEST_MAIN(AgentScriptPeerTests)

namespace {
const QHostAddress AGENT_PUBLIC("203.0.113.7");
const QHostAddress AGENT_LOCAL("192.168.1.20");
const QHostAddress VISITOR("198.51.100.9");
const QList<QHostAddress> REMOTE_AGENT { AGENT_PUBLIC, AGENT_LOCAL, AGENT_PUBLIC };
}

void AgentScriptPeerTests::rightAddressMatches() {
    QVERIFY(isAddressOfNode(AGENT_PUBLIC, REMOTE_AGENT));
    QVERIFY(isAddressOfNode(AGENT_LOCAL, REMOTE_AGENT));
    QVERIFY(isAddressOfNode(QHostAddress("2001:db8::7"), { QHostAddress("2001:db8::7") }));
}

void AgentScriptPeerTests::wrongAddressRefused() {
    // a visitor who saw the agent's avatar id elsewhere
    QVERIFY(!isAddressOfNode(VISITOR, REMOTE_AGENT));
    QVERIFY(!isAddressOfNode(QHostAddress("203.0.113.8"), REMOTE_AGENT));
    QVERIFY(!isAddressOfNode(QHostAddress("2001:db8::8"), { QHostAddress("2001:db8::7") }));
    QVERIFY(!isAddressOfNode(VISITOR, {}));
}

void AgentScriptPeerTests::ipv4MappedMatchesEitherWay() {
    QVERIFY(isAddressOfNode(QHostAddress("::ffff:203.0.113.7"), REMOTE_AGENT));
    QVERIFY(isAddressOfNode(AGENT_PUBLIC, { QHostAddress("::ffff:203.0.113.7") }));
    QVERIFY(!isAddressOfNode(QHostAddress("::ffff:198.51.100.9"), REMOTE_AGENT));
    QVERIFY(isAddressOfNode(QHostAddress("::ffff:127.0.0.1"), { QHostAddress::LocalHost }));
}

void AgentScriptPeerTests::loopbackOnlyForLoopbackAgent() {
    // a program on the server's own computer gets a remote agent's script: no
    QVERIFY(!isAddressOfNode(QHostAddress::LocalHost, REMOTE_AGENT));
    QVERIFY(!isAddressOfNode(QHostAddress::LocalHostIPv6, REMOTE_AGENT));
    // an agent running on the server's computer, connected over loopback: yes, whichever loopback form
    const QList<QHostAddress> localAgent { QHostAddress::LocalHost, AGENT_LOCAL };
    QVERIFY(isAddressOfNode(QHostAddress::LocalHost, localAgent));
    QVERIFY(isAddressOfNode(QHostAddress::LocalHostIPv6, localAgent));
    QVERIFY(isAddressOfNode(QHostAddress("127.0.0.2"), localAgent));
    // a loopback agent's script isn't given to a remote peer
    QVERIFY(!isAddressOfNode(VISITOR, { QHostAddress::LocalHost }));
}

void AgentScriptPeerTests::nullNeverMatches() {
    QVERIFY(!isAddressOfNode(QHostAddress(), { QHostAddress(), AGENT_PUBLIC }));
    QVERIFY(!isAddressOfNode(VISITOR, { QHostAddress(), QHostAddress() }));
}
