//
//  ScreenKeysLineTests.cpp
//  tests/vr-screen-keys/src
//
//  The keyboard panel's line in a headset ("Typing in People", "Typing your answer to this world", "Typing in a
//  script's page") comes from ScreenKeysLine (interface/src/ui/ScreenKeysLine.h); VrScreen::describeKeys reads the
//  field the typing is delivered to and hands its hints, its items and its slot to it.
//
//  WHAT THE ROWS SHOW: every field of the line counts when a key checks the line still names its target; a field's
//  hints say password, numbers and several lines (a QML password box's and text area's own hints included); a box in
//  the overlay is never said as Darkride's own: under a world's dialog (a string mark, not empty; Explore's object
//  "world" never counts) the world's words, under a window showing a world's page a page in this world, otherwise a
//  script's page, the nearest saying, along the items it is drawn in; a slot says, in order, a world's prompt over the
//  middle (never the world's name), a world's page in the tablet's tab, a script's page, our own name for the page in
//  front, "this panel"; a slot made in QML with its tabs set from C++ as Panels sets them is read right.
//  WHAT THEY DO NOT SHOW: where the typing is delivered (KeyboardFocus::typingTarget and deliverTo, the app's), a
//  key dropped when the line changes under it, or the words the keyboard's page shows for a line (ScreenKeys.qml):
//  those are headset rows. The slot here is a stand-in with ScreenSlot.qml's declarations; the last row checks the
//  real one has them.
//
//  No window opens and nothing is drawn (the offscreen platform; items are made, never shown): no GPU.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ScreenKeysLineTests.h"

#include <functional>
#include <memory>
#include <vector>

#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtGui/QGuiApplication>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtTest/QtTest>

#include <ScreenKeysLine.h>

using ScreenKeysLine::Line;
using ScreenKeysLine::Slot;

