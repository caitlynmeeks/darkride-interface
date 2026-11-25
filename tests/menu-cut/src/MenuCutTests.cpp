//
//  MenuCutTests.cpp
//  tests/menu-cut/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MenuCutTests.h"

#include <QtGui/QAction>
#include <QtTest/QtTest>
#include <QtGui/QContextMenuEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMenuBar>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QVBoxLayout>

#include "ui/MenuCut.h"

QTEST_MAIN(MenuCutTests)

void MenuCutTests::testEveryItemButQuit() {
    QMenuBar bar;   // never shown: no window
    QMenu* file = bar.addMenu("File");
    QAction* open = file->addAction("Open");
    open->setShortcut(Qt::CTRL | Qt::Key_O);
    QAction* separator = file->addSeparator();
    QAction* quit = file->addAction("Quit");
    quit->setMenuRole(QAction::QuitRole);
    QAction* preferences = file->addAction("Settings");
    preferences->setMenuRole(QAction::PreferencesRole);   // macOS moves it to the app's own menu: disabled all the same
    QMenu* edit = bar.addMenu("Edit");
    QMenu* deeper = edit->addMenu("Deeper");
    QAction* deep = deeper->addAction("Deep item");
    QAction* ticked = edit->addAction("Ticked");
    ticked->setCheckable(true);
    ticked->setChecked(true);
    QAction* onTheBar = bar.addAction("On the bar itself");
    int quitTriggered = 0;
    connect(quit, &QAction::triggered, this, [&]() { quitTriggered++; });
    int openTriggered = 0;
    connect(open, &QAction::triggered, this, [&]() { openTriggered++; });
    int tickedTriggered = 0;
    connect(ticked, &QAction::triggered, this, [&]() { tickedTriggered++; });
    // an item a script might add under the name Quit: the default role, not Qt's quit role
    QAction* namedQuit = file->addAction("Quit");
    QCOMPARE(namedQuit->menuRole(), QAction::TextHeuristicRole);

    // before: everything is enabled (positive control: the rows below read a change)
    QVERIFY(!menucut::isCut());
    QVERIFY(open->isEnabled() && deep->isEnabled() && ticked->isEnabled() && onTheBar->isEnabled() &&
            preferences->isEnabled() && quit->isEnabled());
    // positive control for the trigger rows below: before the cut, trigger() acts
    open->trigger();
    QCOMPARE(openTriggered, 1);
    menucut::cutAllButQuit(nullptr);   // no bar: nothing is done, and the one cut of the run is not used up
    QVERIFY(!menucut::isCut());

    menucut::cutAllButQuit(&bar);
    QVERIFY(menucut::isCut());

    // every item, at any depth, and one put on the bar itself
    QVERIFY(!open->isEnabled());
    QVERIFY(!deep->isEnabled());
    QVERIFY(!ticked->isEnabled());
    QVERIFY(ticked->isChecked());        // its tick is left as it was
    QVERIFY(!onTheBar->isEnabled());
    QVERIFY(!preferences->isEnabled());
    QVERIFY(!namedQuit->isEnabled());    // the name Quit alone keeps nothing enabled: only Qt's quit role does
    // Quit stays, and so does the way to it: a menu's own title
    QVERIFY(quit->isEnabled());
    QVERIFY(file->menuAction()->isEnabled());
    QVERIFY(edit->menuAction()->isEnabled());
    QVERIFY(deeper->menuAction()->isEnabled());
    QVERIFY(separator->isEnabled());     // a separator is nothing to press: untouched

    // trigger() called in code (as a script's Menu call does) on a disabled item: Qt does nothing, no signal, and
    // the tick stays
    open->trigger();
    QCOMPARE(openTriggered, 1);
    ticked->trigger();
    QCOMPARE(tickedTriggered, 0);
    QVERIFY(ticked->isChecked());

    // an item something enables again is disabled as it comes
    open->setEnabled(true);
    QVERIFY(!open->isEnabled());
    deep->setEnabled(true);
    QVERIFY(!deep->isEnabled());
    // a change that is not the enabled state leaves it disabled
    open->setText("Open again");
    QVERIFY(!open->isEnabled());

    // items added later: to a menu that was there, to the bar, and a whole new menu with a menu inside it
    QAction* late = file->addAction("Late");
    QVERIFY(!late->isEnabled());
    QAction* lateOnTheBar = bar.addAction("Late on the bar");
    QVERIFY(!lateOnTheBar->isEnabled());
    QMenu* lateMenu = bar.addMenu("Late menu");
    QAction* inLateMenu = lateMenu->addAction("In the late menu");
    QVERIFY(!inLateMenu->isEnabled());
    QMenu* lateDeeper = lateMenu->addMenu("Late deeper");
    QAction* inLateDeeper = lateDeeper->addAction("In the late deeper menu");
    QVERIFY(!inLateDeeper->isEnabled());
    inLateDeeper->setEnabled(true);
    QVERIFY(!inLateDeeper->isEnabled());
    QVERIFY(lateMenu->menuAction()->isEnabled());
    // a menu made full and added afterwards
    auto full = new QMenu("Full", &bar);
    QAction* inFull = full->addAction("In the full menu");
    QVERIFY(inFull->isEnabled());        // not under the bar yet
    edit->addMenu(full);
    QVERIFY(!inFull->isEnabled());
    // a second Quit added later stays enabled too
    QAction* lateQuit = new QAction("Quit too", file);
    lateQuit->setMenuRole(QAction::QuitRole);
    file->addAction(lateQuit);
    QVERIFY(lateQuit->isEnabled());

    // Quit still does what it did
    quit->trigger();
    QCOMPARE(quitTriggered, 1);

    // a second cut changes nothing, and a menu that goes leaves nothing behind
    menucut::cutAllButQuit(&bar);
    QVERIFY(quit->isEnabled());
    delete lateDeeper;
    QAction* afterDelete = lateMenu->addAction("After a menu went");
    QVERIFY(!afterDelete->isEnabled());
}

