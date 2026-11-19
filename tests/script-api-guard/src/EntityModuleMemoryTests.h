//
//  EntityModuleMemoryTests.h
//  tests/script-api-guard
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_EntityModuleMemoryTests_h
#define hifi_EntityModuleMemoryTests_h

#include <QtTest/QtTest>

/// The memory a world's WebAssembly entity scripts may hold together (WasmScriptEngine::entityModulesMemory): under
/// the total nothing changes; past it the module holding the most is stopped and released and the others run on; a
/// new module is not started while the total, or the number of modules, is reached.
class EntityModuleMemoryTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testUnderTheTotalNothingChanges();
    void testTheModuleHoldingTheMostIsStoppedAndReleased();
    void testAmongEqualsTheOneThatGrewIsStopped();
    void testGrowthInACallInsideAnotherIsSeen();
    void testGrowthIsSeenWhenTheModuleCallsTheHost();
    void testOneModuleIsStoppedWhileItsOwnCallRuns();
    void testAModuleThatStartsPastTheTotalDoesNotStart();
    void testNoNewModuleAtTheTotal();
    void testTheNumberOfModules();
    void testAFailedModuleIsReleased();
    void testNothingIsStoppedForMemoryWhileTheEngineStops();
};

#endif // hifi_EntityModuleMemoryTests_h
