//
//  WorldListNamesTests.h
//  tests/script-api-guard/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_WorldListNamesTests_h
#define hifi_WorldListNamesTests_h

#include <QtTest/QtTest>

class WorldListNamesTests : public QObject {
    Q_OBJECT
private slots:
    void testEachWorldHasItsOwnNames();
    void testAWorldsNameStaysInItsWorld();
};

#endif  // hifi_WorldListNamesTests_h
