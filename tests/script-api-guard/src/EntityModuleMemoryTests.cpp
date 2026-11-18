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

// A script module with `startPages` of memory as it is made, which grows `growAtStart` pages in its start. grow(n)
// grows n pages and gives the size before, in pages, or -1 (refused by its own limit). growOnNextAlloc(n) makes its
// next alloc grow n pages; askGlobals() asks the host for the globals, whose answer the host places through alloc: a
// call into the module inside another. growThenAsk(n) grows n pages, then asks. trap fails.
QString moduleText(int startPages = 1, int growAtStart = 0) {
    return QString(R"((module
      (import "darkride" "globals" (func $globals (result i64)))
      (memory (export "memory") %1)
      (global $growOnAlloc (mut i32) (i32.const 0))
      (func (export "alloc") (param i32) (result i32)
        (drop (memory.grow (global.get $growOnAlloc)))
        (global.set $growOnAlloc (i32.const 0))
        i32.const 1024)
      (func (export "free") (param i32 i32))
      (func (export "script_start") (drop (memory.grow (i32.const %2))))
      (func (export "script_stop"))
      (func (export "grow") (param i32) (result i32) local.get 0 memory.grow)
      (func (export "growOnNextAlloc") (param i32) local.get 0 global.set $growOnAlloc)
      (func (export "askGlobals") (drop (call $globals)))
      (func (export "growThenAsk") (param i32) (drop (memory.grow (local.get 0))) (drop (call $globals)))
      (func (export "trap") (param i32 i32) (result i64) unreachable)))").arg(startPages).arg(growAtStart);
}

// an entities engine in which a test starts entity modules as the engine starts them when their bytes arrive (no
// world, no guest)
class ModulesEngine : public WasmScriptEngine {
public:
    ModulesEngine() : WasmScriptEngine(ENTITY_CLIENT_SCRIPT, NO_SCRIPT, "about:Entities 1") {
        connect(this, &ScriptEngine::errorMessage, this, [this](const QString& message, const QString&) { errors.append(message); });
    }
    using WasmScriptEngine::ENTITY_MODULES_MEMORY_TOTAL;
    using WasmScriptEngine::MAX_ENTITY_MODULES;
    using WasmScriptEngine::entityModulesHeld;
    using WasmScriptEngine::entityModulesMemory;

