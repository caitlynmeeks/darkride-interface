//
//  WorldListNamesTests.cpp
//  tests/script-api-guard/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Selection's list names by world (WorldListNames): each world's scripts name their lists in a namespace of their
//  own, so no world reaches the app's, the visitor's or another world's list, whoever names it first.
//

#include "WorldListNamesTests.h"

#include <ScriptCaller.h>
#include <WorldListNames.h>

QTEST_GUILESS_MAIN(WorldListNamesTests)

void WorldListNamesTests::testEachWorldHasItsOwnNames() {
    // the app's and the visitor's names are kept as they are
    QCOMPARE(WorldListNames::key(0, "editorSelection"), QString("editorSelection"));
    QString name;
    QCOMPARE(WorldListNames::world("editorSelection", &name), 0);
    QCOMPARE(name, QString("editorSelection"));
    // a world's "editorSelection" is its own, whenever it was made, and not another world's
    const QString seven = WorldListNames::key(7, "editorSelection");
    const QString eight = WorldListNames::key(8, "editorSelection");
    QVERIFY(seven != "editorSelection" && seven != eight);
    QCOMPARE(WorldListNames::world(seven, &name), 7);
    QCOMPARE(name, QString("editorSelection"));
    QCOMPARE(WorldListNames::world(eight), 8);
    // a script whose world isn't known gets no list
    QVERIFY(WorldListNames::key(ScriptCaller::ANY_WORLD, "game").isNull());
    // an empty name is a name too
    QCOMPARE(WorldListNames::world(WorldListNames::key(7, ""), &name), 7);
    QCOMPARE(name, QString());
}

void WorldListNamesTests::testAWorldsNameStaysInItsWorld() {
    // a world that writes another world's kept name, or the app's form of it, stays in its own namespace
    const QString eights = WorldListNames::key(8, "game");
    QString name;
    QCOMPARE(WorldListNames::world(WorldListNames::key(7, eights), &name), 7);
    QCOMPARE(name, eights);
    // a name that only looks like a kept one is the app's
    const QChar mark(0x1);
    for (const QString& lookalike : { QString(mark) + "x" + mark + "game", QString(mark) + mark + "game",
                                      QString(mark) + "-3" + mark + "game", QString(mark) + "game" }) {
        QCOMPARE(WorldListNames::world(lookalike, &name), 0);
        QCOMPARE(name, lookalike);
    }
}
