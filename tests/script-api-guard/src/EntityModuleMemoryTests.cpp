//
//  EntityModuleMemoryTests.cpp
//  tests/script-api-guard
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "EntityModuleMemoryTests.h"

#include <memory>

#include <AddressManager.h>
#include <DependencyManager.h>
#include <NodeList.h>
#include <ResourceManager.h>
#include <HostInterface.h>
#include <WasmRuntime.h>
#include <WasmScriptEngine.h>

QTEST_GUILESS_MAIN(EntityModuleMemoryTests)

namespace {

const qint64 PAGE = 64 * 1024;
const qint64 MB = 1024 * 1024;
const int PAGES_PER_MB = 16;

// A script module with `startPages` of memory as it is made, which grows `growAtStart` pages in its start and
// `growAtStop` pages in its stop. grow(n) grows n pages and gives the size before, in pages, or -1 (refused by its
// own limit). growOnNextAlloc(n) makes its next alloc grow n pages; askGlobals() asks the host for the globals, whose
// answer the host places through alloc: a call into the module inside another. growThenAsk(n) grows n pages, then
// asks. say() prints "poke" (a call to the host that reaches the test, inside the module's call). trap fails.
QString moduleText(int startPages = 1, int growAtStart = 0, int growAtStop = 0) {
    return QString(R"((module
      (import "darkride" "globals" (func $globals (result i64)))
      (import "darkride" "log" (func $log (param i32 i32 i32)))
      (memory (export "memory") %1)
      (data (i32.const 16) "poke")
      (global $growOnAlloc (mut i32) (i32.const 0))
      (func (export "alloc") (param i32) (result i32)
        (drop (memory.grow (global.get $growOnAlloc)))
        (global.set $growOnAlloc (i32.const 0))
        i32.const 1024)
      (func (export "free") (param i32 i32))
      (func (export "script_start") (drop (memory.grow (i32.const %2))))
      (func (export "script_stop") (drop (memory.grow (i32.const %3))))
      (func (export "grow") (param i32) (result i32) local.get 0 memory.grow)
      (func (export "growOnNextAlloc") (param i32) local.get 0 global.set $growOnAlloc)
      (func (export "askGlobals") (drop (call $globals)))
      (func (export "growThenAsk") (param i32) (drop (memory.grow (local.get 0))) (drop (call $globals)))
      (func (export "say") (call $log (i32.const 0) (i32.const 16) (i32.const 4)))
      (func (export "trap") (param i32 i32) (result i64) unreachable)))").arg(startPages).arg(growAtStart).arg(growAtStop);
}

// an entities engine in which a test starts entity modules as the engine starts them when their bytes arrive (no
// world, no guest)
class ModulesEngine : public WasmScriptEngine {
public:
    ModulesEngine() : WasmScriptEngine(ENTITY_CLIENT_SCRIPT, NO_SCRIPT, "about:Entities 1") {
        connect(this, &ScriptEngine::errorMessage, this, [this](const QString& message, const QString&) { errors.append(message); });
    }
    using WasmScriptEngine::ENTITY_MODULE_MEMORY_LIMIT;
    using WasmScriptEngine::ENTITY_MODULES_MEMORY_TOTAL;
    using WasmScriptEngine::MAX_ENTITY_MODULES;
    using WasmScriptEngine::entityModulesHeld;
    using WasmScriptEngine::entityModulesMemory;
    using WasmScriptEngine::stopAll;

    ModuleInstancePointer start(const QString& url, int startPages = 1, int growAtStart = 0, int growAtStop = 0) {
        lastError.clear();
        auto module = runtime()->compileText(moduleText(startPages, growAtStart, growAtStop), lastError);
        if (!module) {
            return nullptr;
        }
        return entityModuleInstance(url, module, lastError);
    }
    // a module at this address holding `megabytes` (to the page), or none
    ModuleInstancePointer holding(const QString& name, int megabytes) {
        auto module = start("https://example.invalid/" + name + ".wasm");
        if (module) {
            std::vector<WasmValue> results;
            QString error;
            if (!module->instance->call("grow", { int32_t(megabytes * 16 - 1) }, results, error)) {
                lastError = error;
                return nullptr;
            }
        }
        return module;
    }
    QString lastError;
    QStringList errors;     // the script log's error lines
};

int32_t grow(const WasmScriptEngine::ModuleInstancePointer& module, int pages, bool* called = nullptr) {
    std::vector<WasmValue> results;
    QString error;
    const bool ok = module->instance->call("grow", { int32_t(pages) }, results, error);
    if (called) {
        *called = ok;
    }
    return ok && !results.empty() ? std::get<int32_t>(results[0]) : -2;
}

} // namespace

