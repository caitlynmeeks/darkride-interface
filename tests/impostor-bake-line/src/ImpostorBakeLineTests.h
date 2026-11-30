//
//  ImpostorBakeLineTests.h
//  tests/impostor-bake-line/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ImpostorBakeLineTests_h
#define hifi_ImpostorBakeLineTests_h

#include <QtCore/QObject>

class ImpostorBakeLineTests : public QObject {
    Q_OBJECT
private slots:
    void testBackendRefusal();
    void testQuotedName();
    void testOneBake();
    void testCountAllBaked();
    void testCountFailuresAreCounted();
    void testCountUploadsOnly();
    void testCountMixedStaysThreeSentences();
};

#endif // hifi_ImpostorBakeLineTests_h
