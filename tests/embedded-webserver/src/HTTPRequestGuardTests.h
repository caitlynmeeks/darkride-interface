//
//  HTTPRequestGuardTests.h
//  tests/embedded-webserver/src
//
//  The settings page's request checks (HTTPRequestGuard.h): what counts as protected, the Basic compare, which peers
//  and Host names it answers before it's protected, and the cross-site check on requests that change something.
//
//  Created by servers on 2026-11-11.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_HTTPRequestGuardTests_h
#define hifi_HTTPRequestGuardTests_h

#pragma once

#include <QtTest/QtTest>

class HTTPRequestGuardTests : public QObject {
    Q_OBJECT
private slots:
    void protectedNeedsAPasswordHash();
    void listenAddressChoice();
    void emptyStoredHashRefuses();
    void loopbackPeers();
    void hostNames();
    void anotherSitesOriginIsRefused();
    void nullOriginIsRefused();
    void crossSiteFetchWithoutOriginIsRefused();
    void anotherSitesRefererIsRefused();
    void noOriginOrRefererGoesOnToThePassword();
    void thePagesOwnOriginPasses();
    void otherCrossSiteCases();
    void readsAreNotChecked();
    void checksInOrder();
};

#endif // hifi_HTTPRequestGuardTests_h