void EntityModuleMemoryTests::initTestCase() {
    DependencyManager::set<ResourceManager>(false);
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
}

void EntityModuleMemoryTests::testUnderTheTotalNothingChanges() {
    ModulesEngine engine;
    QCOMPARE(qint64(engine.ENTITY_MODULE_MEMORY_LIMIT), 64 * MB);
    QCOMPARE(qint64(engine.ENTITY_MODULES_MEMORY_TOTAL), 256 * MB);
    auto first = engine.start("https://example.invalid/a.wasm");
    QVERIFY2(first, qPrintable(engine.lastError));
    auto second = engine.start("https://example.invalid/b.wasm", 2, 3);
    QVERIFY2(second, qPrintable(engine.lastError));
    QCOMPARE(engine.entityModulesHeld(), 2);
    QCOMPARE(engine.entityModulesMemory(), 1 * PAGE + 5 * PAGE);    // as made, and what the start grew
    // the same address is the same instance
    QCOMPARE(engine.start("https://example.invalid/a.wasm"), first);
    QCOMPARE(engine.entityModulesHeld(), 2);
    // growth under the total: counted, nothing stopped
    QCOMPARE(grow(first, 50 * PAGES_PER_MB), 1);
    QCOMPARE(engine.entityModulesMemory(), 50 * MB + 1 * PAGE + 5 * PAGE);
    // a module's own limit is its own matter: the growth is refused inside it, nobody is stopped
    QCOMPARE(grow(first, 20 * PAGES_PER_MB), -1);
    QCoreApplication::processEvents();
    QVERIFY(first->running);
    QVERIFY(second->running);
    QVERIFY(!first->retired);
    QCOMPARE(engine.entityModulesHeld(), 2);
    QVERIFY2(engine.errors.isEmpty(), qPrintable(engine.errors.join("; ")));
    // four modules at their own limit are the total exactly: still under the rule
    ModulesEngine full;
    std::vector<WasmScriptEngine::ModuleInstancePointer> modules;
    for (int i = 0; i < 4; ++i) {
        modules.push_back(full.holding(QString("full-%1").arg(i), 64));
        QVERIFY2(modules.back(), qPrintable(full.lastError));
    }
    QCOMPARE(full.entityModulesMemory(), qint64(full.ENTITY_MODULES_MEMORY_TOTAL));
    QCoreApplication::processEvents();
    for (const auto& module : modules) {
        QVERIFY(module->running);
    }
    QVERIFY(full.errors.isEmpty());
}

void EntityModuleMemoryTests::testTheModuleHoldingTheMostIsStoppedAndReleased() {
    // past the total, the module that holds the most goes, not the one that needed the last page
    ModulesEngine engine;
    auto hog = engine.holding("hog", 60);
    auto midA = engine.holding("mid-a", 50);
    auto midB = engine.holding("mid-b", 50);
    auto midC = engine.holding("mid-c", 50);
    auto small = engine.start("https://example.invalid/small.wasm");
    QVERIFY(hog && midA && midB && midC && small);
    QVERIFY(grow(small, 40 * PAGES_PER_MB) > 0);    // 250 MB and a page together: under
    QVERIFY(engine.errors.isEmpty());

    std::weak_ptr<WasmScriptEngine::ModuleInstance> hogGone = hog;
    QVERIFY(grow(small, 10 * PAGES_PER_MB) > 0);    // 260 MB: past
    QVERIFY(small->running);
    QVERIFY(!small->retired);
    QVERIFY(!hog->running);
    QVERIFY(hog->retired);
    QVERIFY(hog->overMemoryTotal);
    // one module is stopped for one overshoot, no more
    QVERIFY(midA->running && midB->running && midC->running);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/hog.wasm is stopped: "), qPrintable(engine.errors[0]));
    QVERIFY2(engine.errors[0].contains("holds the most"), qPrintable(engine.errors[0]));
    QVERIFY2(engine.errors[0].contains("enter the world again"), qPrintable(engine.errors[0]));
    // it takes no more calls
    bool called = true;
    grow(hog, 1, &called);
    QVERIFY(!called);
    // no call of its is running: out of the sum at once, deleted from the event loop
    QCOMPARE(engine.entityModulesMemory(), 200 * MB + 1 * PAGE);
    QCOMPARE(engine.entityModulesHeld(), 5);
    hog.reset();
    QVERIFY(!hogGone.expired());
    QTRY_VERIFY_WITH_TIMEOUT(hogGone.expired(), 2000);
    QCOMPARE(engine.entityModulesHeld(), 4);
    QCOMPARE(engine.entityModulesMemory(), 200 * MB + 1 * PAGE);

    // the others ran on and still do, in the room that came back
    QVERIFY(grow(small, 10 * PAGES_PER_MB) > 0);
    QVERIFY(grow(midA, 10 * PAGES_PER_MB) > 0);
    QVERIFY(small->running && midA->running);
    QCOMPARE(engine.errors.size(), 1);

    // not started again by this engine, with the reason, though there is room now
    QVERIFY(!engine.start("https://example.invalid/hog.wasm"));
    QVERIFY2(engine.lastError.contains("not started again"), qPrintable(engine.lastError));
    QCOMPARE(engine.entityModulesHeld(), 4);
}