    ModuleInstancePointer start(const QString& url, int startPages = 1, int growAtStart = 0) {
        lastError.clear();
        auto module = runtime()->compileText(moduleText(startPages, growAtStart), lastError);
        if (!module) {
            return nullptr;
        }
        return entityModuleInstance(url, module, lastError);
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
    QCOMPARE(grow(first, 100 * PAGES_PER_MB), 1);
    QCOMPARE(engine.entityModulesMemory(), 100 * MB + 1 * PAGE + 5 * PAGE);
    QCoreApplication::processEvents();
    QVERIFY(first->running);
    QVERIFY(second->running);
    QVERIFY(!first->retired);
    QCOMPARE(engine.entityModulesHeld(), 2);
    QVERIFY2(engine.errors.isEmpty(), qPrintable(engine.errors.join("; ")));
    // to the total exactly: still under the rule
    QCOMPARE(qint64(engine.ENTITY_MODULES_MEMORY_TOTAL), 256 * MB);
    const int left = int((engine.ENTITY_MODULES_MEMORY_TOTAL - engine.entityModulesMemory()) / PAGE);
    QVERIFY(grow(second, left) > 0);
    QCOMPARE(engine.entityModulesMemory(), qint64(engine.ENTITY_MODULES_MEMORY_TOTAL));
    QVERIFY(second->running);
    QVERIFY(engine.errors.isEmpty());
}

void EntityModuleMemoryTests::testTheModuleThatGrowsPastTheTotalIsStoppedAndReleased() {
    ModulesEngine engine;
    auto quiet = engine.start("https://example.invalid/quiet.wasm");
    auto big = engine.start("https://example.invalid/big.wasm");
    auto greedy = engine.start("https://example.invalid/greedy.wasm");
    QVERIFY(quiet && big && greedy);
    QVERIFY(grow(big, 150 * PAGES_PER_MB) > 0);
    QVERIFY(grow(greedy, 100 * PAGES_PER_MB) > 0);     // 250 MB and three pages together: under
    QVERIFY(greedy->running);
    QVERIFY(engine.errors.isEmpty());

    // the one that asks for more past the total is stopped; its own limit (256 MB) had room, so the growth itself
    // went through: the total is passed by no more than that, until the call is over
    std::weak_ptr<WasmScriptEngine::ModuleInstance> greedyGone = greedy;
    QVERIFY(grow(greedy, 10 * PAGES_PER_MB) > 0);
    QVERIFY(!greedy->running);
    QVERIFY(greedy->retired);
    QVERIFY(greedy->overMemoryTotal);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/greedy.wasm is stopped: "), qPrintable(engine.errors[0]));
    QVERIFY2(engine.errors[0].contains("enter the world again"), qPrintable(engine.errors[0]));
    // it takes no more calls
    bool called = true;
    grow(greedy, 1, &called);
    QVERIFY(!called);
    // held and counted until it is released: from the event loop, once no call of its runs
    QCOMPARE(engine.entityModulesHeld(), 3);
    QVERIFY(engine.entityModulesMemory() > engine.ENTITY_MODULES_MEMORY_TOTAL);
    greedy.reset();
    QVERIFY(!greedyGone.expired());
    QTRY_VERIFY_WITH_TIMEOUT(greedyGone.expired(), 2000);
    QCOMPARE(engine.entityModulesHeld(), 2);
    QCOMPARE(engine.entityModulesMemory(), 150 * MB + 2 * PAGE);

    // the others ran on and still do; the big one may grow again in the room that came back
    QVERIFY(quiet->running);
    QVERIFY(big->running);
    QVERIFY(grow(quiet, 1) > 0);
    QVERIFY(grow(big, 50 * PAGES_PER_MB) > 0);
    QVERIFY(big->running);
    QCOMPARE(engine.errors.size(), 1);

    // not started again by this engine, with the reason, though there is room now
    QVERIFY(!engine.start("https://example.invalid/greedy.wasm"));
    QVERIFY2(engine.lastError.contains("not started again"), qPrintable(engine.lastError));
    QCOMPARE(engine.entityModulesHeld(), 2);
}

void EntityModuleMemoryTests::testGrowthInACallInsideAnotherIsSeen() {
    // growth made in a call into the module while another of its calls runs (the host placing an answer through the
    // module's alloc, inside the module's own call to the host) is seen and stops the module. That the look comes
    // when the inner call returns, not only at the outer one's end: WasmRuntimeTests::testCheckpointHandler
    ModulesEngine engine;
    auto filler = engine.start("https://example.invalid/filler.wasm");
    auto nested = engine.start("https://example.invalid/nested.wasm");
    QVERIFY(filler && nested);
    QVERIFY(grow(filler, 200 * PAGES_PER_MB) > 0);
    std::vector<WasmValue> results;
    QString error;
    // control: the same nested call with no growth changes nothing
    QVERIFY2(nested->instance->call("askGlobals", {}, results, error), qPrintable(error));
    QVERIFY(nested->running);
    QVERIFY(engine.errors.isEmpty());
    QVERIFY2(nested->instance->call("growOnNextAlloc", { int32_t(100 * PAGES_PER_MB) }, results, error), qPrintable(error));
    QVERIFY(nested->running);
    nested->instance->call("askGlobals", {}, results, error);
    QVERIFY(!nested->running);
    QVERIFY(nested->retired);
    QCOMPARE(qint64(nested->heldMemory), 100 * MB + 1 * PAGE);
    QVERIFY(filler->running);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/nested.wasm is stopped: "), qPrintable(engine.errors[0]));
}

void EntityModuleMemoryTests::testGrowthIsSeenWhenTheModuleCallsTheHost() {
    // what a module grew is seen as it calls into the host, before the host does anything for it (through the host
    // is the only way it gets another script to run): past the total, it is stopped there and its call ends
    ModulesEngine engine;
    auto filler = engine.start("https://example.invalid/filler.wasm");
    auto asking = engine.start("https://example.invalid/asking.wasm");
    QVERIFY(filler && asking);
    QVERIFY(grow(filler, 200 * PAGES_PER_MB) > 0);
    std::vector<WasmValue> results;
    QString error;
    // control: under the total the call goes through
    QVERIFY2(asking->instance->call("growThenAsk", { int32_t(10 * PAGES_PER_MB) }, results, error), qPrintable(error));
    QVERIFY(asking->running);
    QVERIFY(!asking->instance->call("growThenAsk", { int32_t(100 * PAGES_PER_MB) }, results, error));
    QVERIFY2(error.contains("the script was stopped"), qPrintable(error));
    QVERIFY(asking->retired);
    QVERIFY(filler->running);
    QCOMPARE(engine.errors.size(), 1);
    QVERIFY2(engine.errors[0].startsWith("https://example.invalid/asking.wasm is stopped: "), qPrintable(engine.errors[0]));
}

void EntityModuleMemoryTests::testAModuleThatStartsPastTheTotalDoesNotStart() {
    ModulesEngine engine;
    auto filler = engine.start("https://example.invalid/filler.wasm");
    QVERIFY(filler);
    QVERIFY(grow(filler, 200 * PAGES_PER_MB) > 0);
    // as it is made (its declared memory), and in its start
    QVERIFY(!engine.start("https://example.invalid/born-big.wasm", 100 * PAGES_PER_MB));
    QVERIFY2(engine.lastError.contains("is not started: "), qPrintable(engine.lastError));
    QVERIFY(!engine.start("https://example.invalid/starts-big.wasm", 1, 100 * PAGES_PER_MB));
    QVERIFY2(engine.lastError.contains("is not started: "), qPrintable(engine.lastError));
    // gone at once (nothing of theirs was handed over), the filler untouched
    QCOMPARE(engine.entityModulesHeld(), 1);
    QCOMPARE(engine.entityModulesMemory(), 200 * MB + 1 * PAGE);
    QVERIFY(filler->running);
    // and not compiled and started again at each ask
    QVERIFY(!engine.start("https://example.invalid/starts-big.wasm", 1, 0));
    QVERIFY2(engine.lastError.contains("not started again"), qPrintable(engine.lastError));
    // control: a small one starts beside the filler
    QVERIFY2(engine.start("https://example.invalid/small.wasm"), qPrintable(engine.lastError));
}

void EntityModuleMemoryTests::testNoNewModuleAtTheTotal() {
    ModulesEngine engine;
    auto filler = engine.start("https://example.invalid/filler.wasm", 1, 0);
    QVERIFY(filler);
    const int left = int((engine.ENTITY_MODULES_MEMORY_TOTAL - engine.entityModulesMemory()) / PAGE);
    QVERIFY(grow(filler, left) > 0);    // at the total, not past it: it runs on
    QVERIFY(filler->running);
    QVERIFY(!engine.start("https://example.invalid/late.wasm"));
    QVERIFY2(engine.lastError.startsWith("https://example.invalid/late.wasm is not started: "), qPrintable(engine.lastError));
    QVERIFY2(engine.lastError.contains("enter the world again"), qPrintable(engine.lastError));
    QCOMPARE(engine.entityModulesHeld(), 1);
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
    auto failing = engine.start("https://example.invalid/failing.wasm");
    QVERIFY(steady && failing);
    QVERIFY(grow(failing, 10 * PAGES_PER_MB) > 0);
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
