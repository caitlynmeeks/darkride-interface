//
//  LiveWebViews.cpp
//  interface/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LiveWebViews.h"

#include <QtGui/QGuiApplication>
#include <QtGui/QWindow>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>

namespace {

// by the class's name: the app does not link the web view's class here, and a view made from QML is a subclass of it
const char* const WEB_VIEW_CLASS = "QQuickWebEngineView";

int countUnder(const QQuickItem* item) {
    if (!item) {
        return 0;
    }
    int count = item->inherits(WEB_VIEW_CLASS) ? 1 : 0;
    const QList<QQuickItem*> children = item->childItems();
    for (const QQuickItem* child : children) {
        count += countUnder(child);
    }
    return count;
}

}  // namespace

int countLiveWebViews() {
    if (!qGuiApp) {
        return -1;
    }
    int count = 0;
    const QWindowList windows = QGuiApplication::allWindows();
    for (QWindow* window : windows) {
        if (const QQuickWindow* quickWindow = qobject_cast<QQuickWindow*>(window)) {
            count += countUnder(quickWindow->contentItem());
        }
    }
    return count;
}
