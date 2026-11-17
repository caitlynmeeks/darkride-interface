//
//  WorldListOwnersTests.cpp
//  tests/script-api-guard/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Selection's lists by world (WorldListOwners): a world's script sees and touches only the lists it made; the
//  visitor's own scripts and the app (world 0) see and touch every list.
//

#include "WorldListOwnersTests.h"

#include <ScriptCaller.h>
#include <WorldListOwners.h>

QTEST_GUILESS_MAIN(WorldListOwnersTests)

namespace {
const int WORLD = 7;
const int OTHER_WORLD = 8;
}

void WorldListOwnersTests::testAWorldUsesOnlyItsOwnLists() {
    WorldListOwners owners;
    // the app's list (the editor's selection), made by world 0: every list is the app's to use
    QVERIFY(owners.mayUse("editorSelection", 0, false, true));
    // a world may not use a list it didn't make, which is there
    QVERIFY(!owners.mayUse("editorSelection", WORLD, true, false));
    QVERIFY(!owners.mayUse("editorSelection", WORLD, true, true));
    // it makes its own, and keeps it; another world may not use it; the app and the visitor's scripts may
    QVERIFY(owners.mayUse("game", WORLD, false, true));
    QVERIFY(owners.mayUse("game", WORLD, true, false));
    QVERIFY(!owners.mayUse("game", OTHER_WORLD, true, false));
    QVERIFY(!owners.mayUse("game", OTHER_WORLD, true, true));
    QVERIFY(owners.mayUse("game", 0, true, false));
    // asking about a list that isn't there takes nothing: another world can make it afterwards
    QVERIFY(owners.mayUse("later", WORLD, false, false));
    QVERIFY(owners.mayUse("later", OTHER_WORLD, false, true));
    QVERIFY(!owners.mayUse("later", WORLD, true, false));
    // a script whose world isn't known is held as a world too
    QVERIFY(!owners.mayUse("editorSelection", ScriptCaller::ANY_WORLD, true, false));
}

void WorldListOwnersTests::testWhatAWorldSees() {
    WorldListOwners owners;
    QVERIFY(owners.mayUse("game", WORLD, false, true));
    QVERIFY(owners.mayUse("score", WORLD, false, true));
    QVERIFY(owners.mayUse("theirs", OTHER_WORLD, false, true));
    const QStringList all { "editorSelection", "game", "theirs", "score" };
    QCOMPARE(owners.visible(all, WORLD), (QStringList { "game", "score" }));
    QCOMPARE(owners.visible(all, OTHER_WORLD), QStringList { "theirs" });
    QCOMPARE(owners.visible(all, 0), all);
    QCOMPARE(owners.countOwned(all, WORLD), 2);
    QCOMPARE(owners.countOwned({ "game" }, WORLD), 1);
    QCOMPARE(owners.countOwned(all, 0), 0);
}

void WorldListOwnersTests::testLeavingFreesTheNames() {
    WorldListOwners owners;
    QVERIFY(owners.mayUse("game", WORLD, false, true));
    QVERIFY(owners.mayUse("score", WORLD, false, true));
    QVERIFY(owners.mayUse("theirs", OTHER_WORLD, false, true));
    QStringList taken = owners.takeWorld(WORLD);
    taken.sort();
    QCOMPARE(taken, (QStringList { "game", "score" }));
    QVERIFY(owners.takeWorld(WORLD).isEmpty());
    // removed by the app, the names are free again; the other world keeps its own
    QVERIFY(owners.mayUse("game", OTHER_WORLD, false, true));
    QVERIFY(!owners.mayUse("theirs", WORLD, true, false));
}
