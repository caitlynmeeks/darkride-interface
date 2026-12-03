//
//  WalkThroughWallsTests.cpp
//  tests/walk-through-walls/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WalkThroughWallsTests.h"

#include <QtCore/QMap>
#include <QtCore/QSettings>
#include <QtCore/QVariant>
#include <QtTest/QtTest>
#include <QtWidgets/QApplication>
#include <QAction>   // Qt 6 keeps it in QtGui, Qt 5 in QtWidgets

#include <SavedNames.h>
#include <SettingHandle.h>
#include <SettingInterface.h>
#include <ui/Menu.h>

#include "ui/WalkThroughWallsItem.h"

namespace {

const QString NAVIGATE = QStringLiteral("Navigate");
// as interface/src/Menu.h names it (MenuOption::WalkThroughWalls), and the key the menus would keep its tick under
const QString ITEM = QStringLiteral("Walk Through Walls");
const QString ITEM_KEY = QStringLiteral("Navigate/Walk Through Walls");
// the control: a plain checkable item in the same menu, whose tick the menus do keep
const QString CONTROL = QStringLiteral("A Plain Tick");
const QString CONTROL_KEY = QStringLiteral("Navigate/A Plain Tick");
// where libraries/ui/src/ui/Menu.cpp keeps the record of the ticks it saved
const QString SAVED_TICKS_KEY = QStringLiteral("private/menuTicksSaved");

// One start's menus: a Navigate menu holding the item, made as the app makes it, and the control.
struct StartMenus {
    ui::Menu menu;
    QAction* item { nullptr };
    QAction* control { nullptr };
    int itemTriggered { 0 };
    int controlTriggered { 0 };

    explicit StartMenus(bool itemTicked = false) {
        MenuWrapper* navigate = menu.addMenu(NAVIGATE);
        item = walkthroughwalls::addItem(menu, navigate, ITEM, QKeySequence(), itemTicked,
                                         [this](bool) { ++itemTriggered; });
        control = menu.addCheckableActionToQMenuAndActionHash(navigate, CONTROL, [this](bool) { ++controlTriggered; });
    }
};

QMap<QString, QVariant> everythingStored() {
    Settings settings;
    QMap<QString, QVariant> stored;
    for (const QString& key : settings.allKeys()) {
        stored.insert(key, settings.value(key));
    }
    return stored;
}

bool recordNames(const QString& key) {
    return Setting::SavedNames::read(Settings().value(SAVED_TICKS_KEY)).names().contains(key, Qt::CaseInsensitive);
}

}  // namespace

// The settings go to a temporary folder of the test's own, under names that are not the app's. If that cannot be
// shown, no test writes anything.
void WalkThroughWallsTests::initTestCase() {
    QVERIFY(_settingsFolder.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("DarkrideTests"));
    QCoreApplication::setApplicationName(QStringLiteral("walk-through-walls-tests"));
    qunsetenv("XDG_CONFIG_HOME");
    qputenv("TIVOLI_APP_DATA_DIR", _settingsFolder.path().toLocal8Bit());
    Setting::init();
    const QString file = QSettings().fileName();
    _walled = file.startsWith(_settingsFolder.path());
    QVERIFY2(_walled, qPrintable(QStringLiteral("the settings file is outside the test's folder: ") + file));
}

void WalkThroughWallsTests::init() {
    QVERIFY(_walled);
    Settings settings;
    settings.remove(ITEM_KEY);
    settings.remove(CONTROL_KEY);
    settings.remove(SAVED_TICKS_KEY);
}

void WalkThroughWallsTests::testATickIsNotKeptForTheNextStart() {
    {
        StartMenus first;
        first.item->trigger();      // a person's click (or the shortcut)
        first.control->trigger();
        QVERIFY(first.item->isChecked());
        QCOMPARE(first.itemTriggered, 1);
        first.menu.saveSettings();  // as at quit
    }
    Settings settings;
    QVERIFY2(settings.value(CONTROL_KEY).toBool() && recordNames(CONTROL_KEY), "control: the save ran and kept the plain tick");
    QVERIFY(!settings.contains(ITEM_KEY));
    QVERIFY(!recordNames(ITEM_KEY));

    StartMenus next;                // the next start
    next.menu.loadSettings();
    QVERIFY2(next.control->isChecked(), "control: the load ran and brought the plain tick back");
    QVERIFY(!next.item->isChecked());
    QCOMPARE(next.itemTriggered, 0);
}

void WalkThroughWallsTests::testAnUntickIsNotKeptEither() {
    {
        StartMenus first(true);     // ticked at its making (collisions were off then)
        first.item->trigger();      // a person's click unticks it
        first.control->trigger();
        QVERIFY(!first.item->isChecked());
        first.menu.saveSettings();
    }
    QVERIFY2(Settings().value(CONTROL_KEY).toBool(), "control: the save ran");
    QVERIFY(!Settings().contains(ITEM_KEY));

    StartMenus next;
    next.menu.loadSettings();
    QVERIFY2(next.control->isChecked(), "control: the load ran");
    QVERIFY(!next.item->isChecked());
    QCOMPARE(next.itemTriggered, 0);
}

void WalkThroughWallsTests::testAFollowWritesNothing() {
    StartMenus menus;
    const QMap<QString, QVariant> before = everythingStored();
    // as Menu.cpp's follow does when a seat, a vehicle or a script turns collisions off, then on, then off
    menus.item->setChecked(true);
    menus.item->setChecked(false);
    menus.item->setChecked(true);
    QCOMPARE(everythingStored(), before);
    QCOMPARE(menus.itemTriggered, 0);

    // and a save while it is ticked that way (the app saves every few seconds) keeps no tick for it
    menus.control->trigger();
    menus.menu.saveSettings();
    QVERIFY2(Settings().value(CONTROL_KEY).toBool(), "control: the save ran");
    QVERIFY(!Settings().contains(ITEM_KEY));
    QVERIFY(!recordNames(ITEM_KEY));
}

void WalkThroughWallsTests::testAnOldSavedTickIsNotLoaded() {
    // what an older version left after a save while seated: the tick, and the record naming it
    {
        Settings settings;
        settings.setValue(ITEM_KEY, true);
        settings.setValue(CONTROL_KEY, true);
        settings.setValue(SAVED_TICKS_KEY, Setting::SavedNames::stored({ ITEM_KEY, CONTROL_KEY }));
    }
    StartMenus start;
    start.menu.loadSettings();
    QVERIFY2(start.control->isChecked() && start.controlTriggered == 1, "control: the load ran and triggered the plain tick");
    QVERIFY(!start.item->isChecked());
    QCOMPARE(start.itemTriggered, 0);
}

// No window system: the menus are made, never shown (offscreen, unless the run names another platform).
int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);
    WalkThroughWallsTests tests;
    return QTest::qExec(&tests, argc, argv);
}
