//
//  ScreenPageNamesTests.cpp
//  tests/screen-page-names/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ScreenPageNamesTests.h"

#include <QtCore/QFile>

#include <ScreenPageNames.h>

QTEST_GUILESS_MAIN(ScreenPageNamesTests)

namespace {

const QStringList PANELS { "People", "Explore", "Settings", "Avatar", "Radio" };

QString repoFile(const char* fromSourceFolder) {
    QFile file(QString(DARKRIDE_SOURCE_DIR) + "/" + fromSourceFolder);
    return file.open(QFile::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

}

void ScreenPageNamesTests::testAPageNameIsOnlyOneOfTheAppsOwn() {
    QCOMPARE(ScreenPageNames::pageName("Explore", PANELS), QString("Explore"));
    QCOMPARE(ScreenPageNames::pageName("People", PANELS), QString("People"));
    QCOMPARE(ScreenPageNames::pageName("Home", PANELS), QString("Home"));
    QCOMPARE(ScreenPageNames::pageName("Tablet", PANELS), QString("Tablet"));
    // nothing in front, and anything that isn't the app's own name (a page's title, a site, another case): no name
    QCOMPARE(ScreenPageNames::pageName("", PANELS), QString());
    QCOMPARE(ScreenPageNames::pageName("Settings - sign in again", PANELS), QString());
    QCOMPARE(ScreenPageNames::pageName("example.com", PANELS), QString());
    QCOMPARE(ScreenPageNames::pageName("settings", PANELS), QString());
    QCOMPARE(ScreenPageNames::pageName("Chat", QStringList()), QString());
}

void ScreenPageNamesTests::testAWorldsTabletPageIsSaidAsAWorlds() {
    // the tablet's own QML reports a world's page as its own screen type
    QVERIFY(ScreenPageNames::tabletPageIsWorlds("WorldWeb"));
    QVERIFY(!ScreenPageNames::tabletPageIsWorlds("Web"));
    QVERIFY(!ScreenPageNames::tabletPageIsWorlds("QML"));
    QVERIFY(!ScreenPageNames::tabletPageIsWorlds("Home"));
    QVERIFY(!ScreenPageNames::tabletPageIsWorlds(""));
    // in front in the tablet's tab it is a world's page
    QVERIFY(ScreenPageNames::pageFromWorld("Tablet", ScreenPageNames::tabletPageIsWorlds("WorldWeb")));
    // the visitor's own script's page isn't
    QVERIFY(!ScreenPageNames::pageFromWorld("Tablet", ScreenPageNames::tabletPageIsWorlds("Web")));
    // behind another page, the page in front is the app's own, whatever the tablet holds
    QVERIFY(!ScreenPageNames::pageFromWorld("Explore", true));
    QVERIFY(!ScreenPageNames::pageFromWorld("Home", true));
    QVERIFY(!ScreenPageNames::pageFromWorld("", true));
}

void ScreenPageNamesTests::testAWorldsDialogOverTheMiddleIsSaidAsAWorlds() {
    using ScreenPageNames::Dialog;
    // a world's prompt showing over the middle: marked, whatever page is under it
    QCOMPARE(ScreenPageNames::dialogsWorld({ Dialog { true, "Port Amarelle" } }), QString("Port Amarelle"));
    // none, the app's own or the visitor's own dialog: not marked
    QCOMPARE(ScreenPageNames::dialogsWorld({}), QString());
    QCOMPARE(ScreenPageNames::dialogsWorld({ Dialog { true, "" } }), QString());
    // a world's dialog that is hidden (answered, on its way out) no longer takes the typing
    QCOMPARE(ScreenPageNames::dialogsWorld({ Dialog { false, "Port Amarelle" } }), QString());
    // the app's own dialog shown after a world's: the world's still shows, so the safe side holds
    QCOMPARE(ScreenPageNames::dialogsWorld({ Dialog { true, "Port Amarelle" }, Dialog { true, "" } }), QString("Port Amarelle"));
    // two worlds' dialogs (one left from the world before): the newest showing one
    QCOMPARE(ScreenPageNames::dialogsWorld({ Dialog { true, "A" }, Dialog { true, "B" } }), QString("B"));
    QCOMPARE(ScreenPageNames::dialogsWorld({ Dialog { true, "A" }, Dialog { false, "B" } }), QString("A"));
}

void ScreenPageNamesTests::testPanelsSetsTheSlotFromTheseDecisions() {
    const QString panels = repoFile("interface/src/ui/Panels.cpp");
    QVERIFY(!panels.isEmpty());
    // every pageName Panels gives a slot goes through the table check, or is the empty name at a close
    QCOMPARE(panels.count("setProperty(\"pageName\""), 3);
    QCOMPARE(panels.count("setProperty(\"pageName\", ScreenPageNames::pageName("), 2);
    QCOMPARE(panels.count("setProperty(\"pageName\", QString())"), 1);
    QCOMPARE(panels.count("setProperty(\"pageFromWorld\", ScreenPageNames::pageFromWorld(front, tabletPageIsWorlds))"), 1);
    QCOMPARE(panels.count("setProperty(\"pageFromWorld\""), 1);
    QCOMPARE(panels.count("tabletPageIsWorlds = ScreenPageNames::tabletPageIsWorlds(type.toString())"), 1);
    // the world's mark is read off the dialogs over the slot, as each is shown and as each goes
    QCOMPARE(panels.count("ScreenPageNames::dialogsWorld(dialogs)"), 1);
    QCOMPARE(panels.count("setProperty(\"pageWorld\""), 1);
    QVERIFY(panels.count("tellPageWorld(") >= 3);
}

void ScreenPageNamesTests::testTheSlotHasTheProperties() {
    const QString slot = repoFile("interface/resources/qml/darkride/ScreenSlot.qml");
    QVERIFY(!slot.isEmpty());
    QVERIFY(slot.contains("property string pageName: \"\""));
    QVERIFY(slot.contains("property string pageScript: \"\""));
    QVERIFY(slot.contains("property string pageWorld: \"\""));
    QVERIFY(slot.contains("property bool pageFromWorld: false"));
}