namespace {

QString repoFile(const char* fromSourceFolder) {
    QFile file(QString(DARKRIDE_SOURCE_DIR) + "/" + fromSourceFolder);
    return file.open(QFile::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

Line overlayLine(QQuickItem* field, int hints = 0) {
    Line line = ScreenKeysLine::forField(hints);
    ScreenKeysLine::describeOverlay(line, field);
    return line;
}

Line slotLine(const Slot& slot, int hints = 0) {
    Line line = ScreenKeysLine::forField(hints);
    ScreenKeysLine::describeSlot(line, slot);
    return line;
}

// "Typing in a page in this world": a box, and no name of any kind
bool saysAWorldsPage(const Line& line) {
    return line.hasBox && !line.worldDialog && !line.scriptPage && line.panelName.isEmpty() && line.scriptName.isEmpty();
}

// "Typing in a script's page", with no name of ours
bool saysAScriptsPage(const Line& line) {
    return line.hasBox && line.scriptPage && !line.worldDialog && line.panelName.isEmpty();
}

// "Typing your answer to this world": no name at all, the world's least of all
bool saysTheWorldsWords(const Line& line) {
    return line.hasBox && line.worldDialog && !line.scriptPage && line.panelName.isEmpty() && line.scriptName.isEmpty();
}

// "Typing in <name>": one of ours
bool saysOurPanel(const Line& line, const QString& name) {
    return line.hasBox && !line.worldDialog && !line.scriptPage && line.panelName == name && line.scriptName.isEmpty();
}

Slot middle(const QStringList& tabs, const QString& pageName = QString()) {
    Slot slot;
    slot.middle = true;
    slot.tabs = tabs;
    slot.homeInFront = !tabs.isEmpty() && tabs.last() == "Home";
    slot.pageName = pageName;
    return slot;
}

// ScreenSlot.qml's declarations that the line reads, word for word (the last row checks the real file has them)
const char* SLOT_QML = R"(
import QtQuick 2.0
Item {
    property string slot: ""
    property var tabs: []   // the middle slot's panels, the one in front last (Panels sets it)
    property bool dialogOnly: false
    readonly property bool hasTabs: slot === "middle" && !dialogOnly
    readonly property bool homeInFront: hasTabs && tabs.length > 0 && tabs[tabs.length - 1] === "Home"
    property bool passwordField: false
    property bool punctuationMode: false
    property bool pageFromWorld: false
    property string pageName: ""
    property string pageScript: ""
    property string pageWorld: ""
}
)";

std::unique_ptr<QQuickItem> makeQml(QQmlEngine& engine, const QByteArray& qml) {
    QQmlComponent component(&engine);
    component.setData(qml, QUrl("qrc:/vr-screen-keys-test.qml"));
    std::unique_ptr<QQuickItem> root(qobject_cast<QQuickItem*>(component.create()));
    if (!root) {
        qWarning() << component.errorString();
    }
    return root;
}

QQuickItem* fieldOf(QQuickItem* root) {
    return root ? root->findChild<QQuickItem*>("field") : nullptr;
}

}  // namespace

void ScreenKeysLineTests::testTheLineComparesEveryField() {
    // The line has eight fields, and each one changed alone makes a different line: a key checks the whole line
    const QString header = repoFile("interface/src/ui/ScreenKeysLine.h");
    QVERIFY(!header.isEmpty());
    const int begin = header.indexOf("struct Line {");
    const int end = header.indexOf("bool operator==", begin);
    QVERIFY(begin >= 0 && end > begin);
    const QString fields = header.mid(begin, end - begin);
    int count = 0;
    for (auto it = QRegularExpression("\\n\\s+(bool|QString) \\w+( \\{ false \\})?;").globalMatch(fields); it.hasNext(); it.next()) {
        ++count;
    }
    QCOMPARE(count, 8);

    const QList<std::function<void(Line&)>> changes {
        [](Line& line) { line.hasBox = true; },
        [](Line& line) { line.password = true; },
        [](Line& line) { line.numbers = true; },
        [](Line& line) { line.multiLine = true; },
        [](Line& line) { line.worldDialog = true; },
        [](Line& line) { line.scriptPage = true; },
        [](Line& line) { line.panelName = "People"; },
        [](Line& line) { line.scriptName = "radio.js"; },
    };
    const Line before;
    QVERIFY(before == Line());
    QVERIFY(!(before != Line()));
    for (const auto& change : changes) {
        Line after;
        change(after);
        QVERIFY(after != before);
        QVERIFY(!(after == before));
        Line again;
        change(again);
        QVERIFY(after == again);
    }
    Line people;
    people.panelName = "People";
    Line explore;
    explore.panelName = "Explore";
    QVERIFY(people != explore);
}

void ScreenKeysLineTests::testAFieldsHintsSayItsKind() {
    const Line plain = ScreenKeysLine::forField(0);
    QVERIFY(plain.hasBox && !plain.password && !plain.numbers && !plain.multiLine);
    QVERIFY(!plain.worldDialog && !plain.scriptPage && plain.panelName.isEmpty() && plain.scriptName.isEmpty());

    QVERIFY(ScreenKeysLine::forField(Qt::ImhHiddenText).password);
    QVERIFY(!ScreenKeysLine::forField(Qt::ImhHiddenText).numbers);
    // sensitive data alone is a password too: all Qt 6's QML password box says, and a card number gets no words
    QVERIFY(ScreenKeysLine::forField(Qt::ImhSensitiveData).password);
    QVERIFY(ScreenKeysLine::forField(int(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase)).password);
    for (int numbers : { (int)Qt::ImhDigitsOnly, (int)Qt::ImhFormattedNumbersOnly, (int)Qt::ImhDialableCharactersOnly }) {
        QVERIFY(ScreenKeysLine::forField(numbers).numbers);
        QVERIFY(!ScreenKeysLine::forField(numbers).password);
    }
    QVERIFY(ScreenKeysLine::forField(Qt::ImhMultiLine).multiLine);
    // a PIN: hidden and numbers
    const Line pin = ScreenKeysLine::forField(int(Qt::ImhHiddenText | Qt::ImhDigitsOnly));
    QVERIFY(pin.password && pin.numbers);
    // an address or an email box is neither
    for (int other : { (int)Qt::ImhUrlCharactersOnly, (int)Qt::ImhEmailCharactersOnly, (int)Qt::ImhPreferLowercase,
                       (int)Qt::ImhNoAutoUppercase }) {
        QVERIFY(!ScreenKeysLine::forField(other).password);
        QVERIFY(!ScreenKeysLine::forField(other).numbers);
        QVERIFY(!ScreenKeysLine::forField(other).multiLine);
    }

    // QML's own boxes say their kind through their hints: a password box, a number box, a text area
    QQmlEngine engine;
    const auto root = makeQml(engine, R"(
import QtQuick 2.0
Item {
    TextInput { objectName: "plain" }
    TextInput { objectName: "password"; echoMode: TextInput.Password }
    TextInput { objectName: "passwordOnEdit"; echoMode: TextInput.PasswordEchoOnEdit }
    TextInput { objectName: "noEcho"; echoMode: TextInput.NoEcho }
    TextInput { objectName: "number"; inputMethodHints: Qt.ImhDigitsOnly }
    TextEdit { objectName: "area" }
}
)");
    QVERIFY(root);
    auto hintsOf = [&](const char* name) {
        QQuickItem* item = root->findChild<QQuickItem*>(name);
        return item ? item->inputMethodQuery(Qt::ImHints).toInt() : -1;
    };
    QVERIFY(hintsOf("plain") >= 0 && hintsOf("password") >= 0 && hintsOf("number") >= 0 && hintsOf("area") >= 0);
    QVERIFY(!ScreenKeysLine::forField(hintsOf("plain")).password);
    // Qt 6 takes hidden text off a password echo box's hints and leaves sensitive data: said as a password on both Qts
    qInfo() << "a QML password box's hints:" << Qt::InputMethodHints(hintsOf("password"));
    QVERIFY(ScreenKeysLine::forField(hintsOf("password")).password);
    QVERIFY(ScreenKeysLine::forField(hintsOf("passwordOnEdit")).password);
    QVERIFY(ScreenKeysLine::forField(hintsOf("noEcho")).password);
    QVERIFY(ScreenKeysLine::forField(hintsOf("number")).numbers);
    QVERIFY(ScreenKeysLine::forField(hintsOf("area")).multiLine);
    QVERIFY(!ScreenKeysLine::forField(hintsOf("plain")).multiLine);
}

void ScreenKeysLineTests::testTheSameFieldTurningIntoAPasswordBoxChangesTheLine() {
    // the same box, the same page: its hints turn to hidden text between two keys, and the line differs
    const Slot people = middle({ "Home", "People" }, "People");
    QVERIFY(slotLine(people, 0) != slotLine(people, Qt::ImhHiddenText));
    QVERIFY(slotLine(people, Qt::ImhHiddenText).password);
    // or its slot says so (the box said passwordField as it took the keyboard)
    Slot hidden = people;
    hidden.passwordField = true;
    QVERIFY(slotLine(people) != slotLine(hidden));
    // a box in the overlay: the same tree, its hints turn
    QQuickItem window;
    QQuickItem field(&window);
    field.setParentItem(&window);
    QVERIFY(overlayLine(&field, 0) != overlayLine(&field, Qt::ImhHiddenText));
    // a page in this world: Keyboard.password turns
    Line page = ScreenKeysLine::forField(0);
    Line pagePassword = page;
    ScreenKeysLine::describeWorldPage(page, false);
    ScreenKeysLine::describeWorldPage(pagePassword, true);
    QVERIFY(page != pagePassword);
}

void ScreenKeysLineTests::testAnOverlayFieldIsNeverOurs() {
    // a box alone, and a box in a plain window in the overlay: a script's page, never "this panel" or any name of ours
    QQuickItem lone;
    QVERIFY(saysAScriptsPage(overlayLine(&lone)));
    QQuickItem overlayRoot;
    QQuickItem window(&overlayRoot);
    window.setParentItem(&overlayRoot);
    QQuickItem field(&window);
    field.setParentItem(&window);
    const Line line = overlayLine(&field);
    QVERIFY(saysAScriptsPage(line));
    QVERIFY(line.panelName != ScreenKeysLine::THIS_PANEL);
    QVERIFY(line.scriptName.isEmpty());
    // a window with a name of ours on it doesn't make it ours: the overlay walk reads no names
    window.setProperty("pageName", "People");
    window.setProperty("panelName", "People");
    QVERIFY(saysAScriptsPage(overlayLine(&field)));
    // a password box there is still a script's page, said as a password
    const Line hidden = overlayLine(&field, Qt::ImhHiddenText);
    QVERIFY(saysAScriptsPage(hidden) && hidden.password);
}

void ScreenKeysLineTests::testAWorldsMarkIsAStringThatIsntEmpty() {
    QObject item;
    QVERIFY(!ScreenKeysLine::hasWorldMark(&item));   // no "world" at all
    item.setProperty("world", QString("Port Amarelle"));
    QVERIFY(ScreenKeysLine::hasWorldMark(&item));
    item.setProperty("world", QString());   // the app's own dialog
    QVERIFY(!ScreenKeysLine::hasWorldMark(&item));
    QObject card;
    item.setProperty("world", QVariant::fromValue(&card));   // Explore's card holds a world as an object
    QVERIFY(!ScreenKeysLine::hasWorldMark(&item));
    item.setProperty("world", QVariantMap { { "name", "Port Amarelle" } });
    QVERIFY(!ScreenKeysLine::hasWorldMark(&item));
    item.setProperty("world", 1);
    QVERIFY(!ScreenKeysLine::hasWorldMark(&item));
    item.setProperty("world", true);
    QVERIFY(!ScreenKeysLine::hasWorldMark(&item));
    item.setProperty("world", QByteArray("Port Amarelle"));
    QVERIFY(!ScreenKeysLine::hasWorldMark(&item));

    // a box under a world's dialog: the world's words, a password one too
    QQuickItem dialog;
    dialog.setProperty("world", QString("Port Amarelle"));
    QQuickItem field(&dialog);
    field.setParentItem(&dialog);
    QVERIFY(saysTheWorldsWords(overlayLine(&field)));
    QVERIFY(overlayLine(&field, Qt::ImhHiddenText).password);
    // the mark on the box itself counts
    QQuickItem markedField;
    markedField.setProperty("world", QString("Port Amarelle"));
    QVERIFY(saysTheWorldsWords(overlayLine(&markedField)));
    // an Explore card's object "world" over a box: a script's page
    QQuickItem cardItem;
    cardItem.setProperty("world", QVariant::fromValue(&card));
    QQuickItem cardField(&cardItem);
    cardField.setParentItem(&cardItem);
    QVERIFY(saysAScriptsPage(overlayLine(&cardField)));
}

void ScreenKeysLineTests::testAWindowShowingAWorldsPage() {
    WorldPageWindow worldsPage(true);
    QQuickItem field(&worldsPage);
    field.setParentItem(&worldsPage);
    QVERIFY(ScreenKeysLine::showsWorldPage(&worldsPage));
    QVERIFY(saysAWorldsPage(overlayLine(&field)));

    WorldPageWindow ownPage(false);
    QQuickItem ownField(&ownPage);
    ownField.setParentItem(&ownPage);
    QVERIFY(!ScreenKeysLine::showsWorldPage(&ownPage));
    QVERIFY(saysAScriptsPage(overlayLine(&ownField)));

    // an item with no showsWorldPage() at all
    QQuickItem plain;
    QVERIFY(!ScreenKeysLine::showsWorldPage(&plain));

    // a window answering in another type (a typed QML function, a C++ bool): the walk may or may not take its answer,
    // but the box is never said as ours either way (Qt 5 and Qt 6 may differ: the row says which it was)
    TypedAnswerWindow typed;
    QQuickItem typedField(&typed);
    typedField.setParentItem(&typed);
    const Line typedLine = overlayLine(&typedField);
    QVERIFY(saysAWorldsPage(typedLine) || saysAScriptsPage(typedLine));
    qInfo() << "a bool-typed showsWorldPage() answer is" << (saysAWorldsPage(typedLine) ? "taken" : "not taken");
}

void ScreenKeysLineTests::testTheNearestMarkOrWindowSays() {
    // a world's dialog inside a window showing a world's page: the dialog is nearer, the world's words
    {
        WorldPageWindow window(true);
        QQuickItem dialog(&window);
        dialog.setParentItem(&window);
        dialog.setProperty("world", QString("Port Amarelle"));
        QQuickItem field(&dialog);
        field.setParentItem(&dialog);
        QVERIFY(saysTheWorldsWords(overlayLine(&field)));
    }
    // a window showing a world's page inside a world's dialog: the window is nearer, a page in this world
    {
        QQuickItem dialog;
        dialog.setProperty("world", QString("Port Amarelle"));
        WorldPageWindow window(true, &dialog);
        window.setParentItem(&dialog);
        QQuickItem field(&window);
        field.setParentItem(&window);
        QVERIFY(saysAWorldsPage(overlayLine(&field)));
    }
    // a window showing our own page doesn't stop the walk: the world's dialog above it still says
    {
        QQuickItem dialog;
        dialog.setProperty("world", QString("Port Amarelle"));
        WorldPageWindow window(false, &dialog);
        window.setParentItem(&dialog);
        QQuickItem field(&window);
        field.setParentItem(&window);
        QVERIFY(saysTheWorldsWords(overlayLine(&field)));
    }
    // an app's own dialog (empty mark) doesn't stop it either
    {
        WorldPageWindow window(true);
        QQuickItem dialog(&window);
        dialog.setParentItem(&window);
        dialog.setProperty("world", QString());
        QQuickItem field(&dialog);
        field.setParentItem(&dialog);
        QVERIFY(saysAWorldsPage(overlayLine(&field)));
    }
}

void ScreenKeysLineTests::testTheWalkFollowsTheItemsItIsDrawnIn() {
    // the walk reads the items a box is drawn in (parentItem), not who owns it (QObject's parent)
    QQuickItem marked;
    marked.setProperty("world", QString("Port Amarelle"));
    QQuickItem plain;
    {
        QQuickItem field(&marked);   // owned by the marked dialog, drawn in a plain item
        field.setParentItem(&plain);
        QVERIFY(saysAScriptsPage(overlayLine(&field)));
    }
    {
        QQuickItem field(&plain);   // owned by a plain item, drawn in the marked dialog
        field.setParentItem(&marked);
        QVERIFY(saysTheWorldsWords(overlayLine(&field)));
    }
    // several items deep
    QQuickItem* parent = &marked;
    std::vector<std::unique_ptr<QQuickItem>> chain;
    for (int i = 0; i < 6; ++i) {
        chain.emplace_back(new QQuickItem());
        chain.back()->setParentItem(parent);
        parent = chain.back().get();
    }
    QVERIFY(saysTheWorldsWords(overlayLine(parent)));
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        it->reset();   // the deepest first
    }
}