void EntityModuleMemoryTests::testAmongEqualsTheOneThatGrewIsStopped() {
    ModulesEngine engine;
    std::vector<WasmScriptEngine::ModuleInstancePointer> modules;
    for (int i = 0; i < 4; ++i) {
        modules.push_back(engine.holding(QString("equal-%1").arg(i), 60));
        QVERIFY2(modules.back(), qPrintable(engine.lastError));
    }
    auto last = engine.holding("equal-last", 60);   // 300 MB together as its growth returns
    QVERIFY(last);
    QVERIFY(last->retired);
    for (const auto& module : modules) {
        QVERIFY(module->running);
    }
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/equal-last.wasm is stopped: "), qPrintable(engine.errors[0]));
}

void EntityModuleMemoryTests::testGrowthInACallInsideAnotherIsSeen() {
    // growth made in a call into the module while another of its calls runs (the host placing an answer through the
    // module's alloc, inside the module's own call to the host) is seen. That the look comes when the inner call
    // returns, not only at the outer one's end: WasmRuntimeTests::testCheckpointHandler
    ModulesEngine engine;
    auto hog = engine.holding("hog", 62);
    auto fillA = engine.holding("fill-a", 60);
    auto fillB = engine.holding("fill-b", 60);
    auto fillC = engine.holding("fill-c", 60);
    auto nested = engine.start("https://example.invalid/nested.wasm");
    QVERIFY(hog && fillA && fillB && fillC && nested);
    std::vector<WasmValue> results;
    QString error;
    // control: the same nested call with no growth changes nothing
    QVERIFY2(nested->instance->call("askGlobals", {}, results, error), qPrintable(error));
    QVERIFY(engine.errors.isEmpty());
    QVERIFY2(nested->instance->call("growOnNextAlloc", { int32_t(30 * PAGES_PER_MB) }, results, error), qPrintable(error));
    QVERIFY(hog->running);
    QVERIFY2(nested->instance->call("askGlobals", {}, results, error), qPrintable(error));
    QCOMPARE(qint64(nested->heldMemory), 30 * MB + 1 * PAGE);
    QVERIFY(hog->retired);
    QVERIFY(nested->running);
    QVERIFY(fillA->running && fillB->running && fillC->running);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/hog.wasm is stopped: "), qPrintable(engine.errors[0]));
}

void EntityModuleMemoryTests::testGrowthIsSeenWhenTheModuleCallsTheHost() {
    // what a module grew is seen as it calls into the host, before the host does anything for it (through the host
    // is the only way it gets another script to run). When it is itself the one holding the most, it is stopped
    // there and its call ends
    ModulesEngine engine;
    auto fillA = engine.holding("fill-a", 60);
    auto fillB = engine.holding("fill-b", 60);
    auto fillC = engine.holding("fill-c", 60);
    auto asking = engine.holding("asking", 50);
    QVERIFY(fillA && fillB && fillC && asking);
    std::vector<WasmValue> results;
    QString error;
    // control: under the total the call goes through
    QVERIFY2(asking->instance->call("growThenAsk", { int32_t(2 * PAGES_PER_MB) }, results, error), qPrintable(error));
    QVERIFY(asking->running);
    // with a fourth filler, 246 MB together; the asker's next 12 MB make it 64 MB, the most, and 258 MB together
    auto fillD = engine.holding("fill-d", 14);
    QVERIFY(fillD);
    QVERIFY(engine.errors.isEmpty());
    QVERIFY(!asking->instance->call("growThenAsk", { int32_t(12 * PAGES_PER_MB) }, results, error));
    QVERIFY2(error.contains("the script was stopped"), qPrintable(error));
    QVERIFY(asking->retired);
    QVERIFY(fillA->running && fillB->running && fillC->running && fillD->running);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/asking.wasm is stopped: "), qPrintable(engine.errors[0]));
}

