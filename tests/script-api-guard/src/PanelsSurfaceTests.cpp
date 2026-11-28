//
//  PanelsSurfaceTests.cpp
//  tests/script-api-guard/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PanelsSurfaceTests.h"

#include <QtCore/QFile>
#include <QtCore/QRegularExpression>

#include <AddressManager.h>
#include <DependencyManager.h>
#include <NodeList.h>
#include <RefusedGlobal.h>
#include <ResourceManager.h>
#include <ScriptApiPolicy.h>
#include <ScriptCaller.h>
#include <WasmScriptEngine.h>

QTEST_GUILESS_MAIN(PanelsSurfaceTests)

namespace {

// an engine with its context's globals registered as before a script starts (no script runs here); given a world id
// first when its maker would (EngineGlobalsTests' way)
class GlobalsEngine : public WasmScriptEngine {
public:
    explicit GlobalsEngine(Context context, int world = 0) : WasmScriptEngine(context, NO_SCRIPT, "about:globals") {
        setWorldId(world);
        registerEngineGlobals();
    }
};

QString repoFile(const char* fromSourceFolder) {
    QFile file(QString(DARKRIDE_SOURCE_DIR) + "/" + fromSourceFolder);
    return file.open(QFile::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// the quoted names in a `const QSet<...> NAME { ... };` list of a source text
QStringList listedNames(const QString& source, const QString& listName) {
    QStringList result;
    const int begin = source.indexOf(QRegularExpression("const QSet<[^>]+> " + listName + " \\{"));
    const int end = begin < 0 ? -1 : source.indexOf("};", begin);
    if (end < 0) {
        return result;
    }
    auto found = QRegularExpression("\"([^\"]+)\"").globalMatch(source.mid(begin, end - begin));
    while (found.hasNext()) {
        result << found.next().captured(1);
    }
    return result;
}

// Every member of a class's header text that a script can reach through Qt's meta-object: Q_INVOKABLE functions,
// Q_PROPERTY names, and every function declared under a signals or a slots heading. Each as "kind name", sorted.
QStringList scriptFacingMembers(const QString& header) {
    QStringList result;
    const QRegularExpression section("^\\s*(public|protected|private)?\\s*(slots|signals|Q_SLOTS|Q_SIGNALS)?\\s*:\\s*(//.*)?$");
    const QRegularExpression invokable("\\bQ_INVOKABLE\\b[^(;]*?(\\w+)\\s*\\(");
    const QRegularExpression property("\\bQ_PROPERTY\\s*\\(\\s*[\\w:<>*&, ]+?\\s+\\**(\\w+)\\s+(READ|MEMBER)\\b");
    const QRegularExpression function("^\\s*[\\w:<>*&, ]+?[\\s*&](\\w+)\\s*\\(");
    QString kind;   // "signal" or "slot" while under such a heading
    for (QString line : header.split('\n')) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith('*') || trimmed.startsWith("/*")) {
            continue;   // a comment block's line (its words can look like a declaration)
        }
        const int comment = line.indexOf("//");
        const QString code = comment < 0 ? line : line.left(comment);
        auto heading = section.match(line);
        if (heading.hasMatch() && !(heading.captured(1).isEmpty() && heading.captured(2).isEmpty())) {
            const QString word = heading.captured(2);
            kind = word.contains("ignal", Qt::CaseInsensitive) ? "signal" : word.isEmpty() ? QString() : "slot";
            continue;
        }
        auto match = invokable.match(code);
        if (match.hasMatch()) {
            result << "invokable " + match.captured(1);
            continue;
        }
        match = property.match(code);
        if (match.hasMatch()) {
            result << "property " + match.captured(1);
            continue;
        }
        if (!kind.isEmpty()) {
            match = function.match(code);
            if (match.hasMatch()) {
                result << kind + " " + match.captured(1);
            }
        }
    }
    result.sort();
    return result;
}

} // namespace

void PanelsSurfaceTests::initTestCase() {
    DependencyManager::set<ResourceManager>(false);
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
}