void ScreenKeysLineTests::testOverlayTreesMadeInQml() {
    // the marks and windows as the app's QML declares them: WorldDialogs' string mark, Explore's object, WindowRoot's
    // untyped showsWorldPage()
    QQmlEngine engine;
    struct Case {
        const char* what;
        QByteArray qml;
        std::function<bool(const Line&)> says;
    };
    const QList<Case> cases {
        { "a world's dialog", R"(import QtQuick 2.0
Item { property string world: "Port Amarelle"; Item { Item { objectName: "field" } } })", saysTheWorldsWords },
        { "the app's own dialog", R"(import QtQuick 2.0
Item { property string world: ""; Item { objectName: "field" } })", saysAScriptsPage },
        { "a card holding a world", R"(import QtQuick 2.0
Item { property var world: ({ name: "Port Amarelle" }); Item { objectName: "field" } })", saysAScriptsPage },
        { "an object world", R"(import QtQuick 2.0
Item { property QtObject world: QtObject {}; Item { objectName: "field" } })", saysAScriptsPage },
        { "a window showing a world's page", R"(import QtQuick 2.0
Item { function showsWorldPage() { return !!(true); } Item { Item { objectName: "field" } } })", saysAWorldsPage },
        { "a window showing its own page", R"(import QtQuick 2.0
Item { function showsWorldPage() { return !!(null); } Item { objectName: "field" } })", saysAScriptsPage },
        { "a world's dialog in a window showing a world's page", R"(import QtQuick 2.0
Item { function showsWorldPage() { return true; }
       Item { property string world: "Port Amarelle"; Item { objectName: "field" } } })", saysTheWorldsWords },
        { "a window showing a world's page in a world's dialog", R"(import QtQuick 2.0
Item { property string world: "Port Amarelle"
       Item { function showsWorldPage() { return true; } Item { objectName: "field" } } })", saysAWorldsPage },
        { "a plain window", R"(import QtQuick 2.0
Item { Item { TextInput { objectName: "field" } } })", saysAScriptsPage },
    };
    for (const Case& c : cases) {
        const auto root = makeQml(engine, c.qml);
        QQuickItem* field = fieldOf(root.get());
        QVERIFY2(field, c.what);
        const Line line = overlayLine(field, field->inputMethodQuery(Qt::ImHints).toInt());
        QVERIFY2(c.says(line), c.what);
    }
}

