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
    const QUuid DOMAIN_ID("{66666666-7777-8888-9999-aaaaaaaaaaaa}");
    const QUuid NODE_ID("{bbbbbbbb-cccc-dddd-eeee-ffffffffffff}");

    // a place with every field filled in: what the app knows in a world listed in the metaverse
    LocationUpdate::Place fullPlace() {
        LocationUpdate::Place place;
        place.path = "/1,2,3/0,0,0,1";
        place.domainID = DOMAIN_ID;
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

void LocationUpdateTests::testDiscoverableOnlyOnceTheAccountsValueIsKnown_data() {
    QTest::addColumn<bool>("known");
    QTest::addColumn<QString>("setting");
    QTest::addColumn<bool>("fileWorld");
    QTest::addColumn<QStringList>("keys");
    const QStringList ONE_KEY { "connected" };
    const QStringList WITH_PLACE { "availability", "connected", "domain_id", "node_id", "path" };
    // before the account's value has been read in this run, whatever the app has stored: no place, and not the
    // stored setting either
    QTest::newRow("not known, stored friends") << false << "friends" << false << ONE_KEY;
    QTest::newRow("not known, stored all") << false << "all" << false << ONE_KEY;
    QTest::newRow("not known, stored none") << false << "none" << false << ONE_KEY;
    // once it has been read
    QTest::newRow("known, friends") << true << "friends" << false << WITH_PLACE;
    QTest::newRow("known, all") << true << "all" << false << WITH_PLACE;
    QTest::newRow("known, none") << true << "none" << false << TWO_KEYS;
    QTest::newRow("known, friends, a file world") << true << "friends" << true << TWO_KEYS;
    // a setting that is none of the known ones has no word: never a place
    QTest::newRow("known, a setting without a word") << true << "" << false << ONE_KEY;
}

void LocationUpdateTests::testDiscoverableOnlyOnceTheAccountsValueIsKnown() {
    QFETCH(bool, known);
    QFETCH(QString, setting);
    QFETCH(bool, fileWorld);
    QFETCH(QStringList, keys);
    QJsonObject body = LocationUpdate::update(known, setting, fileWorld, true, fullPlace());
    // the whole key set
    QCOMPARE(sortedKeys(body), keys);
    QCOMPARE(body.value("connected").toBool(true), keys.contains("path"));
    if (known) {
        QCOMPARE(body.value("availability").toString(), setting);
    }
    if (!setting.isEmpty()) {
        QCOMPARE(LocationUpdate::isDiscoverable(known, setting == "none", fileWorld), keys.contains("path"));
    }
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
    // the whole key set: nothing of the world server's network address, and no place id
    QCOMPARE(sortedKeys(body), QStringList({ "availability", "connected", "domain_id", "node_id", "path" }));
    QCOMPARE(body.value("connected").toBool(), true);
    QCOMPARE(body.value("availability").toString(), QString("all"));
    QCOMPARE(body.value("path").toString(), QString("/1,2,3/0,0,0,1"));
    QCOMPARE(body.value("domain_id").toString(), QString("66666666-7777-8888-9999-aaaaaaaaaaaa"));
    QCOMPARE(body.value("node_id").toString(), QString("bbbbbbbb-cccc-dddd-eeee-ffffffffffff"));

    // between worlds: the same keys, not connected
    QJsonObject between = LocationUpdate::body(true, false, "friends", fullPlace());
    QCOMPARE(sortedKeys(between), sortedKeys(body));
    QCOMPARE(between.value("connected").toBool(true), false);
}

void LocationUpdateTests::testDiscoverableWithoutDomainID() {
    // a world without an id (one the metaverse doesn't list): no "domain_id" key
    LocationUpdate::Place place = fullPlace();
    place.domainID = QUuid();
    QJsonObject body = LocationUpdate::body(true, true, "all", place);
    QCOMPARE(sortedKeys(body), QStringList({ "availability", "connected", "node_id", "path" }));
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
