//
//  MaterialTexturesTests.h
//  tests/procedural/src
//
//  Created by servers (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#ifndef hifi_MaterialTexturesTests_h
#define hifi_MaterialTexturesTests_h

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

// A model's material asks for its pictures where the process keeps textures, and nowhere else: without a texture cache
// the material is made with no pictures.
class MaterialTexturesTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void testWithoutATextureCacheTheMaterialHasNoPictures();
    void testWithATextureCacheEveryPictureIsAsked();

private:
    QTemporaryDir _folder;
};

#endif // hifi_MaterialTexturesTests_h
