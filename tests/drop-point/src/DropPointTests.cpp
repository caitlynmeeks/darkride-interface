//
//  DropPointTests.cpp
//  tests/drop-point/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "DropPointTests.h"

#include <QtCore/QProcess>
#include <QtTest/QtTest>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDockWidget>
#include <QtWidgets/QMainWindow>
#include <QtWidgets/QToolBar>
#include <QtWidgets/QVBoxLayout>

#include "editor/DropPoint.h"

namespace {
    const char* SCALE_KEY = "DROP_POINT_SCALE";   // set in each run's environment by the first run
    const int PANEL_WIDTH = 280;                  // the panels on the left (Hierarchy, Assets)

    // points in the view: its corners, its middle and a few between
    QList<QPoint> viewPoints(const QWidget* view) {
        const int w = view->width();
        const int h = view->height();
        return { QPoint(0, 0), QPoint(w - 1, 0), QPoint(0, h - 1), QPoint(w - 1, h - 1), QPoint(w / 2, h / 2),
                 QPoint(w / 4, h / 3), QPoint(3 * w / 4, 2 * h / 3), QPoint(w / 8, h - 2) };
    }
}

// a window laid out as Build mode's: a bar above, a panel on the left, the view inside a container with a margin
void DropPointTests::initTestCase() {
    _window = new QMainWindow();
    _window->resize(1200, 800);
    QToolBar* bar = _window->addToolBar("Build");
    bar->addAction("View");
    bar->addAction("Move");
    bar->setFixedHeight(36);
    auto dock = new QDockWidget("Hierarchy", _window);
    auto panel = new QWidget(dock);
    panel->setFixedWidth(PANEL_WIDTH);
    dock->setWidget(panel);
    _window->addDockWidget(Qt::LeftDockWidgetArea, dock);
    auto container = new QWidget(_window);
    auto layout = new QVBoxLayout(container);
    layout->setContentsMargins(6, 4, 6, 4);
    _view = new QWidget(container);
    layout->addWidget(_view);
    _window->setCentralWidget(container);
    _window->show();
    QVERIFY(QTest::qWaitForWindowExposed(_window));
    QVERIFY(_view->width() > 100 && _view->height() > 100);
}

void DropPointTests::cleanupTestCase() {
    delete _window;
}

// the run is at the scale it was started for (positive control: the scale really took)
void DropPointTests::testScaleTookEffect() {
    const QByteArray scale = qgetenv(SCALE_KEY);
    QVERIFY2(!scale.isEmpty(), "started without a scale: the first run starts one run per scale");
    QCOMPARE(_window->devicePixelRatioF(), scale.toDouble());
    qInfo().noquote() << "display scale" << scale << "view" << _view->size() << "at"
                      << _view->mapTo(_window, QPoint(0, 0)) << "in the window";
}

// every point in the view, given in the window's coordinates as the window's drop has it, comes back as itself
void DropPointTests::testViewPointsComeBack() {
    for (const QPoint& point : viewPoints(_view)) {
        const QPoint inWindow = _view->mapTo(_window, point);
        QVERIFY2(droppoint::overView(_window, _view, inWindow), qPrintable(QString("not over the view: %1, %2")
                                                                             .arg(point.x()).arg(point.y())));
        QCOMPARE(droppoint::inView(_window, _view, inWindow), point);
    }
}

// negative control: the window's point taken as the view's (what Build mode did before) is off by the panel on the
// left and the bar above, so the test above would have caught it
void DropPointTests::testWindowPointIsNotTheViewPoint() {
    const QPoint middle(_view->width() / 2, _view->height() / 2);
    const QPoint inWindow = _view->mapTo(_window, middle);
    QVERIFY(inWindow.x() - middle.x() >= PANEL_WIDTH);
    QVERIFY(inWindow.y() - middle.y() >= 36);
}

// over the panel, over the bar and outside the window: not over the view
void DropPointTests::testOutsideTheView() {
    const QPoint origin = _view->mapTo(_window, QPoint(0, 0));
    QVERIFY(!droppoint::overView(_window, _view, QPoint(origin.x() - 1, origin.y() + 10)));    // just left of it
    QVERIFY(!droppoint::overView(_window, _view, QPoint(PANEL_WIDTH / 2, _window->height() / 2)));   // the panel
    QVERIFY(!droppoint::overView(_window, _view, QPoint(origin.x() + 10, origin.y() - 1)));    // just above it
    QVERIFY(!droppoint::overView(_window, _view, origin + QPoint(_view->width(), 0)));        // just right of it
    QVERIFY(!droppoint::overView(_window, _view, QPoint(-5, -5)));
    QVERIFY(!droppoint::overView(nullptr, _view, origin));
    QVERIFY(!droppoint::overView(_window, nullptr, origin));
    QWidget elsewhere;   // a view in another window
    QVERIFY(!droppoint::overView(_window, &elsewhere, origin));
}

// a hidden view takes no drop
void DropPointTests::testHiddenView() {
    const QPoint inWindow = _view->mapTo(_window, QPoint(10, 10));
    _view->hide();
    QVERIFY(!droppoint::overView(_window, _view, inWindow));
    _view->show();
    QVERIFY(droppoint::overView(_window, _view, inWindow));
}

// The first run starts this test once per display scale, each in its own process with QT_SCALE_FACTOR set (Qt reads
// it once, at start), offscreen; it fails if any of them does. A run with the scale set is one of those.
int main(int argc, char** argv) {
    if (!qEnvironmentVariableIsEmpty(SCALE_KEY)) {
        QApplication app(argc, argv);
        DropPointTests tests;
        return QTest::qExec(&tests, argc, argv);
    }
    QCoreApplication app(argc, argv);
    int failed = 0;
    for (const char* scale : { "1", "1.25", "2" }) {
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(SCALE_KEY, scale);
        environment.insert("QT_SCALE_FACTOR", scale);
        environment.insert("QT_QPA_PLATFORM", "offscreen");
        QProcess run;
        run.setProcessEnvironment(environment);
        run.setProcessChannelMode(QProcess::ForwardedChannels);
        run.start(QCoreApplication::applicationFilePath(), QCoreApplication::arguments().mid(1));
        const bool ended = run.waitForFinished(60000);
        const bool passed = ended && run.exitStatus() == QProcess::NormalExit && run.exitCode() == 0;
        if (!ended) {
            run.kill();
            run.waitForFinished(5000);
        }
        qInfo().noquote() << "drop point at display scale" << scale << (passed ? "PASS" : "FAIL");
        failed += passed ? 0 : 1;
    }
    return failed;
}
