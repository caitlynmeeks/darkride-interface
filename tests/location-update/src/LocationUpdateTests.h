//
//  LocationUpdateTests.h
//  tests/location-update/src
//
//  The body of the app's location update to the metaverse (interface/src/LocationUpdate.h). When the person is not
//  discoverable it has exactly two keys, "connected" and "availability"; when they are, those and the place.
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
    void testNotDiscoverableHasExactlyTwoKeys_data();
    void testNotDiscoverableHasExactlyTwoKeys();
    void testNotDiscoverableIsNeverConnected();
    void testDiscoverableHasThePlace();
    void testDiscoverableWithoutPlaceOrDomainID();
    void testDiscoverableThenNotChangesTheBody();
};

#endif // hifi_LocationUpdateTests_h
