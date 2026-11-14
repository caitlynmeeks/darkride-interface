//
//  PlaceDomainLookupTests.cpp
//
//  Created by servers on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "PlaceDomainLookupTests.h"

#include <AddressManager.h>

QTEST_GUILESS_MAIN(PlaceDomainLookupTests)

namespace {

const QString WORLD_ID = "6f1c2d3e-4a5b-4c6d-8e7f-0a1b2c3d4e5f";

QVariantMap domain(const QString& id) {
    return QVariantMap {
        { "id", id },
        { "network_address", "world.example" },
        { "network_port", 40102 },
    };
}

// the metaverse's answer to a place-name lookup (its "data" object)
QVariantMap placeAnswer(const QVariantMap& place) {
    return QVariantMap { { "place", place } };
}

}  // namespace

void PlaceDomainLookupTests::placeAnswerKeepsIdAndName() {
    const auto kept = AddressManager::placeDomainFromLookup(
        placeAnswer({ { "name", "darkside" }, { "path", "/0,0,0" }, { "domain", domain(WORLD_ID) } }), false);
    QCOMPARE(kept.id, QUuid(WORLD_ID));
    QCOMPARE(kept.name, QString("darkside"));
}

void PlaceDomainLookupTests::placeRootIsRead() {
    // goToAddressFromObject reads a place's "root" when it has one; the kept place follows it
    const auto kept = AddressManager::placeDomainFromLookup(
        placeAnswer({ { "root", QVariantMap { { "name", "port-amarelle" }, { "domain", domain(WORLD_ID) } } } }), false);
    QCOMPARE(kept.id, QUuid(WORLD_ID));
    QCOMPARE(kept.name, QString("port-amarelle"));
}

void PlaceDomainLookupTests::domainIdAnswerKeepsItsPlaceName() {
    QVariantMap withDefault = domain(WORLD_ID);
    withDefault["default_place_name"] = "darkside";
    auto kept = AddressManager::placeDomainFromLookup({ { "domain", withDefault } }, false);
    QCOMPARE(kept.id, QUuid(WORLD_ID));
    QCOMPARE(kept.name, QString("darkside"));

    // the domain's temporary name comes first, as goToAddressFromObject shows it
    QVariantMap withTemporary = withDefault;
    withTemporary["name"] = "darkside-temp";
    kept = AddressManager::placeDomainFromLookup({ { "domain", withTemporary } }, false);
    QCOMPARE(kept.name, QString("darkside-temp"));
}

void PlaceDomainLookupTests::userLocationKeepsNothing() {
    // where a user is comes from that user's own app: nothing kept, whatever the answer looks like
    const QVariantMap location {
        { "location", QVariantMap { { "online", true },
                                    { "root", QVariantMap { { "name", "darkside" }, { "domain", domain(WORLD_ID) } } } } }
    };
    auto kept = AddressManager::placeDomainFromLookup(location, true);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());
    kept = AddressManager::placeDomainFromLookup(location, false);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());

    // a place-shaped answer to a user lookup keeps nothing either
    kept = AddressManager::placeDomainFromLookup(
        placeAnswer({ { "name", "darkside" }, { "domain", domain(WORLD_ID) } }), true);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());
}

void PlaceDomainLookupTests::offlinePlaceKeepsNothing() {
    const auto kept = AddressManager::placeDomainFromLookup(
        placeAnswer({ { "name", "darkside" }, { "online", false }, { "domain", domain(WORLD_ID) } }), false);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());
}

void PlaceDomainLookupTests::noNameOrNoIdKeepsNothing() {
    // both or neither: an id without a place name, or a name without a readable id, keeps nothing
    auto kept = AddressManager::placeDomainFromLookup(placeAnswer({ { "domain", domain(WORLD_ID) } }), false);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());

    kept = AddressManager::placeDomainFromLookup(placeAnswer({ { "name", "darkside" }, { "domain", domain("") } }), false);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());

    kept = AddressManager::placeDomainFromLookup(
        placeAnswer({ { "name", "darkside" }, { "domain", domain("not-a-domain-id") } }), false);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());

    kept = AddressManager::placeDomainFromLookup(placeAnswer({ { "name", "darkside" } }), false);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());

    kept = AddressManager::placeDomainFromLookup(QVariantMap(), false);
    QVERIFY(kept.id.isNull());
    QVERIFY(kept.name.isEmpty());
}
