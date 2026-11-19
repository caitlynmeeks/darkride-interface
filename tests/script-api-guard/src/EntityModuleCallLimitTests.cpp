//
//  EntityModuleCallLimitTests.cpp
//  tests/script-api-guard
//
//  Created by scripting on 2026-11-18.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "EntityModuleCallLimitTests.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#include <QtCore/QCryptographicHash>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>

#include <AddressManager.h>
#include <DependencyManager.h>
#include <NodeList.h>
#include <ResourceManager.h>
#include <HostInterface.h>
#include <WasmRuntime.h>
#include <WasmScriptEngine.h>

QTEST_GUILESS_MAIN(EntityModuleCallLimitTests)

namespace {

const int LIMIT_MS = 5000;          // WasmInstance::Limits' call time limit, which an entity module gets
const int LATE_MS = 3000;           // how much later than the limit a call may end and still count as ended by it
const int WATCHDOG_MS = 20000;      // a call still running then is ended by the test itself, and the row fails

// A script module with three entry points that take a payload as the engine's do: `spin` never returns; `sayThenSpin`
// prints "poke" (a call to the host) and then never returns; `answer` returns at once.
const char* MODULE_TEXT = R"((module
  (import "darkride" "log" (func $log (param i32 i32 i32)))
  (memory (export "memory") 1)
  (data (i32.const 16) "poke")
  (func (export "alloc") (param i32) (result i32) i32.const 1024)
  (func (export "free") (param i32 i32))
  (func (export "script_start"))
  (func (export "script_stop"))
  (func (export "spin") (param i32 i32) (result i64) (loop $again (br $again)) unreachable)
  (func (export "sayThenSpin") (param i32 i32) (result i64)
    (call $log (i32.const 0) (i32.const 16) (i32.const 4))
    (loop $again (br $again))
    unreachable)
  (func (export "answer") (param i32 i32) (result i64) i64.const 0)))";

// The same module, but its start never returns.
const char* START_SPINS_TEXT = R"((module
  (memory (export "memory") 1)
  (func (export "alloc") (param i32) (result i32) i32.const 1024)
  (func (export "free") (param i32 i32))
  (func (export "script_start") (loop $again (br $again)))
  (func (export "script_stop"))
  (func (export "answer") (param i32 i32) (result i64) i64.const 0)))";

// A module whose entry point `fail` ends in a trap.
const char* FAILURE_TEXT = R"((module
  (memory (export "memory") 1)
  (func (export "alloc") (param i32) (result i32) i32.const 1024)
  (func (export "free") (param i32 i32))
  (func (export "script_start"))
  (func (export "script_stop"))
  (func (export "fail") (param i32 i32) (result i64) unreachable)
  (func (export "answer") (param i32 i32) (result i64) i64.const 0)))";

// an entities engine in which a test starts entity modules as the engine starts them when their bytes arrive (no
// world, no guest)
class ModulesEngine : public WasmScriptEngine {
public:
    ModulesEngine() : WasmScriptEngine(ENTITY_CLIENT_SCRIPT, NO_SCRIPT, "about:Entities 1") {
        connect(this, &ScriptEngine::errorMessage, this, [this](const QString& message, const QString&) { errors.append(message); });
        connect(this, &ScriptEngine::printedMessage, this, [this](const QString& message, const QString&) { printed.append(message); });
    }
    ModuleInstancePointer start(const QString& url) {
        lastError.clear();
        auto module = runtime()->compileText(MODULE_TEXT, lastError);
        return module ? entityModuleInstance(url, module, lastError) : nullptr;
    }
    ModuleInstancePointer startText(const QString& url, const char* text) {
        lastError.clear();
        auto module = runtime()->compileText(text, lastError);
        return module ? entityModuleInstance(url, module, lastError) : nullptr;
    }
    // a module whose start never returns: no instance comes back, so the one being started is kept here
    ModuleInstancePointer startSpinning(const QString& url) {
        lastError.clear();
        auto module = runtime()->compileText(START_SPINS_TEXT, lastError);
        return module ? entityModuleInstance(url, module, lastError) : nullptr;
    }
    void beforeScriptStart() override {
        if (!startingInstances().empty()) {
            starting = startingInstances().back();
        }
    }
    ModuleInstancePointer starting;
    ModuleInstancePointer startBytes(const QString& url, const QByteArray& bytes) {
        lastError.clear();
        return entityModuleInstance(url, bytes, lastError);
    }
    QString lastError;
    QStringList errors;     // the script log's error lines
    QStringList printed;    // and its printed lines
};

struct Outcome {
    bool returned { false };    // the call's own answer
    qint64 elapsedMS { 0 };
    bool endedByTheTest { false };
    QString error;
};

