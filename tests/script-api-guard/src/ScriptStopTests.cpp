//
//  ScriptStopTests.cpp
//  tests/script-api-guard/src
//
//  The stops here come at a fixed line of the script: its print calls reach the test on the script's thread, and the
//  test stops the script from a second thread there, as the app's own thread does at a quit or a reload. So what is a
//  matter of timing in the app happens the same way on every run.
//
//  Created by scripting on 2026-11-05.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ScriptStopTests.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <AccountManager.h>
#include <AddressManager.h>
#include <EntityScriptingInterface.h>
#include <NodeList.h>
#include <ScriptApiPolicy.h>
#include <ScriptCaller.h>
#include <ScriptEngines.h>
#include <WasmScriptEngine.h>

QTEST_GUILESS_MAIN(ScriptStopTests)

namespace {

const int SCRIPT_WAIT_MS = 10000;

QString guestModulePath() {
    QString fromEnvironment = qEnvironmentVariable("DARKRIDE_JS_WASM");
    if (!fromEnvironment.isEmpty()) {
        return fromEnvironment;
    }
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../assignment-client/resources/wasm/darkride-js.wasm");
}

// a stop from another thread, the call ScriptEngines and waitTillDoneRunning make
void stopFromAnotherThread(ScriptEngine* engine) {
    std::thread([engine] { engine->stop(); }).join();
}

// a client script on a thread of its own, with what it prints and reports kept
class RunningScript {
public:
    explicit RunningScript(const QString& source) :
        RunningScript(new WasmScriptEngine(ScriptEngine::CLIENT_SCRIPT, source, "about:stop-test")) {}

    // an engine the test made (a subclass of its own), run the same way
    explicit RunningScript(WasmScriptEngine* made) : engine(made, &QObject::deleteLater) {
        auto scriptEngines = DependencyManager::get<ScriptEngines>();
        engine->setScriptEngines(scriptEngines);
        _connections.push_back(QObject::connect(engine.data(), &ScriptEngine::printedMessage, engine.data(),
                         [this](const QString& message, const QString&) {
            {
                std::lock_guard<std::mutex> lock(_mutex);
                _lines << message;
            }
            if (onLine) {
                onLine(message);
            }
        }, Qt::DirectConnection));
        _connections.push_back(QObject::connect(engine.data(), &ScriptEngine::errorMessage, engine.data(),
                         [this](const QString& message, const QString&) {
            std::lock_guard<std::mutex> lock(_mutex);
            _errors << message;
        }, Qt::DirectConnection));
        _connections.push_back(QObject::connect(engine.data(), &ScriptEngine::doneRunning, engine.data(),
                                                [this] { _done = true; }, Qt::DirectConnection));
    }

    // a test that failed early leaves its script running: nothing of it may call back into this object once it's gone,
    // and it stops here (release 11-14: a failed test's script reached the next test as a bad_function_call)
    ~RunningScript() {
        for (const QMetaObject::Connection& connection : _connections) {
            QObject::disconnect(connection);
        }
        if (engine && !_done) {
            stopFromAnotherThread(engine.data());
            engine->waitTillDoneRunning();
        }
    }

    QStringList lines() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _lines;
    }
    QStringList errors() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _errors;
    }
    bool hasLine(const QString& line) const { return lines().contains(line); }
    bool isDone() const { return _done; }
    QString report() const { return "printed: " + lines().join(" | ") + "; errors: " + errors().join(" | "); }

    ScriptEnginePointer engine;
    std::function<void(const QString&)> onLine;

private:
    std::vector<QMetaObject::Connection> _connections;
    mutable std::mutex _mutex;
    QStringList _lines;
    QStringList _errors;
    std::atomic<bool> _done { false };
};

} // namespace

void ScriptStopTests::initTestCase() {
    if (!QFileInfo::exists(guestModulePath())) {
        QSKIP("darkride-js.wasm is not built (tools/wasm-js/build.sh)");
    }
    qputenv("DARKRIDE_JS_WASM", guestModulePath().toUtf8());
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<EntityScriptingInterface>(false);
    DependencyManager::set<ScriptEngines>(ScriptEngine::CLIENT_SCRIPT);
    // the native initializers the app sets at its start (ScriptEngines::launchScriptEngine runs them)
    DependencyManager::set<ScriptInitializers>();
}

