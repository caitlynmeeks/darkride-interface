//
//  WorldFileReplyTests.h
//  tests/octree/src
//
//  Created by servers on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE or https://opensource.org/licenses/MIT
//

#ifndef hifi_WorldFileReplyTests_h
#define hifi_WorldFileReplyTests_h

#include <QtTest/QtTest>

// The entity server takes its world at start only from the domain server it asked
class WorldFileReplyTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void worldFromTheAskedAddressIsTaken();
    void worldFromAnotherAddressIsIgnored();
    void worldFromTheAskedHostOnAnotherPortIsIgnored();
    void worldBeforeAnyRequestIsIgnored();
};

#endif // hifi_WorldFileReplyTests_h