namespace {

// A dialog as the closing dialog is built: a sentence, and a read-only text field of details that scrolls.
struct DetailsDialog {
    QDialog dialog;
    QLabel* sentence;
    QPlainTextEdit* box;

    DetailsDialog() {
        auto layout = new QVBoxLayout(&dialog);
        sentence = new QLabel("A sentence with <a href=\"https://example.invalid/\">a link</a>.");
        sentence->setTextInteractionFlags(Qt::TextBrowserInteraction);
        layout->addWidget(sentence);
        box = new QPlainTextEdit(QString("a line of details\n").repeated(40));
        box->setReadOnly(true);
        box->setFixedHeight(112);
        layout->addWidget(box);
    }

    // the right mouse button inside the details field, as Qt delivers it; true when a menu came up (it is closed)
    bool rightButtonOpensMenu() {
        dialog.show();
        if (!QTest::qWaitForWindowExposed(&dialog)) {
            return false;
        }
        const QPoint at(20, 20);
        QContextMenuEvent event(QContextMenuEvent::Mouse, at, box->viewport()->mapToGlobal(at));
        QApplication::sendEvent(box->viewport(), &event);
        QWidget* menu = QApplication::activePopupWidget();
        const bool opened = menu != nullptr;
        if (menu) {
            menu->close();
        }
        dialog.hide();
        return opened;
    }
};

}   // namespace

void MenuCutTests::testNoContextMenus() {
    menucut::noContextMenus(nullptr);   // nothing to do, no crash

    // positive control: left alone, the right button opens the field's menu (a window of its own)
    DetailsDialog control;
    QVERIFY(control.rightButtonOpensMenu());

    DetailsDialog closing;
    menucut::noContextMenus(&closing.dialog);
    // the dialog and everything in it: the field, its inner view and both its scroll bars, the sentence
    QCOMPARE(closing.dialog.contextMenuPolicy(), Qt::NoContextMenu);
    QCOMPARE(closing.box->contextMenuPolicy(), Qt::NoContextMenu);
    QCOMPARE(closing.box->viewport()->contextMenuPolicy(), Qt::NoContextMenu);
    QCOMPARE(closing.box->verticalScrollBar()->contextMenuPolicy(), Qt::NoContextMenu);
    QCOMPARE(closing.box->horizontalScrollBar()->contextMenuPolicy(), Qt::NoContextMenu);
    QCOMPARE(closing.sentence->contextMenuPolicy(), Qt::NoContextMenu);
    const QList<QWidget*> inside = closing.dialog.findChildren<QWidget*>();
    QVERIFY(inside.size() >= 5);
    for (QWidget* widget : inside) {
        QCOMPARE(widget->contextMenuPolicy(), Qt::NoContextMenu);
    }
    // and the same press opens nothing
    QVERIFY(!closing.rightButtonOpensMenu());
    QVERIFY(QApplication::activePopupWidget() == nullptr);
    // copying by the keyboard stays: the text can still be selected and read back
    closing.box->selectAll();
    QVERIFY(!closing.box->textCursor().selectedText().isEmpty());
}