// At a quit the app stops every script, then waits on each, and the wait stops it again: by then its handlers may be
// running. The second stop leaves them be. Vec3 is first read here, as Overlays was in the tablet's handler: a read
// that needs the host's answer, like the call on it.
void ScriptStopTests::testAStopLeavesRunningHandlersAlone() {
    RunningScript script(R"(
        Script.scriptEnding.connect(function () {
            print("stop here");
            print("answer " + Vec3.length({ x: 3, y: 0, z: 4 }));
            print("last line");
        });
        Script.stop();
    )");
    script.onLine = [&script](const QString& line) {
        if (line == "stop here") {
            stopFromAnotherThread(script.engine.data());
        }
    };
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY2(script.hasLine("stop here"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("answer 5"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("last line"), qPrintable(script.report()));
    QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));
}

// A stop that finds the script inside a call lets it finish for 2 s and ends a runaway there. That was for the call:
// the handlers still run. Reloading scripts stops them this way, while they run as usual.
void ScriptStopTests::testHandlersRunAfterAStopEndedACall() {
    RunningScript script(R"(
        Script.scriptEnding.connect(function () {
            print("answer " + Vec3.length({ x: 3, y: 0, z: 4 }));
            print("last line");
        });
        Script.setTimeout(function () {
            print("stop here");
            while (true) {}
        }, 0);
    )");
    script.onLine = [&script](const QString& line) {
        if (line == "stop here") {
            stopFromAnotherThread(script.engine.data());
        }
    };
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY2(script.hasLine("answer 5"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("last line"), qPrintable(script.report()));
    QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));
}

// A world that was left gets nothing more done: once a stop has ended its call, no handler of its runs. Its print lines
// still arrive after it was left ("still printing"), so a handler's line would be seen.
void ScriptStopTests::testALeftWorldRunsNoHandlers() {
    RunningScript script(R"(
        Script.scriptEnding.connect(function () {
            print("handler ran");
        });
        Script.setTimeout(function () {
            print("leave here");
            print("still printing");
            print("stop here");
            while (true) {}
        }, 0);
    )");
    const int world = ScriptCaller::newWorld();
    script.engine->setWorldId(world);
    script.onLine = [&script, world](const QString& line) {
        if (line == "leave here") {
            ScriptCaller::retireWorld(world);
        } else if (line == "stop here") {
            stopFromAnotherThread(script.engine.data());
        }
    };
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY2(script.hasLine("still printing"), qPrintable(script.report()));
    QVERIFY2(!script.hasLine("handler ran"), qPrintable(script.report()));
}

// A world's script whose world was left before it started doesn't start (qa 11-14: at a world change the guest's start
// met only refusals and raised a TypeError): nothing of it runs, it reports no error, and it ends as any script does.
void ScriptStopTests::testAScriptOfALeftWorldDoesntStart() {
    RunningScript script(R"(
        print("started");
    )");
    const int world = ScriptCaller::newWorld();
    script.engine->setWorldId(world);
    ScriptCaller::retireWorld(world);
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY2(!script.hasLine("started"), qPrintable(script.report()));
    QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));
}

// A worn avatar's script (an engine given a world, as the app's loadAvatarScripts does) that is a module runs only with
// the development switch, DARKRIDE_WASM_ENTITY_SCRIPTS=1: it ends before its module is fetched, saying why.
void ScriptStopTests::testAWornAvatarsModuleRunsOnlyWithTheSwitch() {
    if (qEnvironmentVariable("DARKRIDE_WASM_ENTITY_SCRIPTS") == "1") {
        QSKIP("the development switch is on in this test's environment");
    }
    RunningScript script(new WasmScriptEngine(ScriptEngine::CLIENT_SCRIPT, QString(), "about:worn-test.wasm"));
    auto warnings = std::make_shared<QStringList>();
    auto mutex = std::make_shared<std::mutex>();
    QObject::connect(script.engine.data(), &ScriptEngine::warningMessage, script.engine.data(),
                     [warnings, mutex](const QString& message, const QString&) {
        std::lock_guard<std::mutex> lock(*mutex);
        *warnings << message;
    }, Qt::DirectConnection);
    script.engine->setWorldId(ScriptCaller::newWorld());
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    std::lock_guard<std::mutex> lock(*mutex);
    const QString said = warnings->join(" | ");
    QVERIFY2(said.contains("A WebAssembly script of a world or a worn avatar is not run") && said.contains("worn-test.wasm"),
             qPrintable(said + "; " + script.report()));
    QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));  // no "No module to run": nothing was fetched
}

