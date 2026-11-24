//
//  ZoneShapeTests.h
//  tests/entity-content/src
//
//  Created by servers (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#ifndef hifi_ZoneShapeTests_h
#define hifi_ZoneShapeTests_h

#include <QtTest/QtTest>

// A zone's shape address is loaded where the process keeps models, and nowhere else: without a model cache the zone
// keeps its address and answers as its box.
class ZoneShapeTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void testWithoutAModelCacheAZoneAnswersAsItsBox_data();
    void testWithoutAModelCacheAZoneAnswersAsItsBox();
    void testWithAModelCacheTheShapeIsAsked();
};

#endif // hifi_ZoneShapeTests_h
