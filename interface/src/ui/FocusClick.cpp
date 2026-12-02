//
//  FocusClick.cpp
//  interface/src/ui
//
//  The click that brings Darkride to the front only brings it to the front (see FocusClick.h).
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "FocusClick.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEvent>
#include <QtCore/QMetaObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QWidget>

#include <DependencyManager.h>
#include <OffscreenUi.h>

#include <input-plugins/KeyboardMouseDevice.h>

#include "Application.h"
#include "HeldButtons.h"
#include "InterfaceLogging.h"

namespace {

// The system makes the app active and hands over the click that did it in the same breath: the two reach the main thread
// one after the other. A press this soon after the app became active is that click; a later one is a click of its own
// (the app was brought forward another way: the Dock, the task bar, the keyboard).
const qint64 ACTIVATING_CLICK_MSECS = 300;

// The press's point in the view. Qt 5.15 (the Windows check's Qt) names it localPos().
QPointF viewPoint(const QMouseEvent* mouse) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return mouse->position();
#else
    return mouse->localPos();
#endif
}

// A point of the view on the screen. Qt 5.15's QWidget maps whole points only.
QPointF screenPoint(const QWidget* view, const QPointF& at) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return view->mapToGlobal(at);
#else
    return QPointF(view->mapToGlobal(at.toPoint()));
#endif
}

class Watcher : public QObject {
public:
    Watcher(QWidget* view) : QObject(view), _view(view) {
        _active = QGuiApplication::applicationState() == Qt::ApplicationActive;
    }

