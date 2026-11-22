//
//  ProceduralTemplateTests.h
//  tests/procedural/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ProceduralTemplateTests_h
#define hifi_ProceduralTemplateTests_h

#include <QtTest/QtTest>

// A Procedural keeps the ids of the built-in shader templates (six for a material, two for a sky) and reads them from
// the app's one table of shader sources (shader::Source::get) only where it builds a program, into copies of that
// program's own. These check that building programs with a builder's text leaves every source in the table as it was
// at the start, that a text reaches only the program it was given to, that the right template is picked for each
// program key, and that an id left unset reads one empty source without adding to the table.
class ProceduralTemplateTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void unsetIdReadsTheOneEmptySource();
    void eachKeyTakesItsTemplate();
    void unsetVariantsFallBackToTheOpaqueTemplate();
    void builderTextStaysInItsOwnProgram();
    void uniformNamesDoNotLinger();
    void tableUnchangedAtTheEnd();

private:
    QByteArray _tableAtStart;
};

#endif // hifi_ProceduralTemplateTests_h
