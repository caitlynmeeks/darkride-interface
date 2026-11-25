//
//  MaterialMappingTests.h
//  tests/model-baker/src
//
//  Created by servers (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#ifndef hifi_MaterialMappingTests_h
#define hifi_MaterialMappingTests_h

#include <QtTest/QtTest>

// A model file's material map becomes materials where the process keeps materials, and nowhere else: without a
// material cache the mapping is empty.
class MaterialMappingTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void testWithoutAMaterialCacheTheMappingIsEmpty_data();
    void testWithoutAMaterialCacheTheMappingIsEmpty();
    void testWithAMaterialCacheEveryEntryIsKept();
};

#endif // hifi_MaterialMappingTests_h
