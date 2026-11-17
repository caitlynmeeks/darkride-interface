//
//  WorldListOwnersTests.h
//  tests/script-api-guard/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_WorldListOwnersTests_h
#define hifi_WorldListOwnersTests_h

#include <QtTest/QtTest>

class WorldListOwnersTests : public QObject {
    Q_OBJECT
private slots:
    void testAWorldUsesOnlyItsOwnLists();
    void testWhatAWorldSees();
    void testLeavingFreesTheNames();
};

#endif  // hifi_WorldListOwnersTests_h
