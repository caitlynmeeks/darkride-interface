//
//  HTTPManagerListenTests.h
//  tests/embedded-webserver/src
//
//  HTTPManager::setListenAddress: the move between 127.0.0.1 and every address on the same port, another computer's
//  connection closed on the move to 127.0.0.1, and a listen that fails leaves nothing listening without quitting.
//  The other computer is this one at its own network address, so those cases skip on a machine without one.
//
//  Created by servers on 2026-11-11.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_HTTPManagerListenTests_h
#define hifi_HTTPManagerListenTests_h

#pragma once

#include <QtTest/QtTest>

class HTTPManagerListenTests : public QObject {
    Q_OBJECT
private slots:
    void movesBetweenAddresses();
    void networkAddressReachesOnlyOnEveryAddress();
    void moveClosesOtherComputersConnections();
    void failedListenLeavesNothingListening();
};

#endif // hifi_HTTPManagerListenTests_h
