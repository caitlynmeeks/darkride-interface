//
//  ZoneShapeTests.cpp
//  tests/entity-content/src
//
//  Created by servers (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "ZoneShapeTests.h"

#include <DependencyManager.h>
#include <EntityItemProperties.h>
#include <EntityTypes.h>
#include <ResourceCache.h>
#include <ResourceRequestObserver.h>
#include <ZoneEntityItem.h>
#include <hfm/ModelFormatRegistry.h>
#include <model-networking/ModelCache.h>

QTEST_GUILESS_MAIN(ZoneShapeTests)

namespace {

const QString SHAPE_ADDRESS { "http://127.0.0.1/zone-shape-test.fbx" };

// what was asked of the caches and what was sent out, as the process's own request observer reports them
struct RequestCount {
    int asked { 0 };
    int sent { 0 };

    RequestCount() {
        _connection = QObject::connect(DependencyManager::get<ResourceRequestObserver>().data(),
            &ResourceRequestObserver::resourceRequestEvent, [this](const QVariantMap& request) {
                ++(request["extra"].toString().endsWith("ResourceRequest::send") ? sent : asked);
            });
    }
    ~RequestCount() { QObject::disconnect(_connection); }

    void print() const { qInfo("requests: %d asked of a cache, %d sent", asked, sent); }

private:
    QMetaObject::Connection _connection;
};

std::shared_ptr<ZoneEntityItem> zoneAt(const glm::vec3& position) {
    EntityItemProperties properties;
    properties.setType(EntityTypes::Zone);
    properties.setPosition(position);
    properties.setDimensions(glm::vec3(2.0f));
    auto entity = EntityTypes::constructEntityItem(EntityTypes::Zone, EntityItemID(QUuid::createUuid()), properties);
    if (entity) {
        entity->setProperties(properties);
    }
    return std::dynamic_pointer_cast<ZoneEntityItem>(entity);
}

}

void ZoneShapeTests::initTestCase() {
    DependencyManager::set<ResourceRequestObserver>();
}

void ZoneShapeTests::cleanupTestCase() {
    DependencyManager::destroy<ResourceRequestObserver>();
}

void ZoneShapeTests::testWithoutAModelCacheAZoneAnswersAsItsBox_data() {
    QTest::addColumn<int>("order");
    QTest::newRow("the type, then the address") << 0;
    QTest::newRow("the address, then the type") << 1;
    QTest::newRow("both in one edit") << 2;
}

void ZoneShapeTests::testWithoutAModelCacheAZoneAnswersAsItsBox() {
    QFETCH(int, order);
    QVERIFY(!DependencyManager::isSet<ModelCache>());
    RequestCount requests;

    auto zone = zoneAt(glm::vec3(10.0f, 0.0f, 0.0f));
    QVERIFY(zone);
    if (order == 0) {
        zone->setShapeType(SHAPE_TYPE_COMPOUND);
        zone->setCompoundShapeURL(SHAPE_ADDRESS);
    } else if (order == 1) {
        zone->setCompoundShapeURL(SHAPE_ADDRESS);
        zone->setShapeType(SHAPE_TYPE_COMPOUND);
    } else {
        EntityItemProperties edit;
        edit.setType(EntityTypes::Zone);
        edit.setShapeType(SHAPE_TYPE_COMPOUND);
        edit.setCompoundShapeURL(SHAPE_ADDRESS);
        zone->setProperties(edit);
    }

    // what the zone was given stays with it, to be saved and sent on
    QCOMPARE((int)zone->getShapeType(), (int)SHAPE_TYPE_COMPOUND);
    QCOMPARE(zone->getCompoundShapeURL(), SHAPE_ADDRESS);
    QVERIFY(zone->contains(glm::vec3(10.0f, 0.0f, 0.0f)));
    QVERIFY(!zone->contains(glm::vec3(20.0f, 0.0f, 0.0f)));
    requests.print();
    QCOMPARE(requests.asked, 0);
    QCOMPARE(requests.sent, 0);
}

void ZoneShapeTests::testWithAModelCacheTheShapeIsAsked() {
    DependencyManager::set<ResourceCacheSharedItems>();
    DependencyManager::set<ModelFormatRegistry>();
    DependencyManager::set<ModelCache>();
    ResourceCache::setRequestLimit(0);   // everything queues, so no request goes out

    {
        RequestCount requests;
        auto zone = zoneAt(glm::vec3(0.0f));
        QVERIFY(zone);
        zone->setShapeType(SHAPE_TYPE_COMPOUND);
        zone->setCompoundShapeURL(SHAPE_ADDRESS);
        QCOMPARE(ResourceCache::getPendingRequestCount(), (uint32_t)1);
        QCOMPARE(ResourceCache::getLoadingRequestCount(), (uint32_t)0);
        requests.print();
        QCOMPARE(requests.asked, 1);
        QCOMPARE(requests.sent, 0);
    }

    DependencyManager::destroy<ModelCache>();
    DependencyManager::destroy<ModelFormatRegistry>();
    DependencyManager::destroy<ResourceCacheSharedItems>();
}