void ScreenKeysLineTests::testAPageInThisWorld() {
    Line line = ScreenKeysLine::forField(0);
    ScreenKeysLine::describeWorldPage(line, false);
    QVERIFY(saysAWorldsPage(line) && !line.password);
    Line keyboardSays = ScreenKeysLine::forField(0);
    ScreenKeysLine::describeWorldPage(keyboardSays, true);
    QVERIFY(saysAWorldsPage(keyboardSays) && keyboardSays.password);
    // the box's own hidden text is never undone by Keyboard.password being false
    Line hidden = ScreenKeysLine::forField(Qt::ImhHiddenText);
    ScreenKeysLine::describeWorldPage(hidden, false);
    QVERIFY(hidden.password);
}

void ScreenKeysLineTests::testASlotIsReadFromItsProperties() {
    // an object with nothing set: nothing in front, not the middle
    QObject nothing;
    const Slot empty = ScreenKeysLine::slotOf(&nothing);
    QVERIFY(!empty.passwordField && !empty.punctuationMode && !empty.pageFromWorld && !empty.homeInFront && !empty.middle);
    QVERIFY(empty.pageWorld.isEmpty() && empty.pageName.isEmpty() && empty.pageScript.isEmpty() && empty.tabs.isEmpty());

    // a stand-in made in QML with ScreenSlot.qml's declarations, set from C++ as Panels and OffscreenQmlSurface set it
    QQmlEngine engine;
    const auto root = makeQml(engine, SLOT_QML);
    QVERIFY(root);
    root->setProperty("slot", QString("middle"));
    root->setProperty("tabs", QStringList { "People", "Home" });
    Slot slot = ScreenKeysLine::slotOf(root.get());
    QVERIFY(slot.middle);
    QCOMPARE(slot.tabs, QStringList({ "People", "Home" }));
    QVERIFY(slot.homeInFront);
    root->setProperty("tabs", QStringList { "Home", "Explore" });
    slot = ScreenKeysLine::slotOf(root.get());
    QCOMPARE(slot.tabs, QStringList({ "Home", "Explore" }));
    QVERIFY(!slot.homeInFront);
    QVERIFY(saysOurPanel(slotLine(slot), "Explore"));

    root->setProperty("passwordField", QVariant(true));
    root->setProperty("punctuationMode", QVariant(true));
    root->setProperty("pageName", QString("Explore"));
    root->setProperty("pageScript", QString("radio.js"));
    root->setProperty("pageWorld", QString("Port Amarelle"));
    root->setProperty("pageFromWorld", true);
    slot = ScreenKeysLine::slotOf(root.get());
    QVERIFY(slot.passwordField && slot.punctuationMode && slot.pageFromWorld);
    QCOMPARE(slot.pageName, QString("Explore"));
    QCOMPARE(slot.pageScript, QString("radio.js"));
    QCOMPARE(slot.pageWorld, QString("Port Amarelle"));

    // a side slot
    root->setProperty("slot", QString("left"));
    QVERIFY(!ScreenKeysLine::slotOf(root.get()).middle);
    QVERIFY(!ScreenKeysLine::slotOf(root.get()).homeInFront);

    // tabs set in QML itself (a JS array) read the same
    const auto literal = makeQml(engine, QByteArray(SLOT_QML).replace("property var tabs: []",
                                                                    "property var tabs: [\"People\", \"Radio\"]"));
    QVERIFY(literal);
    QCOMPARE(ScreenKeysLine::slotOf(literal.get()).tabs, QStringList({ "People", "Radio" }));
}