void EntityModuleMemoryTests::testOneModuleIsStoppedWhileItsOwnCallRuns() {
    // the module holding the most is inside a call of its own (it called the host) when another script, run by the
    // host meanwhile, grows past the total: it is stopped, and what it held counts as gone at once, so nobody else is
    // stopped for memory that is already on its way out
    ModulesEngine engine;
    auto hog = engine.holding("hog", 62);
    auto fillA = engine.holding("fill-a", 60);
    auto fillB = engine.holding("fill-b", 60);
    auto fillC = engine.holding("fill-c", 60);
    auto small = engine.start("https://example.invalid/small.wasm");
    QVERIFY(hog && fillA && fillB && fillC && small);
    int pokes = 0;
    bool hogInCall = false;
    int32_t grown = -2;
    connect(&engine, &ScriptEngine::printedMessage, &engine, [&](const QString& message, const QString&) {
        if (message != "poke") {
            return;
        }
        ++pokes;
        hogInCall = hog->instance->isInCall();
        grown = grow(small, 20 * PAGES_PER_MB);     // 262 MB and a page together: past
    });
    std::vector<WasmValue> results;
    QString error;
    // control: the same call from the small one (nobody else in a call) stops the hog alone, in another engine
    {
        ModulesEngine control;
        auto controlHog = control.holding("hog", 62);
        auto controlA = control.holding("fill-a", 60);
        auto controlB = control.holding("fill-b", 60);
        auto controlC = control.holding("fill-c", 60);
        auto controlSmall = control.start("https://example.invalid/small.wasm");
        QVERIFY(controlHog && controlA && controlB && controlC && controlSmall);
        QVERIFY(grow(controlSmall, 20 * PAGES_PER_MB) > 0);
        QVERIFY(controlHog->retired);
        QVERIFY(controlA->running && controlB->running && controlC->running && controlSmall->running);
        QCOMPARE(control.errors.size(), 1);
    }
    hog->instance->call("say", {}, results, error);    // however the stopped module's own call ends
    QCOMPARE(pokes, 1);
    QVERIFY(hogInCall);
    QCOMPARE(grown, 1);
    QVERIFY(hog->retired);
    QVERIFY(!hog->running);
    QVERIFY(small->running && !small->retired);
    QVERIFY(fillA->running && fillB->running && fillC->running);
    QVERIFY(!fillA->retired && !fillB->retired && !fillC->retired);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/hog.wasm is stopped: "), qPrintable(engine.errors[0]));
    // its call over, it is released; the others hold what they held
    std::weak_ptr<WasmScriptEngine::ModuleInstance> hogGone = hog;
    hog.reset();
    QTRY_VERIFY_WITH_TIMEOUT(hogGone.expired(), 2000);
    QCOMPARE(engine.entityModulesHeld(), 4);
    QCOMPARE(engine.entityModulesMemory(), 200 * MB + 1 * PAGE);
}

void EntityModuleMemoryTests::testAModuleThatStartsPastTheTotalDoesNotStart() {
    ModulesEngine engine;
    std::vector<WasmScriptEngine::ModuleInstancePointer> fillers;
    for (int i = 0; i < 4; ++i) {
        fillers.push_back(engine.holding(QString("fill-%1").arg(i), 50));
        QVERIFY2(fillers.back(), qPrintable(engine.lastError));
    }
    // the one holding the most as it is made (its declared memory), or after its start, is the one that goes
    QVERIFY(!engine.start("https://example.invalid/born-big.wasm", 60 * PAGES_PER_MB));
    QVERIFY2(engine.lastError.contains("is not started: "), qPrintable(engine.lastError));
    QVERIFY(!engine.start("https://example.invalid/starts-big.wasm", 1, 60 * PAGES_PER_MB));
    QVERIFY2(engine.lastError.contains("is not started: "), qPrintable(engine.lastError));
    // gone at once (nothing of theirs was handed over), the fillers untouched
    QCOMPARE(engine.entityModulesHeld(), 4);
    QCOMPARE(engine.entityModulesMemory(), 200 * MB);
    for (const auto& filler : fillers) {
        QVERIFY(filler->running);
    }
    QVERIFY(engine.errors.isEmpty());
    // and not compiled and started again at each ask
    QVERIFY(!engine.start("https://example.invalid/starts-big.wasm", 1, 0));
    QVERIFY2(engine.lastError.contains("not started again"), qPrintable(engine.lastError));
    // control: a small one starts beside the fillers
    QVERIFY2(engine.start("https://example.invalid/small.wasm"), qPrintable(engine.lastError));
}

