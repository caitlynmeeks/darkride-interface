//
//  LiveWebViewsTests.h
//  tests/live-web-views/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LiveWebViewsTests_h
#define hifi_LiveWebViewsTests_h

#include <QtCore/QObject>
#include <QtQuick/QQuickItem>

// A STAND-IN with the web view's class name, so the count's inherits("QQuickWebEngineView") meets it. This test
// links no web engine, so the name is free here; it is NOT Qt's class and loads no page.
class QQuickWebEngineView : public QQuickItem {
    Q_OBJECT
public:
    using QQuickItem::QQuickItem;
};

// A view as QML makes one: a subclass of the web view's class.
class StandInViewFromQml : public QQuickWebEngineView {
    Q_OBJECT
public:
    using QQuickWebEngineView::QQuickWebEngineView;
};

/// The quit's count of live web views, on windows that are never shown.
class LiveWebViewsTests : public QObject {
    Q_OBJECT
private slots:
    void testAWindowNeverShownIsInQtsListUntilItIsDeleted();
    void testViewsAreCountedInEveryWindowAtAnyDepth();
    void testADeletedViewAndADeletedWindowAreNoLongerCounted();
    void testAViewInNoWindowIsNotCounted();
};

#endif // hifi_LiveWebViewsTests_h