void ScreenKeysLineTests::testAWorldsPromptOverTheMiddleIsSaidAsTheWorlds() {
    // a world's prompt shows over People: the typing is the world's, whatever page is under it
    Slot slot = middle({ "Home", "People" }, "People");
    slot.pageWorld = "Port Amarelle";
    Line line = slotLine(slot);
    QVERIFY(saysTheWorldsWords(line));
    // the world's name is never in the line
    QVERIFY(!line.panelName.contains("Port") && !line.scriptName.contains("Port"));
    // over a script's page, over a world's page, over Home: the same
    slot.pageScript = "radio.js";
    QVERIFY(saysTheWorldsWords(slotLine(slot)));
    slot.pageFromWorld = true;
    QVERIFY(saysTheWorldsWords(slotLine(slot)));
    Slot home = middle({ "People", "Home" });
    home.pageWorld = "Port Amarelle";
    QVERIFY(saysTheWorldsWords(slotLine(home)));
    // a password the world asks for: still the world's words, said as a password
    const Line password = slotLine(slot, Qt::ImhHiddenText);
    QVERIFY(saysTheWorldsWords(password) && password.password);
}

void ScreenKeysLineTests::testAWorldsPageInTheTabletsTab() {
    Slot slot = middle({ "Home", "Tablet" }, "Tablet");
    slot.pageFromWorld = true;
    QVERIFY(saysAWorldsPage(slotLine(slot)));
    // a world's page is said as one even when a script's name is known for the tab
    slot.pageScript = "worldpage.js";
    QVERIFY(saysAWorldsPage(slotLine(slot)));
}