namespace {

// leaves its world after the script was compiled and made, just before its start: a world change while the guest
// compiled (qa 11-15, after the check above was in)
class LeavesWorldBeforeStart : public WasmScriptEngine {
public:
    LeavesWorldBeforeStart(const QString& source, int world) :
        WasmScriptEngine(ScriptEngine::CLIENT_SCRIPT, source, "about:stop-test"), _world(world) {}
protected:
    void beforeScriptStart() override { ScriptCaller::retireWorld(_world); }
private:
    const int _world;
};

} // namespace

// The same for a world left after run() looked, while the guest was compiled and made: it doesn't start, and the
// guest's start doesn't fail on the source it can't have (a TypeError before).
void ScriptStopTests::testAScriptOfAWorldLeftWhileItWasMadeDoesntStart() {
    const int world = ScriptCaller::newWorld();
    RunningScript script(new LeavesWorldBeforeStart(R"(
        print("started");
    )", world));
    script.engine->setWorldId(world);
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY(ScriptCaller::isRetired(world));
    QVERIFY2(!script.hasLine("started"), qPrintable(script.report()));
    QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));
}

namespace {

// leaves its world after the engine's last look, as the guest's own start begins (qa 11-20: the guest sets itself up
// before it asks for its program, and a world change in that time met the same refusal)
class LeavesWorldAsGuestStarts : public WasmScriptEngine {
public:
    LeavesWorldAsGuestStarts(Context context, const QString& source, int world, bool leaves) :
        WasmScriptEngine(context, source, "about:stop-test"), _world(world), _leaves(leaves) {}
    std::atomic<bool> guestStarting { false };
protected:
    void beforeGuestStart() override {
        if (_leaves) {
            ScriptCaller::retireWorld(_world);
        }
        guestStarting = true;
    }
private:
    const int _world;
    const bool _leaves;
};

} // namespace

// A world left as its script's guest starts: the guest gets its file name and no source, so no line of the program
// runs and nothing is reported; for an avatar's scripts under a world's rules and for a world's entities engine. The
// same script in a world that stays prints its line.
void ScriptStopTests::testAScriptOfAWorldLeftAsItsGuestStartsRunsNothing() {
    for (ScriptEngine::Context context : { ScriptEngine::CLIENT_SCRIPT, ScriptEngine::ENTITY_CLIENT_SCRIPT }) {
        for (bool leaves : { false, true }) {
            const int world = ScriptCaller::newWorld();
            auto engine = new LeavesWorldAsGuestStarts(context, R"(
                print("started");
            )", world, leaves);
            RunningScript script(engine);
            script.engine->setWorldId(world);
            script.engine->runInThread();
            QTRY_VERIFY2_WITH_TIMEOUT(engine->guestStarting.load(), qPrintable(script.report()), SCRIPT_WAIT_MS);
            if (leaves) {
                // time for a start that would run the program to have run it
                QTest::qWait(1000);
                QVERIFY(ScriptCaller::isRetired(world));
                QVERIFY2(!script.hasLine("started"), qPrintable(script.report()));
            } else {
                QTRY_VERIFY2_WITH_TIMEOUT(script.hasLine("started"), qPrintable(script.report()), SCRIPT_WAIT_MS);
            }
            stopFromAnotherThread(script.engine.data());
            QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
            script.engine->waitTillDoneRunning();
            QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));
            if (leaves) {
                QVERIFY2(!script.hasLine("started"), qPrintable(script.report()));
            }
        }
    }
}

