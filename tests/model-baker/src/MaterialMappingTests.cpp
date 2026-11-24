//
//  MaterialMappingTests.cpp
//  tests/model-baker/src
//
//  Created by servers (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "MaterialMappingTests.h"

#include <DependencyManager.h>
#include <ResourceCache.h>
#include <ResourceRequestObserver.h>
#include <model-baker/ParseMaterialMappingTask.h>

QTEST_GUILESS_MAIN(MaterialMappingTests)

namespace {

const QByteArray AN_ADDRESS { "{ \"mat::body\": \"body.json\" }" };
const QByteArray A_MATERIAL { "{ \"mat::body\": { \"materials\": { \"albedo\": [1, 0, 0], \"albedoMap\": \"a.png\" } } }" };
const QByteArray A_LIST { "[ { \"mat::body\": \"body.json\" }, { \"mat::eyes\": \"eyes.json\" } ]" };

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

MaterialMapping mappingOf(const QByteArray& materialMap) {
    hifi::VariantMultiHash mapping;
    mapping.insert("materialMap", materialMap);
    ParseMaterialMappingTask::Input input;
    input.edit0() = mapping;
    input.edit1() = hifi::URL("http://127.0.0.1/avatar/model.fst");
    ParseMaterialMappingTask::Output output;
    ParseMaterialMappingTask().run(baker::BakeContextPointer(), input, output);
    return output;
}

}

void MaterialMappingTests::initTestCase() {
    DependencyManager::set<ResourceRequestObserver>();
}

void MaterialMappingTests::cleanupTestCase() {
    DependencyManager::destroy<ResourceRequestObserver>();
}

void MaterialMappingTests::testWithoutAMaterialCacheTheMappingIsEmpty_data() {
    QTest::addColumn<QByteArray>("materialMap");
    QTest::newRow("an address") << AN_ADDRESS;
    QTest::newRow("a material") << A_MATERIAL;
    QTest::newRow("a list") << A_LIST;
}

void MaterialMappingTests::testWithoutAMaterialCacheTheMappingIsEmpty() {
    QFETCH(QByteArray, materialMap);
    QVERIFY(!DependencyManager::isSet<MaterialCache>());
    RequestCount requests;
    QCOMPARE(mappingOf(materialMap).size(), (size_t)0);
    requests.print();
    QCOMPARE(requests.asked, 0);
    QCOMPARE(requests.sent, 0);
}

void MaterialMappingTests::testWithAMaterialCacheEveryEntryIsKept() {
    DependencyManager::set<ResourceCacheSharedItems>();
    DependencyManager::set<MaterialCache>();
    ResourceCache::setRequestLimit(0);   // everything queues, so no request goes out

    {
        RequestCount requests;
        const MaterialMapping one = mappingOf(AN_ADDRESS);
        QCOMPARE(one.size(), (size_t)1);
        QCOMPARE(one[0].first, std::string("mat::body"));
        QVERIFY(one[0].second);
        QCOMPARE(one[0].second->getURL(), QUrl("http://127.0.0.1/avatar/body.json"));

        const MaterialMapping material = mappingOf(A_MATERIAL);
        QCOMPARE(material.size(), (size_t)1);
        QVERIFY(material[0].second);
        QCOMPARE(material[0].second->parsedMaterials.networkMaterials.size(), (size_t)1);

        QCOMPARE(mappingOf(A_LIST).size(), (size_t)2);
        QCOMPARE(ResourceCache::getLoadingRequestCount(), (uint32_t)0);
        requests.print();
        QCOMPARE(requests.asked, 3);   // one address, then a list of two
        QCOMPARE(requests.sent, 0);
    }

    DependencyManager::destroy<MaterialCache>();
    DependencyManager::destroy<ResourceCacheSharedItems>();
}