// One call into the module the way the engine calls an entry point (HostInterface::callWithPayload), timed. A
// call still running after WATCHDOG_MS is ended by the test (requestStop, from another thread), so that a limit
// that does not hold shows as a failed row and not as a test program that never ends.
Outcome timedCall(const WasmScriptEngine::ModuleInstancePointer& module, const QString& entry, const QVariant& payload) {
    Outcome outcome;
    std::atomic<bool> over { false };
    std::atomic<bool> fired { false };
    WasmInstance* instance = module->instance.get();
    std::thread watchdog([&over, &fired, instance] {
        for (int waited = 0; waited < WATCHDOG_MS && !over.load(); waited += 50) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!over.load()) {
            fired = true;
            instance->requestStop();
        }
    });
    QElapsedTimer timer;
    timer.start();
    QVariant result;
    outcome.returned = module->host->callWithPayload(entry, payload, result, outcome.error);
    outcome.elapsedMS = timer.elapsed();
    over = true;
    watchdog.join();
    outcome.endedByTheTest = fired.load();
    return outcome;
}

void record(const char* row, const Outcome& outcome, const ModulesEngine& engine, const WasmScriptEngine::ModuleInstancePointer& module) {
    qInfo().noquote() << "CALL-LIMIT" << row << "| the call returned" << (outcome.returned ? "true" : "false") << "after"
                      << outcome.elapsedMS << "ms | ended by the test's own stop:" << (outcome.endedByTheTest ? "YES" : "no")
                      << "| the call's error:" << (outcome.error.isEmpty() ? QString("(none)") : outcome.error);
    qInfo().noquote() << "CALL-LIMIT" << row << "| the instance's own call time limit:" << module->instance->limits().callTimeout.count()
                      << "ms | the module is running:" << (module->running ? "yes" : "no")
                      << "| retired:" << (module->retired ? "yes" : "no")
                      << "| the script log's error lines:" << (engine.errors.isEmpty() ? QString("(none)") : engine.errors.join(" || "));
}

// what every row expects of a call that never returns
#define VERIFY_ENDED_BY_THE_LIMIT(outcome, engine, module) \
    QVERIFY2(!outcome.endedByTheTest, "the limit did not end the call: the test's own stop did, after 20 s"); \
    QVERIFY(!outcome.returned); \
    QVERIFY2(outcome.elapsedMS >= LIMIT_MS - 200 && outcome.elapsedMS <= LIMIT_MS + LATE_MS, qPrintable(QString::number(outcome.elapsedMS))); \
    QCoreApplication::processEvents(); \
    QVERIFY2(!engine.errors.isEmpty(), "the script log has no line about the call"); \
    QVERIFY(!module->running)

} // namespace

void EntityModuleCallLimitTests::initTestCase() {
    DependencyManager::set<ResourceManager>(false);
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
}

// the control: nothing but the loop
void EntityModuleCallLimitTests::testACallPastItsLimitEnds() {
    ModulesEngine engine;
    auto module = engine.start("https://example.invalid/spin.wasm");
    QVERIFY2(module, qPrintable(engine.lastError));
    Outcome outcome = timedCall(module, "spin", QVariantMap());
    record("spin", outcome, engine, module);
    VERIFY_ENDED_BY_THE_LIMIT(outcome, engine, module);
}

// the module calls the host (it prints) inside the same call, before the loop
void EntityModuleCallLimitTests::testACallPastItsLimitEndsAfterAHostCall() {
    ModulesEngine engine;
    auto module = engine.start("https://example.invalid/say-then-spin.wasm");
    QVERIFY2(module, qPrintable(engine.lastError));
    Outcome outcome = timedCall(module, "sayThenSpin", QVariantMap());
    record("say, then spin", outcome, engine, module);
    qInfo().noquote() << "CALL-LIMIT say, then spin | the script log's printed lines:" << (engine.printed.isEmpty() ? QString("(none)") : engine.printed.join(" || "));
    VERIFY_ENDED_BY_THE_LIMIT(outcome, engine, module);
}

// a second module of the same engine answers a call after the first was ended
void EntityModuleCallLimitTests::testAnotherModuleRunsOnAfterwards() {
    ModulesEngine engine;
    auto first = engine.start("https://example.invalid/first.wasm");
    auto second = engine.start("https://example.invalid/second.wasm");
    QVERIFY2(first && second, qPrintable(engine.lastError));
    Outcome outcome = timedCall(first, "sayThenSpin", QVariantMap());
    record("first of two", outcome, engine, first);
    VERIFY_ENDED_BY_THE_LIMIT(outcome, engine, first);
    QVERIFY(second->running);
    Outcome answer = timedCall(second, "answer", QVariantMap());
    record("second of two", answer, engine, second);
    QVERIFY2(answer.returned, qPrintable(answer.error));
    QVERIFY(answer.elapsedMS < 1000);
    QVERIFY(second->running);
    // the ended module, called again: refused at once (no second wait)
    Outcome again = timedCall(first, "answer", QVariantMap());
    record("first of two, called again", again, engine, first);
    QVERIFY(!again.endedByTheTest);
    QVERIFY2(again.elapsedMS < 1000, qPrintable(QString::number(again.elapsedMS)));
    QVERIFY(!again.returned);
}

