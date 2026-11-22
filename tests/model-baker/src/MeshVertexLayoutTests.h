//
//  MeshVertexLayoutTests.h
//  tests/model-baker/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#ifndef hifi_MeshVertexLayoutTests_h
#define hifi_MeshVertexLayoutTests_h

#include <QtTest/QtTest>

class MeshVertexLayoutTests : public QObject {
    Q_OBJECT
private slots:
    void testThePlainStaticFormatIsWhatABuiltMeshHas();
    void testThePlainStaticFormatByItsValues();
    void testAMeshWithColoursOrASecondSetHasAnotherFormat();
};

#endif // hifi_MeshVertexLayoutTests_h
