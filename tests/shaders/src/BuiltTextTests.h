//
//  BuiltTextTests.h
//  tests/shaders/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_BuiltTextTests_h
#define hifi_BuiltTextTests_h

#include <QtTest/QtTest>

// The shader material texts compiled when the app is built (shader::builtTexts(), made by the shader build from the
// Lightling's two files): the table holds exactly the two texts, with the digests written here as literals; each
// digest is the digest of the repo's file as it is now; each entry's three shaders were built, carry SPIR-V, and
// hold the file's bytes and the version line in place of the template's markers; the template itself still holds
// its markers. Each text is plain ASCII, so every build reads the same characters from it. No window, no graphics
// context.
class BuiltTextTests : public QObject {
    Q_OBJECT

private slots:
    void theTableIsTheTwoTexts();
    void eachDigestIsItsFile();
    void eachTextIsPlainAscii();
    void eachShaderHoldsTheText();
    void theTemplateKeepsItsMarkers();
};

#endif // hifi_BuiltTextTests_h