void ScreenKeysLineTests::testAScriptsPage() {
    // a script's page with its file name as Darkride writes it
    Slot slot = middle({ "Home", "Tablet" }, "Tablet");
    slot.pageScript = "radio.js";
    const Line named = slotLine(slot);
    QVERIFY(saysAScriptsPage(named));
    QCOMPARE(named.scriptName, QString("radio.js"));
    // the tablet's tab in front with no name for its script: a script's page, never "Tablet" or "this panel"
    const Line tablet = slotLine(middle({ "Home", "Tablet" }, "Tablet"));
    QVERIFY(saysAScriptsPage(tablet) && tablet.scriptName.isEmpty());
    const Line tabletByTab = slotLine(middle({ "Home", "Tablet" }));
    QVERIFY(saysAScriptsPage(tabletByTab) && tabletByTab.scriptName.isEmpty());
}

void ScreenKeysLineTests::testOurOwnPanelsNames() {
    QVERIFY(saysOurPanel(slotLine(middle({ "Home", "People" }, "People")), "People"));
    // Home in front with no page name
    QVERIFY(saysOurPanel(slotLine(middle({ "People", "Home" })), "Home"));
    // the middle's tab in front when the page has no name of its own
    QVERIFY(saysOurPanel(slotLine(middle({ "People", "Explore" })), "Explore"));
    // a page name wins over the tab
    QVERIFY(saysOurPanel(slotLine(middle({ "People", "Explore" }, "Settings")), "Settings"));
    // a side slot with no name, and the middle with nothing in it: "this panel"
    Slot side;
    side.tabs = QStringList { "Explore" };   // a side slot's tabs don't name it
    QVERIFY(saysOurPanel(slotLine(side), ScreenKeysLine::THIS_PANEL));
    QVERIFY(saysOurPanel(slotLine(middle({})), ScreenKeysLine::THIS_PANEL));
    Slot people;
    people.pageName = "People";
    QVERIFY(saysOurPanel(slotLine(people), "People"));
}

