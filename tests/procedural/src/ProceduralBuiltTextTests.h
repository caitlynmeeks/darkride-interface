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
// text put in, as every text does on graphics that build text. Each program that gets a built fragment is counted
// (procedural::builtProgramsMade()). The built program is handed a channel's picture only when that channel is loaded,
// in its own slot, and never more than MAX_PROCEDURAL_TEXTURE_CHANNELS of them: a channel that is not set, still
// loading or failed is given nothing (the graphics backend puts its own stand-in where the program reads one).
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
    void aBuiltPickIsCounted();
    void onlyLoadedChannelsAreBound();
    void anOwnTextIsMadeAheadWhenAsked();
    void theAppsOwnShaderFileIsNotCounted();
    void oneLiveWaitWhateverIsAwaited();
    void eachMaterialLineKeepsItsOwnWait();
    void changeCountMovesOnlyWithTheShadersIdentity();
    void cleanupTestCase();
};

#endif // hifi_ProceduralBuiltTextTests_h
