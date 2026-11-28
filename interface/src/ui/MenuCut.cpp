//
//  MenuCut.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MenuCut.h"

#include <QtCore/QEvent>
#include <QtCore/QObject>
#include <QtCore/QSet>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtGui/QAction>
#else
#include <QtWidgets/QAction>   // Qt 5 keeps QAction in QtWidgets
#endif
#include <QtGui/QActionEvent>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMenuBar>

namespace {

// One object for the run, a child of the menu bar. It watches the bar and every menu under it for items that are
// added or changed (Qt tells the widget an item belongs to), and disables what must be disabled.
class Cut : public QObject {
public:
    explicit Cut(QMenuBar* menuBar) : QObject(menuBar) {
        watch(menuBar);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::ActionAdded || event->type() == QEvent::ActionChanged) {
            // the item is disabled here, inside Qt's own telling: that sends one more "changed", which finds it
            // disabled and does nothing
            disable(static_cast<QActionEvent*>(event)->action());
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void watch(QWidget* holder) {
        if (_watched.contains(holder)) {
            return;
        }
        _watched.insert(holder);
        connect(holder, &QObject::destroyed, this, [this, holder]() { _watched.remove(holder); });
        holder->installEventFilter(this);
        const QList<QAction*> actions = holder->actions();
        for (QAction* action : actions) {
            disable(action);
        }
    }

    void disable(QAction* action) {
        if (!action || action->isSeparator()) {
            return;
        }
        if (QMenu* menu = action->menu()) {
            watch(menu);   // a menu's title stays enabled (the way to Quit); its items are disabled
            return;
        }
        if (action->menuRole() == QAction::QuitRole) {
            return;
        }
        if (action->isEnabled()) {
            action->setEnabled(false);
        }
    }

    QSet<QObject*> _watched;   // pointers only compared, never followed
};

bool cutDone = false;

}   // namespace

void menucut::cutAllButQuit(QMenuBar* menuBar) {
    if (cutDone || !menuBar) {
        return;
    }
    cutDone = true;
    new Cut(menuBar);
}

bool menucut::isCut() {
    return cutDone;
}

void menucut::noContextMenus(QWidget* dialog) {
    if (!dialog) {
        return;
    }
    dialog->setContextMenuPolicy(Qt::NoContextMenu);
    const QList<QWidget*> inside = dialog->findChildren<QWidget*>();
    for (QWidget* widget : inside) {
        // (a scroll area's bars and its inner view are children too: each has a menu or hands the press upwards)
        widget->setContextMenuPolicy(Qt::NoContextMenu);
    }
}
