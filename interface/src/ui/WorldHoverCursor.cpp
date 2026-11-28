//
//  WorldHoverCursor.cpp
//  interface/src/ui
//
//  The system's pointing hand over a thing in a world that answers a click (see WorldHoverCursor.h).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WorldHoverCursor.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QEvent>
#include <QtCore/QMetaObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtGui/QCursor>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtQuick/QQuickItem>
#include <QtWidgets/QWidget>

#include <DependencyManager.h>
#include <OffscreenUi.h>
#include <WorldListNames.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "editor/Editor.h"
#include "scripting/SelectionScriptingInterface.h"

namespace {

const QString HOVER_LIST = QStringLiteral("worldHover");
// while the hand could show, the pointer is checked against the app's panels in the view at most this often
const qint64 PANEL_CHECK_MSECS = 50;

class Watcher : public QObject {
public:
    Watcher(QWidget* view) : QObject(view), _view(view) {}

    // a Selection list changed or went (queued to the main thread)
    void listChanged(const QString& name, int world) {
        if (world <= 0 || name != HOVER_LIST) {
            return;
        }
        const GameplayObjects list =
            DependencyManager::get<SelectionScriptingInterface>()->getList(WorldListNames::key(world, name));
        const bool holds = !list.getEntityIDs().empty() || !list.getAvatarIDs().empty();
        const bool watched = !_worlds.isEmpty();
        if (holds) {
            _worlds.insert(world);
        } else {
            _worlds.remove(world);
        }
        if (!_view) {
            return;
        }
        if (!watched && !_worlds.isEmpty()) {
            _overView = _view->underMouse();
            _rightHeld = QGuiApplication::mouseButtons().testFlag(Qt::RightButton);
            _overPanel = overPanel(_view->mapFromGlobal(QCursor::pos()));
            _view->installEventFilter(this);
        } else if (watched && _worlds.isEmpty()) {
            _view->removeEventFilter(this);
        }
        update(watched != !_worlds.isEmpty());
    }

    // `say`: log the state though the shape stays (a list or Build mode changed: rare)
    void update(bool say = false) {
        const bool build = DependencyManager::get<Editor>()->isActive();
        // no hand while the app is behind another: a click there only brings it to the front (ui/FocusClick.h)
        const bool front = QGuiApplication::applicationState() == Qt::ApplicationActive;
        const bool hand = !_worlds.isEmpty() && _overView && !_rightHeld && !_overPanel && !build && front;
        if (hand != _hand) {
            _hand = hand;
            qApp->getWindowCursor().setWorldHover(hand);
            say = true;
        }
        if (say) {
            qCDebug(interfaceapp).nospace() << "WorldHoverCursor: " << (hand ? "hand" : "arrow") << " (worlds "
                << _worlds.size() << ", over the view " << _overView << ", right button " << _rightHeld
                << ", over a panel " << _overPanel << ", Build mode " << build << ", in front " << front << ")";
        }
    }

protected:
    // only while a list holds something; never keeps an event
    bool eventFilter(QObject* watched, QEvent* event) override {
        switch (event->type()) {
            case QEvent::Enter:
                _overView = true;
                update();
                break;
            case QEvent::Leave:
                _overView = false;
                update();
                break;
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
                _rightHeld = static_cast<QMouseEvent*>(event)->buttons().testFlag(Qt::RightButton);
                update();
                break;
            case QEvent::MouseMove:
                // asked only when the answer can change what's on screen: not while the system cursor is hidden
                // (mouse look, the reticle, a headset), outside the view, in a camera drag or in Build mode
                if (_overView && !_rightHeld && qApp->getWindowCursor().systemShown() &&
                        !DependencyManager::get<Editor>()->isActive() &&
                        (!_panelCheck.isValid() || _panelCheck.elapsed() >= PANEL_CHECK_MSECS)) {
                    _panelCheck.start();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                    _overPanel = overPanel(static_cast<QMouseEvent*>(event)->position());
#else
                    _overPanel = overPanel(static_cast<QMouseEvent*>(event)->localPos());   // Qt 5.15's name for it
#endif
                    update();
                }
                break;
            default:
                break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    // one of the app's panels drawn in the view (a card, a popup, a window) is under this point of the view
    static bool overPanel(const QPointF& point) {
        // asked directly: this is the desktop's own thread (the main thread), where OffscreenUi's blocking call
        // refuses to run and answers "no"
        auto offscreenUi = DependencyManager::get<OffscreenUi>();
        QObject* desktop = offscreenUi ? offscreenUi->getDesktop() : nullptr;
        QVariant result;
        return desktop && QMetaObject::invokeMethod(desktop, "isPointOnWindow", Qt::DirectConnection,
            Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, QVariant(point))) && result.toBool();
    }

    QPointer<QWidget> _view;
    QSet<int> _worlds;   // the worlds whose "worldHover" list holds something
    QElapsedTimer _panelCheck;
    bool _overView{ false };
    bool _rightHeld{ false };
    bool _overPanel{ false };
    bool _hand{ false };
};

}

void worldhovercursor::install(QWidget* view) {
    auto watcher = new Watcher(view);
    // a script's thread changes a list: the watcher hears it on the main thread
    QObject::connect(DependencyManager::get<SelectionScriptingInterface>().data(),
        &SelectionScriptingInterface::selectedItemsListChanged, watcher, &Watcher::listChanged, Qt::QueuedConnection);
    QObject::connect(DependencyManager::get<Editor>().data(), &Editor::activeChanged, watcher, [watcher] {
        watcher->update(true);
    });
    // to the back: the arrow; to the front over a thing that answers a click: the hand at once
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, watcher, [watcher] {
        watcher->update();
    });
}
