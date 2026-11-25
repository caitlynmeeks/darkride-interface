//
//  LiveWebViewsTests.cpp
//  tests/live-web-views/src
//
//  The number in the quit's log line ("Quit: web views still alive at the end of ~Application: N") comes from
//  countLiveWebViews() (interface/src/LiveWebViews.cpp). These rows show what it counts, on windows made as a page's
//  window is made in the app (a QQuickWindow on a QQuickRenderControl, never shown, no native window).
//
//  WHAT THE ROWS SHOW: Qt lists a window that was never shown, from its making to its deletion; a view is counted in
//  every such window at any depth, as itself or as a subclass; a deleted view and a deleted window's views are no
//  longer counted.
//  WHAT THEY DO NOT SHOW: Qt's real web view (the views here are stand-ins of the same class name; no web engine is
//  linked), a dock's window (a QQuickWidget's), or the app's quit. A view in no window is NOT counted: the last row
//  pins that limit.
//
//  No window opens and nothing is drawn (the offscreen platform; the render controls are never initialized): no GPU.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LiveWebViewsTests.h"

#include <memory>

#include <QtGui/QGuiApplication>
#include <QtQuick/QQuickRenderControl>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include "LiveWebViews.h"

namespace {

// A page's window as SharedObject makes it: on a render control, never shown. It goes as there: the render control
// first, then the window.
struct PageWindow {
    QQuickRenderControl* control { new QQuickRenderControl() };
    QQuickWindow* window { new QQuickWindow(control) };
    ~PageWindow() { deleteTheWindow(); }
    void deleteTheWindow() {
        delete control;
        control = nullptr;
        delete window;
        window = nullptr;
    }
};

}  // namespace

void LiveWebViewsTests::testAWindowNeverShownIsInQtsListUntilItIsDeleted() {
    const qsizetype before = QGuiApplication::allWindows().size();
    PageWindow page;
    QVERIFY(!page.window->isVisible());
    QVERIFY(page.window->handle() == nullptr);   // no native window, as in the app
    QVERIFY(QGuiApplication::allWindows().contains(page.window));
    QCOMPARE(QGuiApplication::allWindows().size(), before + 1);
    QWindow* was = page.window;
    page.deleteTheWindow();
    QVERIFY(!QGuiApplication::allWindows().contains(was));
    QCOMPARE(QGuiApplication::allWindows().size(), before);
}

void LiveWebViewsTests::testViewsAreCountedInEveryWindowAtAnyDepth() {
    QCOMPARE(countLiveWebViews(), 0);
    PageWindow first, second, empty;
    QCOMPARE(countLiveWebViews(), 0);            // windows alone, and plain items, are not views
    QQuickItem* frame = new QQuickItem(first.window->contentItem());
    QQuickItem* inner = new QQuickItem(frame);
    QCOMPARE(countLiveWebViews(), 0);
    new QQuickWebEngineView(first.window->contentItem());   // at the top
    QCOMPARE(countLiveWebViews(), 1);
    new StandInViewFromQml(inner);                           // two levels down, a subclass
    QCOMPARE(countLiveWebViews(), 2);
    new QQuickWebEngineView(second.window->contentItem());   // another window
    QCOMPARE(countLiveWebViews(), 3);
    QVERIFY(empty.window->contentItem()->childItems().isEmpty());
}

void LiveWebViewsTests::testADeletedViewAndADeletedWindowAreNoLongerCounted() {
    QCOMPARE(countLiveWebViews(), 0);            // the row before left none behind
    PageWindow first, second;
    QQuickItem* one = new QQuickWebEngineView(first.window->contentItem());
    new QQuickWebEngineView(first.window->contentItem());
    new QQuickWebEngineView(second.window->contentItem());
    QCOMPARE(countLiveWebViews(), 3);
    delete one;
    QCOMPARE(countLiveWebViews(), 2);
    second.deleteTheWindow();                    // its view goes with its content item
    QCOMPARE(countLiveWebViews(), 1);
    first.deleteTheWindow();
    QCOMPARE(countLiveWebViews(), 0);
}

// The limit, pinned: a view taken out of its window is alive and NOT in the number, until it is in a window again.
void LiveWebViewsTests::testAViewInNoWindowIsNotCounted() {
    PageWindow page;
    std::unique_ptr<QQuickItem> view { new QQuickWebEngineView() };
    QCOMPARE(countLiveWebViews(), 0);
    view->setParentItem(page.window->contentItem());
    QCOMPARE(countLiveWebViews(), 1);
    view->setParentItem(nullptr);
    QCOMPARE(countLiveWebViews(), 0);
}

// Qt's platform without a screen: a test on the shared Mac opens nothing and takes no focus.
int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    LiveWebViewsTests tests;
    return QTest::qExec(&tests, argc, argv);
}
