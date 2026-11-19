//
//  LocationUpdateTests.cpp
//  tests/location-update/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "LocationUpdateTests.h"

#include <QtCore/QJsonObject>
#include <QtCore/QStringList>

#include <LocationUpdate.h>

QTEST_GUILESS_MAIN(LocationUpdateTests)

namespace {
    const QUuid PLACE_ID("{11111111-2222-3333-4444-555555555555}");
    const QUuid DOMAIN_ID("{66666666-7777-8888-9999-aaaaaaaaaaaa}");
    const QUuid NODE_ID("{bbbbbbbb-cccc-dddd-eeee-ffffffffffff}");

    // a place with every field filled in: what the app knows in a world listed in the metaverse
    LocationUpdate::Place fullPlace() {
        LocationUpdate::Place place;
        place.path = "/1,2,3/0,0,0,1";
        place.placeID = PLACE_ID;
        place.domainID = DOMAIN_ID;
        place.networkAddress = "192.0.2.7";
        place.networkPort = 40102;
        place.nodeID = NODE_ID;
        return place;
    }
    QStringList sortedKeys(const QJsonObject& object) {
        QStringList keys = object.keys();
        keys.sort();
        return keys;
    }
    const QStringList TWO_KEYS { "availability", "connected" };
}

void LocationUpdateTests::testNotDiscoverableHasExactlyTwoKeys_data() {
    QTest::addColumn<bool>("connected");
    QTest::addColumn<QString>("availability");
    QTest::addColumn<bool>("withPlace");
    // the setting "no one", in a world and between worlds, with the place known and not
    QTest::newRow("none, connected, place known") << true << "none" << true;
    QTest::newRow("none, not connected, place known") << false << "none" << true;
    QTest::newRow("none, connected, no place") << true << "none" << false;
    // a world that is a file on the person's own computer, whatever their setting
    QTest::newRow("all, a file world") << true << "all" << true;
    QTest::newRow("friends, a file world") << true << "friends" << true;
    QTest::newRow("connections, a file world") << false << "connections" << true;
}

void LocationUpdateTests::testNotDiscoverableHasExactlyTwoKeys() {
    QFETCH(bool, connected);
    QFETCH(QString, availability);
    QFETCH(bool, withPlace);
    QJsonObject body = LocationUpdate::body(false, connected, availability,
                                            withPlace ? fullPlace() : LocationUpdate::Place());
    // the whole key set, so a key added later fails here
    QCOMPARE(sortedKeys(body), TWO_KEYS);
    QCOMPARE(body.value("availability").toString(), availability);
    QCOMPARE(body.value("connected").toBool(true), false);
}

void LocationUpdateTests::testNotDiscoverableIsNeverConnected() {
    QJsonObject body = LocationUpdate::body(false, true, "none", fullPlace());
    QVERIFY(body.value("connected").isBool());
    QCOMPARE(body.value("connected").toBool(), false);
}

void LocationUpdateTests::testDiscoverableHasThePlace() {
    QJsonObject body = LocationUpdate::body(true, true, "all", fullPlace());
    QCOMPARE(sortedKeys(body), QStringList({ "availability", "connected", "domain_id", "network_address",
                                             "network_port", "node_id", "path", "place_id" }));
    QCOMPARE(body.value("connected").toBool(), true);
    QCOMPARE(body.value("availability").toString(), QString("all"));
    QCOMPARE(body.value("path").toString(), QString("/1,2,3/0,0,0,1"));
    QCOMPARE(body.value("place_id").toString(), QString("11111111-2222-3333-4444-555555555555"));
    QCOMPARE(body.value("domain_id").toString(), QString("66666666-7777-8888-9999-aaaaaaaaaaaa"));
    QCOMPARE(body.value("network_address").toString(), QString("192.0.2.7"));
    QCOMPARE(body.value("network_port").toInt(), 40102);
    QCOMPARE(body.value("node_id").toString(), QString("bbbbbbbb-cccc-dddd-eeee-ffffffffffff"));

    // between worlds: the same keys, not connected
    QJsonObject between = LocationUpdate::body(true, false, "friends", fullPlace());
    QCOMPARE(sortedKeys(between), sortedKeys(body));
    QCOMPARE(between.value("connected").toBool(true), false);
}

void LocationUpdateTests::testDiscoverableWithoutPlaceOrDomainID() {
    // a world the metaverse doesn't list: no place id and no domain id, so neither key
    LocationUpdate::Place place = fullPlace();
    place.placeID = QUuid();
    place.domainID = QUuid();
    QJsonObject body = LocationUpdate::body(true, true, "all", place);
    QCOMPARE(sortedKeys(body), QStringList({ "availability", "connected", "network_address", "network_port",
                                             "node_id", "path" }));
}

void LocationUpdateTests::testDiscoverableThenNotChangesTheBody() {
    // the person turns their setting to "no one" in a world: the next body has the two keys only, and it differs
    // from the one before, which is what makes the app send it
    QJsonObject before = LocationUpdate::body(true, true, "all", fullPlace());
    QJsonObject after = LocationUpdate::body(false, true, "none", fullPlace());
    QVERIFY(after != before);
    QCOMPARE(sortedKeys(after), TWO_KEYS);
    QCOMPARE(after.value("availability").toString(), QString("none"));
    QCOMPARE(after.value("connected").toBool(true), false);
    // and the very first body of an app run is the same as any other when not discoverable
    QVERIFY(after != QJsonObject());
    QCOMPARE(after, LocationUpdate::body(false, false, "none", LocationUpdate::Place()));
}
