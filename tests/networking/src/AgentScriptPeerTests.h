//
//  AgentScriptPeerTests.h
//  tests/networking/src
//
//  Created by servers on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_AgentScriptPeerTests_h
#define hifi_AgentScriptPeerTests_h

#include <QtTest/QtTest>

// security #131: a Run-a-script agent's script goes only to that agent's own computer (isAddressOfNode).
class AgentScriptPeerTests : public QObject {
    Q_OBJECT
private slots:
    void rightAddressMatches();
    void wrongAddressRefused();
    void ipv4MappedMatchesEitherWay();
    void loopbackOnlyForLoopbackAgent();
    void nullNeverMatches();
};

#endif // hifi_AgentScriptPeerTests_h
