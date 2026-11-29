//
//  TextureKeysTests.h
//  tests/material-networking/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_TextureKeysTests_h
#define hifi_TextureKeysTests_h

#include <QtCore/QObject>

class TextureKeysTests : public QObject {
    Q_OBJECT
private slots:
    void testTheKeyHasTheTablesForm();
    void testTheKeyIsTheSameForTheSameFile();
    void testTheKeyIsOfItsAddressAndItsCarriedName();
    void testTheKeyIsNeverTheCarriedNameItself();
    void testThePartsAreKeptApart();
    void testAWorldFilesKeyIsOfItsConnection();
    void testEveryPathOfTheCacheAsksTheOneFunction();
    void testTheCacheVersionMoved();
    void testTheFallbackTexturesAreMadeWithTheCache();
};

#endif  // hifi_TextureKeysTests_h
