//
//  LocationUpdateTests.h
//  tests/location-update/src
//
//  The body of the app's location update to the metaverse (interface/src/LocationUpdate.h). When the person is not
//  discoverable it has exactly two keys, "connected" and "availability"; when they are, those and "path",
//  "domain_id" and "node_id".
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_LocationUpdateTests_h
#define hifi_LocationUpdateTests_h

#include <QtTest/QtTest>

class LocationUpdateTests : public QObject {
    Q_OBJECT
private slots:
    void testDiscoverableOnlyOnceTheAccountsValueIsKnown_data();
    void testDiscoverableOnlyOnceTheAccountsValueIsKnown();
    void testNotDiscoverableHasExactlyTwoKeys_data();
    void testNotDiscoverableHasExactlyTwoKeys();
    void testNotDiscoverableIsNeverConnected();
    void testDiscoverableHasThePlace();
    void testDiscoverableWithoutDomainID();
    void testDiscoverableThenNotChangesTheBody();
};

#endif // hifi_LocationUpdateTests_h
