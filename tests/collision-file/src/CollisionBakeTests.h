//
//  CollisionBakeTests.h
//  tests/collision-file/src
//
//  A model's collision mesh (model-networking/CollisionBake.h). Run with
//      --bake <model file> <folder>
//  it is the bench's tool instead: it writes that model's collision file into the folder and prints its name.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CollisionBakeTests_h
#define hifi_CollisionBakeTests_h

#include <QtTest/QtTest>

class CollisionBakeTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void aBoxBakesToTheUnitBox();
    void theUnitSpaceDoesNotDependOnTheModelsSizeOrPlace();
    void aModelWithNoTrianglesGivesNone();
    void sourceExtentsAreTheCornersTheBakeWrites();
    void aSmoothModelOverTheCountIsSimplifiedInsideTheLimit();
    void aRoughModelOverTheCountIsRefusedNotFlattened();
    void aModelUnderTheCountIsNeverSimplified();
    void theShareForASizeIsTwoCentimetresAndNeverOverTheLimit();
    void aModelOfTooManyTrianglesToTryIsRefused();
    void aCollisionModelSitsWhereItWasMadeInTheVisibleModelsBox();
    void aCollisionModelsSimplifyShareIsOfTheVisibleModel();
};

#endif // hifi_CollisionBakeTests_h