// A module whose own start runs past the limit is not yet one of the engine's entity modules when it is ended. It is
// stopped for good all the same: a callback of its, delivered the way a timer or a signal delivers one, does not
// enter it, and neither does a call made straight through its host interface (past the engine's own check).
void EntityModuleCallLimitTests::testAModuleEndedInItsStartIsNeverEnteredAgain() {
    ModulesEngine engine;
    QElapsedTimer timer;
    timer.start();
    auto started = engine.startSpinning("https://example.invalid/start-spins.wasm");
    const qint64 elapsedMS = timer.elapsed();
    auto module = engine.starting;
    qInfo().noquote() << "CALL-LIMIT start spins | the start gave an instance:" << (started ? "YES" : "no") << "after" << elapsedMS
                      << "ms | its error:" << engine.lastError << "| the script log's error lines:"
                      << (engine.errors.isEmpty() ? QString("(none)") : engine.errors.join(" || "));
    QVERIFY(!started);
    QVERIFY2(module, "the test did not see the instance being started");
    QVERIFY2(elapsedMS >= LIMIT_MS - 200 && elapsedMS <= LIMIT_MS + LATE_MS, qPrintable(QString::number(elapsedMS)));
    QVERIFY2(!engine.errors.isEmpty(), "the script log has no line about the start");
    qInfo().noquote() << "CALL-LIMIT start spins | the module is running:" << (module->running ? "yes" : "no")
                      << "| retired:" << (module->retired ? "yes" : "no")
                      << "| a stop is requested of its instance:" << (module->instance->isStopRequested() ? "yes" : "no")
                      << "| the engine is stopping:" << (engine.isStopping() ? "YES" : "no");
    QVERIFY(!module->running);
    // first half: a callback of its, as the engine delivers one
    QVariant result;
    QString callbackError;
    const bool delivered = engine.invokeCallback(module, 1, QVariantList(), result, callbackError);
    qInfo().noquote() << "CALL-LIMIT start spins | a callback of its was delivered:" << (delivered ? "YES" : "no")
                      << "| the reason:" << callbackError;
    QVERIFY(!delivered);
    // second half: past the engine's check, straight through its host interface; the runtime itself refuses
    Outcome again = timedCall(module, "answer", QVariantMap());
    record("start spins, called afterwards", again, engine, module);
    QVERIFY(!again.endedByTheTest);
    QVERIFY2(!again.returned, "the module was entered again after it was ended in its start");
    QVERIFY2(again.error.contains("the script was stopped"), qPrintable(again.error));
    QVERIFY2(again.elapsedMS < 1000, qPrintable(QString::number(again.elapsedMS)));
    QVERIFY(module->retired);
    // the engine and its other modules run on: the refused call is no news, and no stop of the engine
    QVERIFY2(!engine.isStopping(), "the engine was stopped by a call into a module ended in its start");
    auto other = engine.start("https://example.invalid/other.wasm");
    QVERIFY2(other, qPrintable(engine.lastError));
    Outcome answer = timedCall(other, "answer", QVariantMap());
    record("start spins, another module afterwards", answer, engine, other);
    QVERIFY2(answer.returned, qPrintable(answer.error));
}

// A call that fails with no stop asked of its module is a failure of that module alone: it is stopped with a line in
// the script log, and the engine and its other modules run on.
void EntityModuleCallLimitTests::testAFailureIsAStopOnlyWhenOneWasAsked() {
    ModulesEngine engine;
    auto failing = engine.startText("https://example.invalid/failing.wasm", FAILURE_TEXT);
    QVERIFY2(failing, qPrintable(engine.lastError));
    auto other = engine.start("https://example.invalid/other.wasm");
    QVERIFY2(other, qPrintable(engine.lastError));
    QVERIFY(!failing->instance->isStopAsked());
    Outcome failed = timedCall(failing, "fail", QVariantMap());
    record("failure, no stop asked", failed, engine, failing);
    qInfo().noquote() << "CALL-LIMIT failure, no stop asked | the engine is stopping:" << (engine.isStopping() ? "YES" : "no");
    QVERIFY(!failed.endedByTheTest);
    QVERIFY(!failed.returned);
    QCoreApplication::processEvents();
    QVERIFY2(!engine.isStopping(), "the engine was stopped by one module's failure");
    QVERIFY2(!engine.errors.isEmpty(), "the script log has no line about the failure");
    QVERIFY(!failing->running);
    QVERIFY(failing->retired);
    QVERIFY(other->running);
    Outcome answer = timedCall(other, "answer", QVariantMap());
    record("failure, no stop asked: another module afterwards", answer, engine, other);
    QVERIFY2(answer.returned, qPrintable(answer.error));
    QVERIFY(!engine.isStopping());
}

