//
//  ScriptStopTests.h
//  tests/script-api-guard
//
//  Created by scripting on 2026-11-05.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScriptStopTests_h
#define hifi_ScriptStopTests_h

#include <atomic>

#include <QtTest/QtTest>

/// A script stopped from another thread, as the app stops scripts at a quit and a reload: its scriptEnding handlers
/// run to their end with the host's answers reaching them, and only the deadline at a quit ends them early. A world
/// that was left runs nothing more. Also, with the same real guest: console.clear empties the Script Log for the
/// visitor's own script and is refused to a world's; the avatar's menu parameters are set only by the visitor's own
/// scripts and the worn avatar's own, and read by every script.
class ScriptStopTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testAStopLeavesRunningHandlersAlone();
    void testHandlersRunAfterAStopEndedACall();
    void testALeftWorldRunsNoHandlers();
    void testAScriptOfALeftWorldDoesntStart();
    void testAWornAvatarsModuleRunsOnlyWithTheSwitch();
    void testAScriptOfAWorldLeftWhileItWasMadeDoesntStart();
    void testAScriptOfAWorldLeftAsItsGuestStartsRunsNothing();
    void testALeftWorldGetsItsFileNameAndNoSource();
    void testALeftWorldMayAskForItsProgramAndNothingElseOfScript();
    void testALeftWorldHearsNoSignals();
    void testAnEndlessHandlerEndsAtTheDeadline();
    void testStuckHandlersShareOneDeadline();
    void testAnInterruptEndsALeftWorldsHandler();
    void testASignalHandlersCallFinishes();
    void testARunawaySignalHandlerEndsAfterTwoSeconds();
    void testATopLevelSpinEndsAfterTwoSeconds();
    void testATopLevelSpinOfALeftWorldEndsAtOnce();
    void testConsoleClearEmptiesTheScriptLog();
    void testAWorldsConsoleClearIsRefused();
    void testTheVisitorsScriptSetsAvatarParameters();
    void testTheWornAvatarsScriptSetsAvatarParameters();
    void testAWorldsEntityScriptCantSetAvatarParameters();
    void testAnotherEngineOfAWorldCantSetAvatarParameters();
    void testAnAvatarScriptsEngineIsTypedBeforeItRuns();
};

/// MyAvatar's avatar-menu members under its class name (the policy judges a class by its name; the test doesn't link
/// the app): counts the sets that reach it.
class MyAvatar : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE QVariantMap getAvatarMenu() const { return { { "parameters", QVariantList() } }; }
    Q_INVOKABLE bool setAvatarParameter(const QString& name, float value) {
        if (name == "GestureLeft" && value == 3.0f) {
            ++_sets;
        }
        return true;
    }
    Q_INVOKABLE float getAvatarParameter(const QString&) const { return 2.0f; }
    int sets() const { return _sets; }

private:
    std::atomic<int> _sets { 0 };
};

/// The app's About under its class name (a kept class with no method list; the test doesn't link the app) with a
/// method of the same name: a script can take that method and call it on MyAvatar, which reaches the host by name, as
/// a WebAssembly module's own call does. Counts the calls that land on itself (none should).
class AboutUtil : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE bool setAvatarParameter(const QString&, float) {
        ++_calls;
        return true;
    }
    int calls() const { return _calls; }

private:
    std::atomic<int> _calls { 0 };
};

/// A signal for a script to connect to: a call that reaches it through a connected signal, as Messages and Controller
/// events do, not through one of the engine's own calls.
class StopTestPoker : public QObject {
    Q_OBJECT
signals:
    void poked();
};

#endif // hifi_ScriptStopTests_h