// What the engine answers when a guest asks for its program: the file name always; the source only while its world
// is there, whether the world is known by the engine's own id or by the calling thread's mark. The visitor's own
// script (no world) keeps its source whatever world was left.
void ScriptStopTests::testALeftWorldGetsItsFileNameAndNoSource() {
    const QString source = "print(1);";
    const int world = ScriptCaller::newWorld();
    WasmScriptEngine ofAWorld(ScriptEngine::CLIENT_SCRIPT, source, "about:stop-test");
    ofAWorld.setWorldId(world);
    WasmScriptEngine entities(ScriptEngine::ENTITY_CLIENT_SCRIPT, source, "about:stop-test");
    entities.setWorldId(world);
    WasmScriptEngine visitorsOwn(ScriptEngine::CLIENT_SCRIPT, source, "about:stop-test");
    for (WasmScriptEngine* engine : { &ofAWorld, &entities, &visitorsOwn }) {
        QCOMPARE(engine->scriptSource().value("fileName").toString(), QString("about:stop-test"));
        QCOMPARE(engine->scriptSource().value("source").toString(), source);
    }
    ScriptCaller::retireWorld(world);
    for (WasmScriptEngine* engine : { &ofAWorld, &entities }) {
        QCOMPARE(engine->scriptSource().value("fileName").toString(), QString("about:stop-test"));
        QVERIFY(engine->scriptSource().contains("source"));
        QVERIFY(engine->scriptSource().value("source").toString().isEmpty());
    }
    QCOMPARE(visitorsOwn.scriptSource().value("source").toString(), source);
    {
        // asked from a thread that carries the left world's mark
        ScriptCaller::WorldScope scope(world);
        QVERIFY(visitorsOwn.scriptSource().value("source").toString().isEmpty());
    }
    QCOMPARE(visitorsOwn.scriptSource().value("source").toString(), source);
}

// After its world was left, a script may ask the engine for its program and for nothing else the engine has: every
// method, property and signal the engine's class and its base classes declare, one by one
void ScriptStopTests::testALeftWorldMayAskForItsProgramAndNothingElseOfScript() {
    const QMetaObject* script = &WasmScriptEngine::staticMetaObject;
    int members = 0;
    bool sawScriptSource = false;
    for (int i = 0; i < script->methodCount(); ++i) {
        const QByteArray name = script->method(i).name();
        QCOMPARE(ScriptApiPolicy::allowsAfterWorldLeft(script, name), name == "scriptSource");
        sawScriptSource = sawScriptSource || name == "scriptSource";
        ++members;
    }
    for (int i = 0; i < script->propertyCount(); ++i) {
        QVERIFY2(!ScriptApiPolicy::allowsAfterWorldLeft(script, script->property(i).name()), script->property(i).name());
        ++members;
    }
    QVERIFY(sawScriptSource);
    QVERIFY(members > 50);   // the base classes' members were walked too
    // the entry is the WebAssembly engine's alone: nothing by that name on its base class or on another object
    QVERIFY(!ScriptApiPolicy::allowsAfterWorldLeft(&ScriptEngine::staticMetaObject, "scriptSource"));
    QVERIFY(!ScriptApiPolicy::allowsAfterWorldLeft(&QObject::staticMetaObject, "scriptSource"));
}

// A world that was left hears no more signals: the check runs on the engine's own thread, which carries its world's
// mark, so it reads this script's world. The handler prints, and a left world's print lines still arrive, so a
// delivery after the leave would be seen.
void ScriptStopTests::testALeftWorldHearsNoSignals() {
    RunningScript script(R"(
        Script.update.connect(function () { print("heard"); });
        Script.setTimeout(function () { print("leave here"); }, 300);
    )");
    const int world = ScriptCaller::newWorld();
    script.engine->setWorldId(world);
    QElapsedTimer clock;
    clock.start();
    std::atomic<qint64> leftAt { -1 };
    std::atomic<qint64> lastHeardAt { -1 };
    std::atomic<int> heardBefore { 0 };
    script.onLine = [&](const QString& line) {
        if (line == "leave here") {
            ScriptCaller::retireWorld(world);
            leftAt = clock.elapsed();
        } else if (line == "heard") {
            lastHeardAt = clock.elapsed();
            if (leftAt < 0) {
                heardBefore++;
            }
        }
    };
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(leftAt >= 0, qPrintable(script.report()), SCRIPT_WAIT_MS);
    QTest::qWait(800);
    stopFromAnotherThread(script.engine.data());
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY2(heardBefore > 0, "the live world heard nothing: the test proves nothing");
    // a line already on its way when the world was left may arrive just after; none later
    QVERIFY2(lastHeardAt - leftAt < 100, qPrintable(QString("heard %1 ms after the world was left").arg(lastHeardAt - leftAt)));
}