void EntityModuleMemoryTests::testNoNewModuleAtTheTotal() {
    ModulesEngine engine;
    std::vector<WasmScriptEngine::ModuleInstancePointer> fillers;
    for (int i = 0; i < 4; ++i) {
        fillers.push_back(engine.holding(QString("fill-%1").arg(i), 64));   // at the total, not past it: they run on
        QVERIFY2(fillers.back(), qPrintable(engine.lastError));
        QVERIFY(fillers.back()->running);
    }
    QVERIFY(!engine.start("https://example.invalid/late.wasm"));
    QVERIFY2(engine.lastError.startsWith("https://example.invalid/late.wasm is not started: "), qPrintable(engine.lastError));
    QVERIFY2(engine.lastError.contains("enter the world again"), qPrintable(engine.lastError));
    QCOMPARE(engine.entityModulesHeld(), 4);
    // refused for want of room, not for anything it did: with room it starts (another engine, as after the world is
    // entered again)
    ModulesEngine roomy;
    QVERIFY2(roomy.start("https://example.invalid/late.wasm"), qPrintable(roomy.lastError));
}

void EntityModuleMemoryTests::testTheNumberOfModules() {
    ModulesEngine engine;
    std::vector<WasmScriptEngine::ModuleInstancePointer> modules;
    for (int i = 0; i < engine.MAX_ENTITY_MODULES; ++i) {
        modules.push_back(engine.start(QString("https://example.invalid/%1.wasm").arg(i)));
        QVERIFY2(modules.back(), qPrintable(engine.lastError));
    }
    QCOMPARE(engine.entityModulesHeld(), int(engine.MAX_ENTITY_MODULES));
    QVERIFY(!engine.start("https://example.invalid/one-more.wasm"));
    QVERIFY2(engine.lastError.contains("as many different WebAssembly scripts as one world may"), qPrintable(engine.lastError));
    QCOMPARE(engine.entityModulesHeld(), int(engine.MAX_ENTITY_MODULES));
    // one already running is still found
    QCOMPARE(engine.start("https://example.invalid/0.wasm"), modules[0]);
}

void EntityModuleMemoryTests::testAFailedModuleIsReleased() {
    // a module stopped by a failure of its own is released too (what it held counted until then), and may be started
    // again (it was not stopped for memory)
    ModulesEngine engine;
    auto steady = engine.start("https://example.invalid/steady.wasm");
    auto failing = engine.holding("failing", 10);
    QVERIFY(steady && failing);
    std::weak_ptr<WasmScriptEngine::ModuleInstance> failingGone = failing;
    QString error;
    QVariant result;
    QVERIFY(!failing->host->callWithPayload("trap", QVariantMap(), result, error));
    QVERIFY(!failing->running);
    QVERIFY(failing->retired);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].contains("failing.wasm failed in trap"), qPrintable(engine.errors[0]));
    failing.reset();
    QTRY_VERIFY_WITH_TIMEOUT(failingGone.expired(), 2000);
    QCOMPARE(engine.entityModulesHeld(), 1);
    QCOMPARE(engine.entityModulesMemory(), 1 * PAGE);
    QVERIFY(steady->running);
    QVERIFY2(engine.start("https://example.invalid/failing.wasm"), qPrintable(engine.lastError));
}

void EntityModuleMemoryTests::testNothingIsStoppedForMemoryWhileTheEngineStops() {
    // a module that grows past the total in its own stop, while the engine stops every module: the stops go to
    // their end, nothing is taken off the list being walked, and everything is let go
    ModulesEngine engine;
    std::vector<WasmScriptEngine::ModuleInstancePointer> modules;
    for (int i = 0; i < 4; ++i) {
        // each holds 50 MB and takes 10 more in its stop; with the fifth, the stops take them past the total
        modules.push_back(engine.start(QString("https://example.invalid/stop-%1.wasm").arg(i), 50 * PAGES_PER_MB, 0, 10 * PAGES_PER_MB));
        QVERIFY2(modules.back(), qPrintable(engine.lastError));
    }
    modules.push_back(engine.start("https://example.invalid/stop-last.wasm", 40 * PAGES_PER_MB, 0, 20 * PAGES_PER_MB));
    QVERIFY2(modules.back(), qPrintable(engine.lastError));
    QCOMPARE(engine.entityModulesMemory(), 240 * MB);
    engine.stop();
    engine.stopAll();
    for (const auto& module : modules) {
        QVERIFY(!module->running);
        QVERIFY(!module->retired);
    }
    QCOMPARE(engine.entityModulesHeld(), 0);
    QVERIFY2(engine.errors.isEmpty(), qPrintable(engine.errors.join("; ")));
}
