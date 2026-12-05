//
//  FloatingPanelOrder.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "FloatingPanelOrder.h"

#include <algorithm>

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDockWidget>

namespace {

// the floating panels in the order they were last shown or made active, frontmost last
QList<QPointer<QDockWidget>>& order() {
    static QList<QPointer<QDockWidget>> panels;
    return panels;
}

void putInFront(QDockWidget* panel) {
    auto& panels = order();
    panels.erase(std::remove_if(panels.begin(), panels.end(),
                                [panel](const QPointer<QDockWidget>& noted) { return !noted || noted == panel; }),
                 panels.end());
    panels.append(panel);
}

// One filter for every panel. It only looks at the panel frame's own events (the page inside is a window of its own
// on Qt 6, whose events never pass here) and never takes one. A panel made active counts only when it is the app's
// active window itself: with a style that shares activation between a main window and its tool windows (the
// SH_Widget_ShareActivation hint), Qt sends WindowActivate to every floating panel whenever the main window becomes
// active, which says nothing about which panel is in front.
class Follower : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override {
        const bool shown = event->type() == QEvent::Show;
        if (shown || event->type() == QEvent::WindowActivate) {
            auto panel = qobject_cast<QDockWidget*>(watched);
            if (panel && panel->isFloating() && (shown || QApplication::activeWindow() == panel)) {
                putInFront(panel);
            }
        }
        return false;
    }
};

}  // namespace

void floatingpanelorder::follow(QDockWidget* panel) {
    if (!panel) {
        return;
    }
    // made once, gone with the app
    static QPointer<Follower> follower;
    if (!follower) {
        follower = new Follower(QCoreApplication::instance());
    }
    panel->removeEventFilter(follower);
    panel->installEventFilter(follower);
    if (panel->isFloating() && panel->isVisible()) {
        putInFront(panel);
    }
}

bool floatingpanelorder::isFrontmost(const QWidget* panel) {
    const auto& panels = order();
    for (auto noted = panels.crbegin(); noted != panels.crend(); ++noted) {
        const QDockWidget* candidate = noted->data();
        if (candidate && candidate->isFloating() && candidate->isVisible()) {
            return candidate == panel;
        }
    }
    return false;
}
