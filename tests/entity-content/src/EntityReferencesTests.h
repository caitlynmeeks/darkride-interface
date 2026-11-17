//
//  EntityReferencesTests.h
//  tests/entity-content/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_EntityReferencesTests_h
#define hifi_EntityReferencesTests_h

#include <QtTest/QtTest>

class EntityReferencesTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testTable();
    void testRemapCopied();
    void testPasteKeepsACarOnItsCopiedTrack();
};

#endif  // hifi_EntityReferencesTests_h
