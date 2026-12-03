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

#include <QtCore/QEvent>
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
        window.setObjectName("Main window");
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

QString activeName() {
    QWidget* active = QApplication::activeWindow();
    return active ? active->objectName() : QStringLiteral("none");
}

// The window made the app's active window through the platform, as a click would. What the platform still had to
// say is handled first (the offscreen platform makes every window it shows the focus window). The window is asked
// directly, and the wait is for the app's own active window: QWidget::activateWindow and QTest::qWaitForWindowActive
// both count a tool window as active while its main window is, so they can skip the activation altogether.
bool makeActive(QWidget* widget) {
    QCoreApplication::processEvents();
    QWindow* handle = widget->window()->windowHandle();
    if (!handle) {
        return false;
    }
    handle->requestActivate();
    return QTest::qWaitFor([widget] { return QApplication::activeWindow() == widget->window(); });
}

// as a click on the bar does: the main window the active one
#define BAR_CLICK(desk) QVERIFY2(makeActive(&(desk).window), qPrintable("the main window isn't active: " + activeName()))
#define USE(panel) QVERIFY2(makeActive(panel), qPrintable((panel)->objectName() + " isn't active: " + activeName()))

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
    USE(settings);
    QVERIFY(isFrontmost(settings));
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(&desk.window));
}

void FloatingPanelOrderTests::testTheLastPanelUsedIsInFront() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* settings = desk.addPanel("Settings");
    people->show();
    USE(people);
    settings->show();
    USE(settings);
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(people));
    // People's own panel used again: People in front
    USE(people);
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(people));
    QVERIFY(!isFrontmost(settings));
}

void FloatingPanelOrderTests::testClosingThePanelInFrontUncoversTheOneBehind() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* settings = desk.addPanel("Settings");
    people->show();
    USE(people);
    settings->show();
    USE(settings);
    BAR_CLICK(desk);
    settings->close();
    QVERIFY(!settings->isVisible());
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(people));
    QVERIFY(!isFrontmost(settings));
}

void FloatingPanelOrderTests::testAPanelOpenedLastIsInFront() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* radio = desk.addPanel("Radio");
    people->show();
    USE(people);
    BAR_CLICK(desk);
    // opened without a click on it (a script, say)
    radio->show();
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(radio));
    QVERIFY(!isFrontmost(people));
}

void FloatingPanelOrderTests::testADockedPanelIsNotCounted() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* settings = desk.addPanel("Settings");
    people->show();
    USE(people);
    settings->show();
    USE(settings);
    BAR_CLICK(desk);
    settings->setFloating(false);
    QTRY_VERIFY(settings->isVisible());
    QVERIFY(!settings->isFloating());
    BAR_CLICK(desk);
    QVERIFY(!isFrontmost(settings));
    QVERIFY(isFrontmost(people));
    // floating again: it comes out in front
    settings->setFloating(true);
    QTRY_VERIFY(settings->isVisible());
    BAR_CLICK(desk);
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
    USE(settings);
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(code));
    // a click in the page: its own window takes the focus, and the panel holding it becomes the app's active window
    QTRY_VERIFY(page->isVisible());
    QCoreApplication::processEvents();
    page->requestActivate();
    QVERIFY2(QTest::qWaitFor([code] { return QApplication::activeWindow() == code; }),
             qPrintable("Code isn't active after its page's window: " + activeName()));
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(code));
    QVERIFY(!isFrontmost(settings));
}

void FloatingPanelOrderTests::testSharedActivationChangesNothing() {
    Desk desk;
    QDockWidget* people = desk.addPanel("People");
    QDockWidget* settings = desk.addPanel("Settings");
    people->show();
    USE(people);
    settings->show();
    USE(settings);
    BAR_CLICK(desk);
    QVERIFY(isFrontmost(settings));
    // what Qt sends each floating panel, People last, when a style shares activation and the main window is active
    QEvent activate(QEvent::WindowActivate);
    QCoreApplication::sendEvent(settings, &activate);
    QCoreApplication::sendEvent(people, &activate);
    QCOMPARE(QApplication::activeWindow(), static_cast<QWidget*>(&desk.window));
    QVERIFY(isFrontmost(settings));
    QVERIFY(!isFrontmost(people));
}