// Whatever the app's Panels object holds, a world's scripts (a world's entity scripts, an avatar's scripts) get a
// stand-in under its name that has none of it. The control: the visitor's own engine gets the object itself, with
// the members.
void PanelsSurfaceTests::testAWorldGetsAPanelsWithNoMembers() {
    PanelsStandIn panels;
    QVERIFY(panels.metaObject()->indexOfMethod("appButtons()") >= 0);
    QVERIFY(panels.metaObject()->indexOfMethod("pressAppButton(QString)") >= 0);

    GlobalsEngine visitor(ScriptEngine::CLIENT_SCRIPT);
    GlobalsEngine avatar(ScriptEngine::CLIENT_SCRIPT, ScriptCaller::newWorld());
    GlobalsEngine entities(ScriptEngine::ENTITY_CLIENT_SCRIPT, ScriptCaller::newWorld());
    for (GlobalsEngine* engine : { &visitor, &avatar, &entities }) {
        engine->registerGlobalObject("Panels", &panels);
    }
    QCOMPARE(visitor.registeredGlobalClass("Panels"), QString("PanelsStandIn"));   // the control
    QCOMPARE(avatar.registeredGlobalClass("Panels"), QString("RefusedGlobal"));
    QCOMPARE(entities.registeredGlobalClass("Panels"), QString("RefusedGlobal"));
    // and the stand-in's class has neither member, nor any other invokable of its own
    const QMetaObject& refused = RefusedGlobal::staticMetaObject;
    QCOMPARE(refused.indexOfMethod("appButtons()"), -1);
    QCOMPARE(refused.indexOfMethod("pressAppButton(QString)"), -1);
    QCOMPARE(refused.methodCount(), QObject::staticMetaObject.methodCount());
}

// Panels, and the objects the app puts on the VR screen's own items, are on neither list of what a world may have.
// The control: names that are on each list are found by the same reads.
void PanelsSurfaceTests::testPanelsAndTheScreensObjectsAreOnNoWorldList() {
    QVERIFY(ScriptApiPolicy::allowsGlobal("Entities"));   // the control
    QVERIFY(!ScriptApiPolicy::allowsGlobal("Panels"));

    const QString policy = repoFile("libraries/script-engine/src/ScriptApiPolicy.cpp");
    QVERIFY2(!policy.isEmpty(), "ScriptApiPolicy.cpp not read from " DARKRIDE_SOURCE_DIR);
    const QStringList globals = listedNames(policy, "ALLOWED_GLOBALS");
    const QStringList classes = listedNames(policy, "ALLOWED_CLASSES");
    QVERIFY(globals.contains("Entities"));   // the controls: the lists were found and read
    QVERIFY(classes.contains("TabletProxy"));
    for (const char* name : { "Panels", "ScreenHome", "ScreenSlotHook", "ScreenKeysHook" }) {
        QVERIFY2(!globals.contains(name), name);
        QVERIFY2(!classes.contains(name), name);
    }
}

// The reader below finds each kind of script-facing member in a sample (so the fixed-list row can fail).
void PanelsSurfaceTests::testTheMemberReaderFindsEveryKind() {
    const QString sample =
        "class Sample : public QObject {\n"
        "    Q_OBJECT\n"
        "    Q_PROPERTY(QVariantList buttons READ buttons NOTIFY buttonsChanged)\n"
        "public:\n"
        "    Q_INVOKABLE QVariantList appButtons() const;\n"
        "    Q_INVOKABLE void pressAppButton(const QString& uuid);   // a comment (with brackets)\n"
        "    /**jsdoc\n"
        "     * Triggered however that happened (its close box).\n"
        "     */\n"
        "    void plain();\n"
        "public slots:\n"
        "    void pressed(int key);\n"
        "signals:\n"
        "    void buttonsChanged();\n"
        "private:\n"
        "    void hidden();\n"
        "    Q_INVOKABLE void wired();\n"
        "};\n";
    QCOMPARE(scriptFacingMembers(sample), QStringList({ "invokable appButtons", "invokable pressAppButton",
        "invokable wired", "property buttons", "signal buttonsChanged", "slot pressed" }));
}

// Every member of Panels a script can reach, against a fixed list. A new one fails here until this list is changed
// on purpose, after security's read: Panels is a global of every client script engine (the visitor's running
// scripts, network-loaded ones included). The VR screen's Home keeps its list and its presses off it (ui/ScreenHome).
void PanelsSurfaceTests::testPanelsScriptFacingMembersAreTheFixedList() {
    const QString header = repoFile("interface/src/ui/Panels.h");
    QVERIFY2(!header.isEmpty(), "Panels.h not read from " DARKRIDE_SOURCE_DIR);
    QStringList expected {
        "invokable names", "invokable isOpen", "invokable open", "invokable close", "invokable toggle",
        "invokable showProfile", "invokable showHome", "invokable aiMark", "invokable isScreenUp",
        "invokable screenSlotReady", "invokable screenSlotSize",
        // connected by QML's notify signal; does nothing but read the tablet window's own state
        "invokable tabletWindowShownChanged",
        // test builds only (each checks its environment switch)
        "invokable testClosePage", "invokable testHideScreenSlots", "invokable testReleaseScreenSlots",
        "invokable testSetScreenState", "invokable testScreenDialog",
        "signal openChanged", "signal restored", "signal screenSlotSizeChanged", "signal screenStateChanged",
        "signal screenSlotFilled",
    };
    expected.sort();
    QCOMPARE(scriptFacingMembers(header), expected);
}
