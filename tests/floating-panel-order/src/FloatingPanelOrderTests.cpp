//
//  FloatingPanelOrderTests.cpp
//  tests/floating-panel-order/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "FloatingPanelOrderTests.h"

#include <QtGui/QGuiApplication>
#include <QtGui/QWindow>
#include <QtTest/QtTest>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QMainWindow>

#include "ui/FloatingPanelOrder.h"

using floatingpanelorder::isFrontmost;

namespace {

// A main window of the test's own with panels that open floating, as the app's do in a fresh layout. Each row makes
// its own; panels from an earlier row are gone with it.
struct Desk {
    QMainWindow window;

    Desk() {
        window.setCentralWidget(new QWidget());
        window.resize(800, 600);
        window.show();
    }

    // made, placed and followed before it's shown, as Panels::dock makes a panel
    QDockWidget* addPanel(const QString& name) {
        auto panel = new QDockWidget(name, &window);
        panel->setObjectName(name);
        panel->setWidget(new QWidget());
        window.addDockWidget(Qt::RightDockWidgetArea, panel);
        panel->setFloating(true);
        panel->resize(320, 480);
        panel->hide();
        floatingpanelorder::follow(panel);
        return panel;
    }
};

// made active through the platform, as a click would, and the app's events handled
bool makeActive(QWidget* widget) {
    widget->activateWindow();
    return QTest::qWaitForWindowActive(widget);
}

}  // namespace

// Windows on Qt's offscreen platform only: never one on the person's screen, whatever the runner's setting
int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    FloatingPanelOrderTests tests;
    return QTest::qExec(&tests, argc, argv);
}

void FloatingPanelOrderTests::initTestCase() {
    QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen"));
}

void FloatingPanelOrderTests::testThePanelStaysInFrontWhenTheBarIsClicked() {
    Desk desk;
    QDockWidget* settings = desk.addPanel("Settings");
    settings->show();
    QVERIFY(makeActive(settings));
    QVERIFY(isFrontmost(settings));
    // the click on the bar
    QVERIFY(makeActive(&desk.window));
    QVERIFY2(!settings->isActiveWindow(), "control: the main window took the activation, as the bar's click does");
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(&desk.window));
}

void FloatingPanelOrderTests::testTheLastPanelUsedIsInFront() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* settings = desk.addPanel("Settings");
    people->show();
    QVERIFY(makeActive(people));
    settings->show();
    QVERIFY(makeActive(settings));
    QVERIFY(makeActive(&desk.window));
    QVERIFY(!settings->isActiveWindow());
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(people));
    // People's own panel used again: People in front
    QVERIFY(makeActive(people));
    QVERIFY(makeActive(&desk.window));
    QVERIFY(isFrontmost(people));
    QVERIFY(!isFrontmost(settings));
}

void FloatingPanelOrderTests::testClosingThePanelInFrontUncoversTheOneBehind() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* settings = desk.addPanel("Settings");
    people->show();
    QVERIFY(makeActive(people));
    settings->show();
    QVERIFY(makeActive(settings));
    QVERIFY(makeActive(&desk.window));
    settings->close();
    QVERIFY(!settings->isVisible());
    QVERIFY2(!people->isActiveWindow(), "control: closing Settings didn't make People the active window");
    QVERIFY(isFrontmost(people));
    QVERIFY(!isFrontmost(settings));
}

void FloatingPanelOrderTests::testAPanelOpenedLastIsInFront() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* radio = desk.addPanel("Radio");
    people->show();
    QVERIFY(makeActive(people));
    QVERIFY(makeActive(&desk.window));
    // opened without a click on it (a script, say), then the main window active
    radio->show();
    QVERIFY(makeActive(&desk.window));
    QVERIFY(!radio->isActiveWindow());
    QVERIFY(isFrontmost(radio));
    QVERIFY(!isFrontmost(people));
}

void FloatingPanelOrderTests::testADockedPanelIsNotCounted() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* settings = desk.addPanel("Settings");
    people->show();
    QVERIFY(makeActive(people));
    settings->show();
    QVERIFY(makeActive(settings));
    QVERIFY(makeActive(&desk.window));
    settings->setFloating(false);
    QTRY_VERIFY(settings->isVisible());
    QVERIFY(!settings->isFloating());
    QVERIFY(!isFrontmost(settings));
    QVERIFY(!people->isActiveWindow());
    QVERIFY(isFrontmost(people));
    // floating again: it comes out in front
    settings->setFloating(true);
    QTRY_VERIFY(settings->isVisible());
    QVERIFY(makeActive(&desk.window));
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(people));
}

void FloatingPanelOrderTests::testThePagesOwnWindowCountsForItsPanel() {
    Desk desk;
    QDockWidget* code = desk.addPanel("Code");
    QDockWidget* settings = desk.addPanel("Settings");
    // the page's own window inside the panel, as QmlDock puts its view in on Qt 6
    auto page = new QWindow();
    code->setWidget(QWidget::createWindowContainer(page, code));
    code->show();
    settings->show();
    QVERIFY(makeActive(settings));
    QVERIFY(makeActive(&desk.window));
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(code));
    // a click in the page: its own window takes the focus, and the panel holding it becomes the active window
    QTRY_VERIFY(page->isVisible());
    page->requestActivate();
    QTRY_VERIFY(code->isActiveWindow());
    QVERIFY(makeActive(&desk.window));
    QVERIFY(!code->isActiveWindow());
    QVERIFY(isFrontmost(code));
    QVERIFY(!isFrontmost(settings));
}