// A handler that never ends has until the deadline at a quit, and no longer: the script then ends by itself, without
// its thread being terminated.
void ScriptStopTests::testAnEndlessHandlerEndsAtTheDeadline() {
    RunningScript script(R"(
        Script.scriptEnding.connect(function () {
            print("spinning");
            while (true) {}
        });
        Script.stop();
    )");
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.hasLine("spinning"), qPrintable(script.report()), SCRIPT_WAIT_MS);
    QElapsedTimer timer;
    timer.start();
    script.engine->waitTillDoneRunning();
    const qint64 elapsed = timer.elapsed();
    QVERIFY2(elapsed >= 2500 && elapsed < 3450, qPrintable(QString("took %1 ms").arg(elapsed)));
    QVERIFY2(script.isDone(), qPrintable(script.report()));
}

// Scripts stopped together share that deadline: the app waits on one engine after another, and every script of an avatar
// has an engine of its own, so the wait must not grow with how many handlers are stuck.
void ScriptStopTests::testStuckHandlersShareOneDeadline() {
    const QString source = R"(
        Script.scriptEnding.connect(function () {
            print("spinning");
            while (true) {}
        });
        Script.stop();
    )";
    RunningScript first(source);
    RunningScript second(source);
    first.engine->runInThread();
    second.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(first.hasLine("spinning"), qPrintable(first.report()), SCRIPT_WAIT_MS);
    QTRY_VERIFY2_WITH_TIMEOUT(second.hasLine("spinning"), qPrintable(second.report()), SCRIPT_WAIT_MS);
    QElapsedTimer timer;
    timer.start();
    first.engine->waitTillDoneRunning();
    second.engine->waitTillDoneRunning();
    const qint64 elapsed = timer.elapsed();
    QVERIFY2(elapsed < 4500, qPrintable(QString("took %1 ms").arg(elapsed)));
    QVERIFY2(first.isDone(), qPrintable(first.report()));
    QVERIFY2(second.isDone(), qPrintable(second.report()));
}

// The app's safety net for a world that was left: a handler that never ends is interrupted about a second after the
// stop, not at a deadline, so the world's leftovers go and the visitor's own scripts start again. "spinning" is the
// control: the handler did begin, and without the interrupt it would still be running.
void ScriptStopTests::testAnInterruptEndsALeftWorldsHandler() {
    RunningScript script(R"(
        Script.scriptEnding.connect(function () {
            print("spinning");
            while (true) {}
        });
        Script.stop();
    )");
    const int world = ScriptCaller::newWorld();
    script.engine->setWorldId(world);
    script.onLine = [world](const QString& line) {
        if (line == "spinning") {
            ScriptCaller::retireWorld(world);
        }
    };
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.hasLine("spinning"), qPrintable(script.report()), SCRIPT_WAIT_MS);
    QVERIFY2(!script.isDone(), qPrintable(script.report()));
    script.engine->interruptRunningCall();
    QTest::qWaitFor([&script] { return script.isDone(); }, 1500);
    const bool ended = script.isDone();
    script.engine->waitTillDoneRunning();  // whatever happened: no thread is left spinning
    QVERIFY2(ended, qPrintable(script.report()));
}