// A module built with the Rust library, its bytes named by DARKRIDE_CALL_LIMIT_MODULE (both rows are skipped without
// it), loaded and called with the payloads the engine sends an entity script: entity_load, then entity_call of its
// method "run" with one list of words as the arguments.
namespace {

struct BuiltModule {
    ModulesEngine engine;
    WasmScriptEngine::ModuleInstancePointer module;
    const QString url { "https://example.invalid/built.wasm" };
    QString problem;

    bool start() {
        const QString path = qEnvironmentVariable("DARKRIDE_CALL_LIMIT_MODULE");
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            problem = "cannot read " + path;
            return false;
        }
        const QByteArray bytes = file.readAll();
        qInfo().noquote() << "CALL-LIMIT built module |" << path << "|" << bytes.size() << "bytes, sha256"
                          << QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        module = engine.startBytes(url, bytes);
        problem = engine.lastError;
        return module != nullptr;
    }
    Outcome load(const QString& entity) {
        QVariantMap payload;
        payload["entity"] = entity;
        payload["url"] = url;
        return timedCall(module, "entity_load", payload);
    }
    Outcome run(const QString& entity, const QStringList& words) {
        QVariantMap payload;
        payload["entity"] = entity;
        payload["method"] = "run";
        payload["args"] = QVariantList { words };
        return timedCall(module, "entity_call", payload);
    }
    void printLog(const char* row) {
        qInfo().noquote() << "CALL-LIMIT" << row << "| the script log's printed lines:"
                          << (engine.printed.isEmpty() ? QString("(none)") : engine.printed.join(" || "));
    }
};

} // namespace

// one entity: a ping, then the call that never returns
void EntityModuleCallLimitTests::testABuiltModuleCalledAsAnEntityScript() {
    if (qEnvironmentVariable("DARKRIDE_CALL_LIMIT_MODULE").isEmpty()) {
        QSKIP("DARKRIDE_CALL_LIMIT_MODULE names no module");
    }
    BuiltModule built;
    QVERIFY2(built.start(), qPrintable(built.problem));
    const QString entity = QUuid::createUuid().toString();
    Outcome loaded = built.load(entity);
    record("built, short: entity_load", loaded, built.engine, built.module);
    QVERIFY2(loaded.returned, qPrintable(loaded.error));
    Outcome pinged = built.run(entity, { "ping", "row" });
    record("built, short: ping", pinged, built.engine, built.module);
    QVERIFY2(pinged.returned, qPrintable(pinged.error));
    QVERIFY(built.module->running);
    Outcome hung = built.run(entity, { "hang", "row" });
    record("built, short: hang", hung, built.engine, built.module);
    built.printLog("built, short");
    VERIFY_ENDED_BY_THE_LIMIT(hung, built.engine, built.module);
}

// The same with what an entity script module of a world has behind it by then: two entities of the one module,
// pings to both, and a "name" call (the module is told which entity to name as the one running) right before the
// call that never returns. It differs from the row above by the second entity, the earlier pings and the name call.
void EntityModuleCallLimitTests::testABuiltModuleOfTwoEntitiesNamingOne() {
    if (qEnvironmentVariable("DARKRIDE_CALL_LIMIT_MODULE").isEmpty()) {
        QSKIP("DARKRIDE_CALL_LIMIT_MODULE names no module");
    }
    BuiltModule built;
    QVERIFY2(built.start(), qPrintable(built.problem));
    const QString x = QUuid::createUuid().toString();
    const QString y = QUuid::createUuid().toString();
    for (const QString& entity : { x, y }) {
        Outcome loaded = built.load(entity);
        record("built, long: entity_load", loaded, built.engine, built.module);
        QVERIFY2(loaded.returned, qPrintable(loaded.error));
    }
    // pings to both first: x, y, x, y
    for (const QString& entity : { x, y, x, y }) {
        Outcome pinged = built.run(entity, { "ping", entity == x ? "x" : "y" });
        record("built, long: ping", pinged, built.engine, built.module);
        QVERIFY2(pinged.returned, qPrintable(pinged.error));
    }
    QVERIFY(built.module->running);
    Outcome named = built.run(x, { "name", "x", x });
    record("built, long: name its own entity", named, built.engine, built.module);
    QVERIFY2(named.returned, qPrintable(named.error));
    Outcome hung = built.run(x, { "hang", "x" });
    record("built, long: hang", hung, built.engine, built.module);
    built.printLog("built, long");
    VERIFY_ENDED_BY_THE_LIMIT(hung, built.engine, built.module);
}