void ScreenKeysLineTests::testASlotsBoxSaysPasswordOrNumbers() {
    Slot slot = middle({ "Home", "Settings" }, "Settings");
    slot.passwordField = true;
    QVERIFY(slotLine(slot).password && saysOurPanel(slotLine(slot), "Settings"));
    slot.passwordField = false;
    slot.punctuationMode = true;
    QVERIFY(slotLine(slot).numbers && !slotLine(slot).password);
    // the box's own hints are never undone by the slot
    slot.punctuationMode = false;
    QVERIFY(slotLine(slot, Qt::ImhHiddenText).password);
    QVERIFY(slotLine(slot, Qt::ImhDigitsOnly).numbers);
}

void ScreenKeysLineTests::testTheLineChangesWhenWhatIsInFrontChanges() {
    const Slot people = middle({ "Home", "People" }, "People");
    const Slot explore = middle({ "Home", "Explore" }, "Explore");
    QVERIFY(slotLine(people) != slotLine(explore));
    // a world's prompt comes over People, then is answered
    Slot prompted = people;
    prompted.pageWorld = "Port Amarelle";
    QVERIFY(slotLine(people) != slotLine(prompted));
    prompted.pageWorld.clear();
    QVERIFY(slotLine(people) == slotLine(prompted));
    // the tablet's tab: the visitor's script's page, then a world's page in it
    Slot tablet = middle({ "Home", "Tablet" }, "Tablet");
    const Line script = slotLine(tablet);
    tablet.pageFromWorld = true;
    QVERIFY(script != slotLine(tablet));
    // two scripts' pages
    Slot a = middle({ "Tablet" }, "Tablet");
    a.pageScript = "a.js";
    Slot b = a;
    b.pageScript = "b.js";
    QVERIFY(slotLine(a) != slotLine(b));
}