// A call that came through a connected signal, which the engine's own calls don't count: a stop finds it all the same,
// and the call finishes what it is doing; then the handlers run.
void ScriptStopTests::testASignalHandlersCallFinishes() {
    StopTestPoker poker;
    RunningScript script(R"(
        Script.scriptEnding.connect(function () {
            print("handler ran");
        });
        Poker.poked.connect(function () {
            print("stop here");
            var started = Date.now();
            while (Date.now() - started < 500) {}
            print("finished");
        });
        print("ready");
    )");
    script.engine->registerGlobalObject("Poker", &poker);
    script.onLine = [&script](const QString& line) {
        if (line == "stop here") {
            stopFromAnotherThread(script.engine.data());
        }
    };
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.hasLine("ready"), qPrintable(script.report()), SCRIPT_WAIT_MS);
    emit poker.poked();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY2(script.hasLine("finished"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("handler ran"), qPrintable(script.report()));
    QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));
}

// A runaway in a connected signal's handler: the stop ends it 2 s on (not never, as when the stop could not see it),
// and the handlers run.
void ScriptStopTests::testARunawaySignalHandlerEndsAfterTwoSeconds() {
    StopTestPoker poker;
    RunningScript script(R"(
        Script.scriptEnding.connect(function () {
            print("handler ran");
        });
        Poker.poked.connect(function () {
            print("stop here");
            while (true) {}
        });
        print("ready");
    )");
    script.engine->registerGlobalObject("Poker", &poker);
    QElapsedTimer sinceStop;
    std::atomic<bool> stopped { false };
    script.onLine = [&script, &sinceStop, &stopped](const QString& line) {
        if (line == "stop here") {
            sinceStop.start();
            stopped = true;
            stopFromAnotherThread(script.engine.data());
        }
    };
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.hasLine("ready"), qPrintable(script.report()), SCRIPT_WAIT_MS);
    emit poker.poked();
    QTRY_VERIFY2_WITH_TIMEOUT(stopped.load(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), 6000);
    const qint64 elapsed = sinceStop.elapsed();
    script.engine->waitTillDoneRunning();
    QVERIFY2(elapsed >= 1800 && elapsed < 2900, qPrintable(QString("ended %1 ms after the stop").arg(elapsed)));
    QVERIFY2(script.hasLine("handler ran"), qPrintable(script.report()));
}

namespace {

// a script whose top level never ends, stopped from another thread there (and its world left first, when it has one);
// how long after the stop it was done, or -1
qint64 stopATopLevelSpin(int world) {
    RunningScript script(R"(
        print("stop here");
        while (true) {}
    )");
    if (world != 0) {
        script.engine->setWorldId(world);
    }
    QElapsedTimer sinceStop;
    std::atomic<bool> stopped { false };
    script.onLine = [&script, &sinceStop, &stopped, world](const QString& line) {
        if (line == "stop here") {
            if (world != 0) {
                ScriptCaller::retireWorld(world);
            }
            sinceStop.start();
            stopped = true;
            stopFromAnotherThread(script.engine.data());
        }
    };
    script.engine->runInThread();
    if (!QTest::qWaitFor([&stopped] { return stopped.load(); }, SCRIPT_WAIT_MS)) {
        return -1;
    }
    const bool done = QTest::qWaitFor([&script] { return script.isDone(); }, 6000);
    const qint64 elapsed = sinceStop.elapsed();
    script.engine->waitTillDoneRunning();
    return done ? elapsed : -1;
}

} // namespace

// The script's top level runs before the script is its engine's main module: a stop reaches it there too, and a
// runaway there ends 2 s on, as anywhere else.
void ScriptStopTests::testATopLevelSpinEndsAfterTwoSeconds() {
    const qint64 elapsed = stopATopLevelSpin(0);
    QVERIFY2(elapsed >= 1800 && elapsed < 2900, qPrintable(QString("ended %1 ms after the stop").arg(elapsed)));
}

// The same for a world that was left: at once.
void ScriptStopTests::testATopLevelSpinOfALeftWorldEndsAtOnce() {
    const qint64 elapsed = stopATopLevelSpin(ScriptCaller::newWorld());
    QVERIFY2(elapsed >= 0 && elapsed < 1000, qPrintable(QString("ended %1 ms after the stop").arg(elapsed)));
}

// --- the Script Log, with the same real guest ---------------------------------------------------------------------

