//
//  ProceduralBuiltTextTests.h
//  tests/procedural/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ProceduralBuiltTextTests_h
#define hifi_ProceduralBuiltTextTests_h

#include <QtTest/QtTest>

// A shader material whose fragment text is, byte for byte, one the app's shaders were built with
// (shader::builtTexts(): the Lightling's two) draws the app's own build of it on graphics that can't build text
// (gpu::backendChoice().buildsTextShaders false): the program's fragment shader is the built one for its key and
// carries no replacement. Any other text, version or a material with uniforms of its own takes the template with its
// text put in, as every text does on graphics that build text.
class ProceduralBuiltTextTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void theTwoTextsAreFound();
    void otherTextsAreNotFound();
    void builtProgramWhereTextCantBeBuilt();
    void templateProgramOtherwise();
    void stateOfALocalText();
    void stateOfAFetchedText();
    void addressChangedWhileFetching();
    void aLongTextIsNotEncoded();
    void cleanupTestCase();
};

#endif // hifi_ProceduralBuiltTextTests_h