void ScreenKeysLineTests::testVrScreenUsesTheseDecisions() {
    const QString screen = repoFile("interface/src/ui/VrScreen.cpp");
    const QString header = repoFile("interface/src/ui/VrScreen.h");
    QVERIFY(!screen.isEmpty() && !header.isEmpty());
    QCOMPARE(header.count("using KeysLine = ScreenKeysLine::Line;"), 1);
    QCOMPARE(screen.count("ScreenKeysLine::forField(field->inputMethodQuery(Qt::ImHints).toInt())"), 1);
    QCOMPARE(screen.count("ScreenKeysLine::describeOverlay(line, field)"), 1);
    QCOMPARE(screen.count("ScreenKeysLine::describeSlot(line, ScreenKeysLine::slotOf(slot))"), 1);
    QCOMPARE(screen.count("ScreenKeysLine::describeWorldPage(line, DependencyManager::get<Keyboard>()->isPassword())"), 1);
    // the decisions live in one place: VrScreen reads no mark, no page and no slot property for the line itself
    QCOMPARE(screen.count("property(\"world\")"), 0);
    QCOMPARE(screen.count("showsWorldPage"), 0);
    QCOMPARE(screen.count("property(\"pageWorld\")"), 0);
    QCOMPARE(screen.count("property(\"pageName\")"), 0);
    QCOMPARE(screen.count("property(\"passwordField\")"), 0);
    // each key compares the whole line, and the keyboard's page is told every field of it
    QCOMPARE(screen.count("describeKeys(now) == _keysLine"), 1);
    for (const char* field : { "hasBox", "password", "numbers", "multiLine", "worldDialog", "scriptPage", "panelName",
                               "scriptName" }) {
        QVERIFY2(screen.count(QString("keys->setProperty(\"%1\", _keysLine.%1)").arg(field)) == 1, field);
    }
}

void ScreenKeysLineTests::testTheSlotAndTheKeyboardHaveTheProperties() {
    const QString slot = repoFile("interface/resources/qml/darkride/ScreenSlot.qml");
    QVERIFY(!slot.isEmpty());
    for (const char* declaration : {
             "property string slot: \"\"",
             "property var tabs: []",
             "readonly property bool hasTabs: slot === \"middle\" && !dialogOnly",
             "readonly property bool homeInFront: hasTabs && tabs.length > 0 && tabs[tabs.length - 1] === \"Home\"",
             "property bool passwordField: false",
             "property bool punctuationMode: false",
             "property bool pageFromWorld: false",
             "property string pageName: \"\"",
             "property string pageScript: \"\"",
             "property string pageWorld: \"\"",
         }) {
        QVERIFY2(slot.contains(declaration), declaration);
        QVERIFY2(QString(SLOT_QML).contains(declaration), declaration);
    }
    const QString keys = repoFile("interface/resources/qml/darkride/ScreenKeys.qml");
    QVERIFY(!keys.isEmpty());
    for (const char* declaration : { "property bool hasBox:", "property bool worldDialog:", "property string panelName:",
                                     "property bool scriptPage:", "property string scriptName:", "property bool password:",
                                     "property bool numbers:", "property bool multiLine:" }) {
        QVERIFY2(keys.contains(declaration), declaration);
    }
}

// Qt's platform without a screen: a test on the shared Mac opens nothing and takes no focus.
int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    ScreenKeysLineTests tests;
    return QTest::qExec(&tests, argc, argv);
}