    void stateChanged(Qt::ApplicationState state) {
        const bool active = state == Qt::ApplicationActive;
        if (active && !_active) {
            _becameActive.start();
            _armed = true;
        } else if (!active) {
            _armed = false;
            _held = Qt::NoButton;   // its release goes to whoever is in front now
        }
        letGoOnFrontChange(active);
        _active = active;
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (_passing) {
            return false;
        }
        switch (event->type()) {
            case QEvent::MouseButtonPress: {
                auto mouse = static_cast<QMouseEvent*>(event);
                const bool activating = _armed && _becameActive.isValid() && _becameActive.elapsed() <= ACTIVATING_CLICK_MSECS;
                _armed = false;   // the first press after coming to the front decides, whichever button
                _again = Qt::NoButton;
                if (activating && mouse->button() == Qt::LeftButton && !overAppPanel(viewPoint(mouse))) {
                    _held = Qt::LeftButton;
                    if (_view && !_view->hasFocus()) {
                        _view->setFocus(Qt::MouseFocusReason);   // the keyboard is the view's, as after any click on it
                    }
                    qCDebug(interfaceapp) << "FocusClick: the click that brought the app to the front only focuses (after"
                        << _becameActive.elapsed() << "ms)";
                    return true;
                }
                break;
            }
            case QEvent::MouseButtonRelease:
                if (_held != Qt::NoButton && static_cast<QMouseEvent*>(event)->button() == _held) {
                    _again = _held;   // a second press right behind it arrives as a double click
                    _held = Qt::NoButton;
                    return true;
                }
                // the app hands the camera's device a release only while the view has the keyboard; one that
                // arrives without it would leave the button held there
                if (_view && !_view->hasFocus()) {
                    forgetButtonsLetGoElsewhere(static_cast<QMouseEvent*>(event)->buttons());
                }
                break;
            case QEvent::MouseMove:
                // no move with the button down reaches the world for a press it never saw (a page in the world would
                // take it for a drag)
                if (_held != Qt::NoButton) {
                    return true;
                }
                // a move with no button down: whatever the camera's device still holds was let go where the view
                // never heard of it (behind another app, outside the window)
                if (static_cast<QMouseEvent*>(event)->buttons() == Qt::NoButton) {
                    forgetButtonsLetGoElsewhere(Qt::NoButton);
                }
                break;
            case QEvent::MouseButtonDblClick: {
                // the system counts the kept press as the first half of a double click; to the world the second
                // press is a first one
                auto mouse = static_cast<QMouseEvent*>(event);
                if (_again != Qt::NoButton && mouse->button() == _again) {
                    _again = Qt::NoButton;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                    QMouseEvent press(QEvent::MouseButtonPress, mouse->position(), mouse->scenePosition(), mouse->globalPosition(),
                        mouse->button(), mouse->buttons(), mouse->modifiers(), mouse->pointingDevice());
#else
                    // Qt 5.15's events carry no device; the source keeps a made-up press marked as one
                    QMouseEvent press(QEvent::MouseButtonPress, mouse->localPos(), mouse->windowPos(), mouse->screenPos(),
                        mouse->button(), mouse->buttons(), mouse->modifiers(), mouse->source());
#endif
                    _passing = true;
                    QCoreApplication::sendEvent(watched, &press);
                    _passing = false;
                    return true;
                }
                // a double press over a window drawn in the view (a panel, a popup, a page) stays with that window:
                // it gets the event as it would next, and whether or not it takes it, the press goes no further
                if (desktopSays("isPointOnWindow", viewPoint(mouse), true)) {
                    auto offscreenUi = DependencyManager::get<OffscreenUi>();
                    if (offscreenUi && !_selfTesting) {
                        offscreenUi->eventFilter(watched, event);
                    }
                    return true;
                }
                break;
            }
            case QEvent::KeyPress:
                _armed = false;   // brought forward and used from the keyboard: the next click is a click
                break;
            default:
                break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    // One of the app's own panels drawn in the view (a card, a popup, a window) is under this point of the view, and
    // no window a world put there is. This filter is asked before the desktop's own (it is installed after it, at the
    // start), so a press kept here reaches no window.
    static bool overAppPanel(const QPointF& point) {
        // a desktop that can't be asked whether a window is a world's (one without the question) gets the careful
        // answer: it is, and the click is kept
        return desktopSays("isPointOnWindow", point, false) && !desktopSays("isPointOnWorldWindow", point, true);
    }

    // `unasked`: the answer when there is no desktop or it doesn't know the question
    static bool desktopSays(const char* question, const QPointF& point, bool unasked) {
        auto offscreenUi = DependencyManager::get<OffscreenUi>();
        QObject* desktop = offscreenUi ? offscreenUi->getDesktop() : nullptr;
        QVariant result;
        if (!desktop || !QMetaObject::invokeMethod(desktop, question, Qt::DirectConnection,
                Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, QVariant(point)))) {
            return unasked;
        }
        return result.toBool();
    }

    // The camera turns while its device (KeyboardMouseDevice) holds a mouse button, and the device hears of a release
    // only from the app's own handler. A button neither this event nor the system has down is not held: the device
    // forgets it. One line, only when there was something to forget. `eventButtons`: the buttons the event has down.
    void forgetButtonsLetGoElsewhere(Qt::MouseButtons eventButtons) {
        const Qt::MouseButtons down = eventButtons | QGuiApplication::mouseButtons();
        auto device = qApp->getKeyboardMouseDevice();
        if (!device) {
            return;
        }
        const Qt::MouseButtons forgotten = device->forgetMouseButtonsNotIn(down);
        if (forgotten) {
            ++_forgotten;
            qCDebug(interfaceapp) << "FocusClick: a mouse button the camera still held was let go elsewhere; forgotten"
                << forgotten;
        }
    }

    // The app lost the front or came back to it: the camera's device lets go of every mouse button it holds
    // (ui/HeldButtons.h). One line, only when it held one. Once per change of front, never per frame
    void letGoOnFrontChange(bool active) {
        auto device = qApp->getKeyboardMouseDevice();
        if (!device) {
            return;
        }
        const Qt::MouseButtons letGo = heldbuttons::letGoOnFrontChange(*device, _active, active);
        if (letGo) {
            ++_forgotten;
            qCDebug(interfaceapp) << "FocusClick: the app" << (active ? "came back to the front" : "lost the front")
                << "and the camera let go of" << letGo;
        }
    }

    QPointer<QWidget> _view;
    QElapsedTimer _becameActive;
    bool _active { false };
    bool _armed { false };              // the app just came to the front and no press has arrived since
    Qt::MouseButton _held { Qt::NoButton };    // the kept press's button, until its release
    Qt::MouseButton _again { Qt::NoButton };   // the kept click's button, for a double click right behind it
    bool _passing { false };
    int _forgotten { 0 };               // times the camera's device held a button that was up (the self-test reads it)
    bool _selfTesting { false };        // the self-test's made-up double presses reach no window

    friend void selfTest(Watcher* watcher, QWidget* view, int mode);
};

// Counts the presses and releases that got past the watcher (it is installed first, so it is asked last).
class Probe : public QObject {
public:
    using QObject::QObject;
    int presses { 0 };
    int releases { 0 };
    int moves { 0 };
    int doubles { 0 };

protected:
    bool eventFilter(QObject*, QEvent* event) override {
        presses += event->type() == QEvent::MouseButtonPress;
        releases += event->type() == QEvent::MouseButtonRelease;
        moves += event->type() == QEvent::MouseMove;
        doubles += event->type() == QEvent::MouseButtonDblClick;
        return true;   // the test's clicks stop here: nothing in the world or the app sees them
    }
};

// For a walled test client only (DARKRIDE_FOCUS_CLICK_SELFTEST=1, 2 or 3): the watcher's rules run through the view's
// real event filters with made-up clicks, none of which reaches the app, the desktop's windows or a world. One line per
// case. 1: the rules, at the view's top-left corner. 2 and 3: one click to the front at the view's centre, where the
// kit has a box open: 2 wants it kept (a world's script's box), 3 wants it through (a box of the app's own).
void selfTest(Watcher* watcher, QWidget* view, int mode) {
    Probe probe;
    view->removeEventFilter(watcher);
    view->installEventFilter(&probe);
    view->installEventFilter(watcher);   // installed last = asked first
    QPointF at(2, 2);
    auto send = [&](QEvent::Type type, Qt::MouseButton button) {
        const bool down = type != QEvent::MouseButtonRelease;
        QMouseEvent event(type, at, screenPoint(view, at), type == QEvent::MouseMove ? Qt::NoButton : button,
            down ? Qt::MouseButtons(button) : Qt::MouseButtons(Qt::NoButton), Qt::NoModifier);
        QCoreApplication::sendEvent(view, &event);
    };
    auto click = [&](Qt::MouseButton button) {
        send(QEvent::MouseButtonPress, button);
        send(QEvent::MouseButtonRelease, button);
    };
    auto toFront = [&] {
        watcher->stateChanged(Qt::ApplicationInactive);
        watcher->stateChanged(Qt::ApplicationActive);
    };
    int cases = 0;
    int failed = 0;
    auto check = [&](const char* name, int presses, int releases, int moves = 0) {
        const bool ok = probe.presses == presses && probe.releases == releases && probe.moves == moves;
        ++cases;
        failed += !ok;
        qCDebug(interfaceapp).nospace() << "FocusClick self-test: " << (ok ? "PASS " : "FAIL ") << name << " (presses "
            << probe.presses << " of " << presses << ", releases " << probe.releases << " of " << releases << ", moves "
            << probe.moves << " of " << moves << ")";
        probe.presses = probe.releases = probe.moves = probe.doubles = 0;
    };

    auto checkCount = [&](const char* name, int got, int wanted) {
        const bool ok = got == wanted;
        ++cases;
        failed += !ok;
        qCDebug(interfaceapp).nospace() << "FocusClick self-test: " << (ok ? "PASS " : "FAIL ") << name << " (" << got
            << " of " << wanted << ")";
        probe.presses = probe.releases = probe.moves = probe.doubles = 0;
    };
    auto doubleClick = [&] {
        send(QEvent::MouseButtonPress, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, Qt::LeftButton);
        send(QEvent::MouseButtonDblClick, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, Qt::LeftButton);
    };
    watcher->_selfTesting = true;

    if (mode == 2 || mode == 3) {
        at = QPointF(view->width() / 2.0, view->height() / 2.0);
        qCDebug(interfaceapp) << "FocusClick self-test: at the view's centre the desktop says: a window"
            << Watcher::desktopSays("isPointOnWindow", at, false) << ", a world's window"
            << Watcher::desktopSays("isPointOnWorldWindow", at, true);
        toFront();
        click(Qt::LeftButton);
        if (mode == 2) {
            check("a click to the front on a world's box is kept", 0, 0);
        } else {
            check("a click to the front on a box of the app's own goes through", 1, 1);
        }
        doubleClick();
        checkCount("a double press over a box stays with the box", probe.doubles, 0);
    } else {
        click(Qt::LeftButton);
        check("control: a click while in front acts", 1, 1);
        toFront();
        click(Qt::LeftButton);
        check("the click that brings the app to the front is kept", 0, 0);
        click(Qt::LeftButton);
        check("the next click acts", 1, 1);
        toFront();
        click(Qt::RightButton);
        check("a right press on coming to the front goes through", 1, 1);
        click(Qt::LeftButton);
        check("and the left click after it acts", 1, 1);
        toFront();
        send(QEvent::MouseButtonPress, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, Qt::LeftButton);
        send(QEvent::MouseButtonDblClick, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, Qt::LeftButton);
        check("a double click to the front: the second half is a first press", 1, 1);
        toFront();
        watcher->_becameActive.invalidate();   // stands for "longer ago than the limit"
        click(Qt::LeftButton);
        check("brought forward another way, then a click: it acts", 1, 1);
        toFront();
        {
            QKeyEvent key(QEvent::KeyPress, Qt::Key_Shift, Qt::NoModifier);
            QCoreApplication::sendEvent(view, &key);
        }
        click(Qt::LeftButton);
        check("a key first, then a click: it acts", 1, 1);
        toFront();
        send(QEvent::MouseButtonPress, Qt::LeftButton);
        watcher->stateChanged(Qt::ApplicationInactive);
        watcher->stateChanged(Qt::ApplicationActive);
        watcher->_becameActive.invalidate();
        send(QEvent::MouseButtonRelease, Qt::LeftButton);
        check("to the back while the kept press is held: its release is not kept", 0, 1);
        toFront();
        send(QEvent::MouseButtonPress, Qt::LeftButton);
        send(QEvent::MouseMove, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, Qt::LeftButton);
        check("a move while the kept press is held is kept", 0, 0, 0);
        send(QEvent::MouseMove, Qt::LeftButton);
        check("control: a move after it goes through", 0, 0, 1);
        doubleClick();
        checkCount("a double press on open space goes on to the world", probe.doubles, 1);

        // the camera's device, handed a right press as the app hands it one; the moves go through the view's filters
        auto device = qApp->getKeyboardMouseDevice();
        if (device) {
            const QPointF inside = at;
            QMouseEvent press(QEvent::MouseButtonPress, at, screenPoint(view, at), Qt::RightButton, Qt::RightButton,
                Qt::NoModifier);
            device->mousePressEvent(&press);
            const int before = watcher->_forgotten;
            send(QEvent::MouseMove, Qt::RightButton);
            at = QPointF(-200, -200);   // outside the view
            send(QEvent::MouseMove, Qt::RightButton);
            at = QPointF(view->width() / 2.0, view->height() / 2.0);
            send(QEvent::MouseMove, Qt::RightButton);
            at = inside;
            send(QEvent::MouseMove, Qt::RightButton);
            checkCount("a held right-drag stays held: in the view, outside it and back", watcher->_forgotten - before, 0);
            send(QEvent::MouseMove, Qt::NoButton);
            checkCount("a button let go elsewhere is forgotten at the next move with none down",
                watcher->_forgotten - before, 1);
            send(QEvent::MouseMove, Qt::NoButton);
            checkCount("and only once", watcher->_forgotten - before, 1);

            // the app loses the front while the right button is held and moves still report it down (a posted press):
            // the camera lets go at once, and holds nothing after the app comes back
            device->mousePressEvent(&press);
            const int beforeFront = watcher->_forgotten;
            watcher->stateChanged(Qt::ApplicationInactive);
            checkCount("losing the front lets go of a held right button", watcher->_forgotten - beforeFront, 1);
            watcher->stateChanged(Qt::ApplicationActive);
            watcher->_becameActive.invalidate();
            send(QEvent::MouseMove, Qt::RightButton);
            checkCount("and the camera holds nothing after it comes back",
                int(device->forgetMouseButtonsNotIn(Qt::NoButton)), 0);
            // a press the device took while the app was in the back is let go when it comes back
            watcher->stateChanged(Qt::ApplicationInactive);
            device->mousePressEvent(&press);
            watcher->stateChanged(Qt::ApplicationActive);
            watcher->_becameActive.invalidate();
            checkCount("coming back lets go of a button held from the back", watcher->_forgotten - beforeFront, 2);
            device->forgetMouseButtonsNotIn(Qt::NoButton);   // whatever the cases left
        }
    }
    watcher->_selfTesting = false;

    qCDebug(interfaceapp).nospace() << "FocusClick self-test: " << (failed ? "FAILED" : "ALL PASS") << " (mode " << mode
        << ", " << cases << " cases, " << failed << " failed)";
    view->removeEventFilter(&probe);
    watcher->stateChanged(QGuiApplication::applicationState());
}

}

void focusclick::install(QWidget* view) {
    auto watcher = new Watcher(view);
    view->installEventFilter(watcher);
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, watcher, [watcher](Qt::ApplicationState state) {
        watcher->stateChanged(state);
    });
    const int mode = qEnvironmentVariableIntValue("DARKRIDE_FOCUS_CLICK_SELFTEST");
    if (mode >= 1 && mode <= 3) {
        QTimer::singleShot(mode == 1 ? 10000 : 20000, watcher, [watcher, view, mode] { selfTest(watcher, view, mode); });
    }
}