namespace {

// runs a script to its end and counts how often it emptied the Script Log
int clearsOf(RunningScript& script) {
    std::atomic<int> cleared { 0 };
    QObject::connect(script.engine.data(), &ScriptEngine::clearDebugWindow, script.engine.data(),
                     [&cleared] { ++cleared; }, Qt::DirectConnection);
    script.engine->runInThread();
    [&script] { QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS); }();
    script.engine->waitTillDoneRunning();
    return cleared;
}

const char* const CLEARING_SCRIPT = R"(
    try {
        console.clear();
        print("cleared");
    } catch (e) {
        print("refused: " + e.message);
    }
    Script.stop();
)";

} // namespace

// The visitor's own script: console.clear empties the Script Log, once, and raises nothing.
void ScriptStopTests::testConsoleClearEmptiesTheScriptLog() {
    RunningScript script(CLEARING_SCRIPT);
    QCOMPARE(clearsOf(script), 1);
    QVERIFY2(script.hasLine("cleared"), qPrintable(script.report()));
    QVERIFY2(script.errors().isEmpty(), qPrintable(script.report()));
}

// A world's script: the log stays as it is, and the script is told why.
void ScriptStopTests::testAWorldsConsoleClearIsRefused() {
    RunningScript script(CLEARING_SCRIPT);
    script.engine->setWorldId(ScriptCaller::newWorld());
    QCOMPARE(clearsOf(script), 0);
    QVERIFY2(!script.hasLine("cleared"), qPrintable(script.report()));
    const QString refusal = "refused: " + ScriptApiPolicy::refusalLine("ConsoleScriptingInterface", "clear");
    QVERIFY2(!script.lines().filter(refusal).isEmpty(), qPrintable(script.report()));
}

// --- the avatar's menu parameters, with the same real guest -------------------------------------------------------

namespace {

// reads the avatar's menu and one parameter, then sets that parameter, and says how each went (a method a world's
// script may not call isn't among its object's members at all: the host leaves it out of the description)
const char* const PARAMETER_SCRIPT = R"(
    print("menu " + typeof MyAvatar.getAvatarMenu().parameters);
    print("read " + MyAvatar.getAvatarParameter("GestureLeft"));
    print("setter " + typeof MyAvatar.setAvatarParameter);
    try {
        print("set " + MyAvatar.setAvatarParameter("GestureLeft", 3));
    } catch (e) {
        print("refused: " + e.message);
    }
    // the host by name: another object's method of that name, called on MyAvatar
    try {
        print("by name " + About.setAvatarParameter.call(MyAvatar, "GestureLeft", 3));
    } catch (e) {
        print("by name refused: " + e.message);
    }
    Script.stop();
)";

// runs the parameter script to its end with the stand-ins as its MyAvatar and About; the reads must have gone through,
// and nothing may land on About itself
void runParameterScript(RunningScript& script, MyAvatar& avatar, AboutUtil& about) {
    script.engine->registerGlobalObject("MyAvatar", &avatar);
    script.engine->registerGlobalObject("About", &about);
    script.engine->runInThread();
    QTRY_VERIFY2_WITH_TIMEOUT(script.isDone(), qPrintable(script.report()), SCRIPT_WAIT_MS);
    script.engine->waitTillDoneRunning();
    QVERIFY2(script.hasLine("menu object"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("read 2"), qPrintable(script.report()));
    QCOMPARE(about.calls(), 0);
}

QString byNameRefusal() {
    return "by name refused: " + ScriptApiPolicy::refusalLine("MyAvatar", "setAvatarParameter");
}

} // namespace

