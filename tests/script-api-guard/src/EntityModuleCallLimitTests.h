//
//  EntityModuleCallLimitTests.h
//  tests/script-api-guard
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_EntityModuleCallLimitTests_h
#define hifi_EntityModuleCallLimitTests_h

#include <QtTest/QtTest>

/// The time limit of a call into a world's WebAssembly entity script, in the entities engine: a call that runs past
/// it ends, the module is stopped with a line in the script log, and the engine goes on. Each row records how long
/// the call took and what the engine said.
class EntityModuleCallLimitTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testACallPastItsLimitEnds();
    void testACallPastItsLimitEndsAfterAHostCall();
    void testAnotherModuleRunsOnAfterwards();
    void testAModuleEndedInItsStartIsNeverEnteredAgain();
    void testAFailureIsAStopOnlyWhenOneWasAsked();
    void testABuiltModuleCalledAsAnEntityScript();
    void testABuiltModuleOfTwoEntitiesNamingOne();
};

#endif // hifi_EntityModuleCallLimitTests_h