// The visitor's own script (no world): it sets the parameter, directly and by name.
void ScriptStopTests::testTheVisitorsScriptSetsAvatarParameters() {
    MyAvatar avatar;
    AboutUtil about;   // both outlive the script's engine
    RunningScript script(PARAMETER_SCRIPT);
    runParameterScript(script, avatar, about);
    if (QTest::currentTestFailed()) {
        return;
    }
    QCOMPARE(avatar.sets(), 2);
    QVERIFY2(script.hasLine("setter function"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("set true"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("by name true"), qPrintable(script.report()));
}

// The worn avatar's own script: an engine of the AVATAR type, run as a world (as ScriptEngines::loadAvatarScript makes
// it) sets its avatar's parameter, as an imported avatar's gesture script does.
void ScriptStopTests::testTheWornAvatarsScriptSetsAvatarParameters() {
    MyAvatar avatar;
    AboutUtil about;   // both outlive the script's engine
    RunningScript script(PARAMETER_SCRIPT);
    script.engine->setType(ScriptEngine::Type::AVATAR);
    script.engine->setWorldId(ScriptCaller::newWorld());
    runParameterScript(script, avatar, about);
    if (QTest::currentTestFailed()) {
        return;
    }
    QCOMPARE(avatar.sets(), 2);
    QVERIFY2(script.hasLine("setter function"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("set true"), qPrintable(script.report()));
    QVERIFY2(script.hasLine("by name true"), qPrintable(script.report()));
}

// A world's entity script: the setter isn't there, a call by name gets the host's refusal, nothing reaches the avatar;
// the reads stay.
void ScriptStopTests::testAWorldsEntityScriptCantSetAvatarParameters() {
    MyAvatar avatar;
    AboutUtil about;   // both outlive the script's engine
    RunningScript script(new WasmScriptEngine(ScriptEngine::ENTITY_CLIENT_SCRIPT, PARAMETER_SCRIPT, "about:parameter-test"));
    script.engine->setWorldId(ScriptCaller::newWorld());
    runParameterScript(script, avatar, about);
    if (QTest::currentTestFailed()) {
        return;
    }
    QCOMPARE(avatar.sets(), 0);
    QVERIFY2(script.hasLine("setter undefined"), qPrintable(script.report()));
    QVERIFY2(!script.hasLine("set true"), qPrintable(script.report()));
    QCOMPARE(script.lines().filter(byNameRefusal()).size(), 1);
}

// Any other client engine run as a world (not the worn avatar's: Make's link is one) is refused as a world's script is.
void ScriptStopTests::testAnotherEngineOfAWorldCantSetAvatarParameters() {
    MyAvatar avatar;
    AboutUtil about;   // both outlive the script's engine
    RunningScript script(PARAMETER_SCRIPT);
    script.engine->setWorldId(ScriptCaller::newWorld());
    QVERIFY(script.engine->getType() != ScriptEngine::Type::AVATAR);
    runParameterScript(script, avatar, about);
    if (QTest::currentTestFailed()) {
        return;
    }
    QCOMPARE(avatar.sets(), 0);
    QVERIFY2(script.hasLine("setter undefined"), qPrintable(script.report()));
    QVERIFY2(!script.hasLine("set true"), qPrintable(script.report()));
    QCOMPARE(script.lines().filter(byNameRefusal()).size(), 1);
}

// The engine's gate is made as it starts running and reads its type then, so the app types an avatar's engine before
// that: ScriptEngines::loadAvatarScript's engine is already AVATAR, with its world, when it is launched (the
// initializers run just before its thread starts).
void ScriptStopTests::testAnAvatarScriptsEngineIsTypedBeforeItRuns() {
    struct Seen {
        std::atomic<int> launches { 0 };
        std::atomic<bool> avatarType { false };
        std::atomic<bool> running { true };
    };
    auto seen = std::make_shared<Seen>();
    const int world = ScriptCaller::newWorld();
    auto scriptEngines = DependencyManager::get<ScriptEngines>();
    // stays registered for later engines: it looks only at this test's world
    scriptEngines->registerScriptInitializer([seen, world](ScriptEnginePointer engine) {
        if (engine->getWorldId() == world) {
            ++seen->launches;
            seen->avatarType = engine->getType() == ScriptEngine::Type::AVATAR;
            seen->running = engine->isRunning();
        }
    });
    // no address: nothing to fetch, so it is launched at once
    ScriptEnginePointer engine = scriptEngines->loadAvatarScript(QUrl(), world);
    QVERIFY(engine);
    QCOMPARE(seen->launches.load(), 1);
    QVERIFY(seen->avatarType);
    QVERIFY(!seen->running);
    QCOMPARE(engine->getType(), ScriptEngine::Type::AVATAR);
    QCOMPARE(engine->getWorldId(), world);
    stopFromAnotherThread(engine.data());
    engine->waitTillDoneRunning();
}
