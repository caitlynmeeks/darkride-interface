//
//  KeysOnScreen.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "KeysOnScreen.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QAction>   // Qt 6 keeps it in QtGui, Qt 5 in QtWidgets
#include <QtGui/QGuiApplication>
#include <QtGui/QInputMethodQueryEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QWheelEvent>
#include <QtQml/QQmlContext>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <QtQuickWidgets/QQuickWidget>
#endif

#include <DependencyManager.h>
#include <KeyEvent.h>
#include <MouseEvent.h>
#include <OffscreenUi.h>
#include <PathUtils.h>
#include <SettingHandle.h>
#include <WheelEvent.h>
#include <ui/Menu.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "scripting/ControllerScriptingInterface.h"
#include "ui/KeysOnScreenRow.h"
#include "ui/LoginDialog.h"

namespace {

// Under the settings' private group: a script from the network can neither read nor write it (SettingKey.cpp's
// protected prefixes); the visitor's own scripts can't either, since the item has no name in the menu's table
const char* const SETTING_KEY = "private/keysOnScreen";
const char* const MENU_LABEL = "Show Keys on Screen";
const char* const ITEM_NAME = "KeysOnScreen";

bool settingOn() {
    return Setting::Handle<bool>(QString::fromLatin1(SETTING_KEY), false).get();
}

void setSettingOn(bool on) {
    Setting::Handle<bool>(QString::fromLatin1(SETTING_KEY), false).set(on);
}

// The focused object takes text: a field in a panel (each panel's view is a window of its own on Qt 6; a widget
// holding a quick window on Qt 5), the overlay's or a focused web page's field (the GL view's input method filter
// answers for those: KeyboardFocus.cpp), a dialog's field, Build mode's Inspector fields. The input method's own
// question, so whatever takes text says so.
bool focusTakesText() {
    QObject* focus = QGuiApplication::focusObject();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    if (auto view = qobject_cast<QQuickWidget*>(QApplication::focusWidget())) {
        QQuickWindow* window = view->quickWindow();
        focus = window ? window->activeFocusItem() : nullptr;
    }
#endif
    if (!focus) {
        return false;
    }
    QInputMethodQueryEvent query(Qt::ImEnabled);
    QCoreApplication::sendEvent(focus, &query);
    return query.value(Qt::ImEnabled).toBool();
}

Qt::KeyboardModifiers modifiersOf(bool shift, bool control, bool meta, bool alt) {
    Qt::KeyboardModifiers modifiers;
    modifiers.setFlag(Qt::ShiftModifier, shift);
    modifiers.setFlag(Qt::ControlModifier, control);
    modifiers.setFlag(Qt::MetaModifier, meta);
    modifiers.setFlag(Qt::AltModifier, alt);
    return modifiers;
}

Qt::MouseButton buttonNamed(const QString& name) {
    if (name == QLatin1String("LEFT")) return Qt::LeftButton;
    if (name == QLatin1String("RIGHT")) return Qt::RightButton;
    if (name == QLatin1String("MIDDLE")) return Qt::MiddleButton;
    return Qt::NoButton;
}

// The display: on while the menu item is ticked and no headset is in use. Off, nothing is connected and nothing made.
class KeysDisplay : public QObject {
public:
    static KeysDisplay& instance() {
        static KeysDisplay* display = new KeysDisplay(qApp);
        return *display;
    }

    void setTicked(bool ticked) {
        _ticked = ticked;
        update();
    }

    // on or off as the tick and the headset say
    void update() {
        const bool wanted = _ticked && !qApp->isHMDMode();
        if (wanted == _on) {
            return;
        }
        _on = wanted;
        if (_on) {
            connectStream();
        } else {
            disconnectStream();
            removeDrawing();
        }
        qCDebug(interfaceapp) << "keys on screen:" << (_on ? "on" : "off");
    }

    bool isOn() const { return _on; }

    // every event, from either source, passes here: the rules that keep typed text off the screen come first
    template <typename Feed> void feed(Feed&& feedRow) {
        if (!_on) {
            return;
        }
        if (hidden()) {
            if (_row) {
                _row->clear();
                rearm();
            }
            return;
        }
        if (!_row) {
            makeDrawing();
            if (!_row) {
                return;
            }
        }
        feedRow(*_row, _clock.elapsed());
        rearm();
    }

private:
    // nothing is drawn while the sign-in page shows or the focused object takes text
    static bool hidden() { return LoginDialog::isShown() || focusTakesText(); }

    explicit KeysDisplay(QObject* parent) : QObject(parent) {
        _clock.start();
        _timer.setSingleShot(true);
        _timer.setTimerType(Qt::PreciseTimer);
        connect(&_timer, &QTimer::timeout, this, [this] {
            if (_row) {
                // the same rule as for every event: a key held back just before the sign-in page opened or a field
                // took the focus is never drawn after
                if (hidden()) {
                    _row->clear();
                } else {
                    _row->advance(_clock.elapsed());
                }
                rearm();
            }
        });
        // a headset put on or taken off
        connect(qApp, &Application::activeDisplayPluginChanged, this, [this] { update(); });
    }

    void connectStream() {
        auto controller = qobject_cast<ControllerScriptingInterface*>(
            DependencyManager::get<controller::ScriptingInterface>().data());
        if (!controller) {
            qCWarning(interfaceapp) << "keys on screen: the controller isn't there; nothing will show";
            return;
        }
        _connections << connect(controller, &ControllerScriptingInterface::keyPressEvent, this, [this](const KeyEvent& event) {
            feed([&event](KeysOnScreenRow& row, qint64 now) {
                // the keypad's flag too: Alt held with keypad digits is a Windows Alt code, which types
                Qt::KeyboardModifiers modifiers = modifiersOf(event.isShifted, event.isControl, event.isMeta, event.isAlt);
                modifiers.setFlag(Qt::KeypadModifier, event.isKeypad);
                row.keyPress(event.key, event.text, modifiers, event.isAutoRepeat, now);
            });
        });
        _connections << connect(controller, &ControllerScriptingInterface::keyReleaseEvent, this, [this](const KeyEvent& event) {
            feed([&event](KeysOnScreenRow& row, qint64 now) { row.keyRelease(event.key, event.isAutoRepeat, now); });
        });
        auto press = [this](const MouseEvent& event) {
            feed([&event](KeysOnScreenRow& row, qint64 now) {
                row.buttonPress(buttonNamed(event.button),
                                modifiersOf(event.isShifted, event.isControl, event.isMeta, event.isAlt), now);
            });
        };
        _connections << connect(controller, &ControllerScriptingInterface::mousePressEvent, this, press);
        _connections << connect(controller, &ControllerScriptingInterface::mouseDoublePressEvent, this, press);
        _connections << connect(controller, &ControllerScriptingInterface::mouseReleaseEvent, this, [this](const MouseEvent& event) {
            feed([&event](KeysOnScreenRow& row, qint64 now) { row.buttonRelease(buttonNamed(event.button), now); });
        });
        _connections << connect(controller, &ControllerScriptingInterface::wheelEvent, this, [this](const WheelEvent& event) {
            if (event.orientation != QLatin1String("VERTICAL")) {
                return;
            }
            feed([&event](KeysOnScreenRow& row, qint64 now) {
                row.wheel(event.delta, modifiersOf(event.isShifted, event.isControl, event.isMeta, event.isAlt), now);
            });
        });
    }

    void disconnectStream() {
        for (const auto& connection : _connections) {
            disconnect(connection);
        }
        _connections.clear();
    }

    // The row and its drawing, at the first event: the row goes to the drawing's own new context, not the shared
    // desktop context, so no world's window can reach it (worlds load no QML); the visitor's own QML could still find
    // it under the desktop root
    void makeDrawing() {
        auto offscreenUi = DependencyManager::get<OffscreenUi>();
        if (!offscreenUi) {
            return;
        }
#if defined(Q_OS_MAC)
        const auto system = KeysOnScreenRow::System::Mac;
#else
        const auto system = KeysOnScreenRow::System::Windows;
#endif
        _row = new KeysOnScreenRow(system, this);
        QPointer<KeysOnScreenRow> row = _row;
        offscreenUi->loadInNewContext(
            PathUtils::qmlUrl("darkride/KeysOnScreen.qml"),
            [this](QQmlContext*, QQuickItem* item) {
                if (item) {
                    item->setObjectName(ITEM_NAME);
                    _item = item;
                }
            },
            [row](QQmlContext* context) {
                if (context) {
                    context->setContextProperty("KeysOnScreenRow", row.data());
                }
            });
    }

    void removeDrawing() {
        _timer.stop();
        if (_item) {
            _item->setVisible(false);
            _item->deleteLater();
        }
        _item.clear();
        if (_row) {
            _row->deleteLater();
        }
        _row.clear();
    }

    // the next deadline, or none (then nothing runs at all)
    void rearm() {
        const qint64 next = _row ? _row->nextDeadline() : -1;
        if (next < 0) {
            _timer.stop();
            return;
        }
        _timer.start(static_cast<int>(std::max<qint64>(0, next - _clock.elapsed())));
    }

    bool _ticked { false };
    bool _on { false };
    QElapsedTimer _clock;
    QTimer _timer;
    QPointer<KeysOnScreenRow> _row;
    QPointer<QQuickItem> _item;
    QList<QMetaObject::Connection> _connections;
};

}  // namespace

void keysonscreen::addItem(QAction* action) {
    auto menu = qobject_cast<QMenu*>(action->parent());
    if (!menu) {
        delete action;
        return;
    }
    // one line above it, apart from the panels and layouts (QMenu's own separator: it has no name a script can find)
    menu->addSeparator();
    action->setText(QString::fromLatin1(MENU_LABEL));
    action->setCheckable(true);
    action->setChecked(settingOn());
    // the menu keeps no tick of its own for it: its setting is the only one, and no start triggers it from a saved tick
    action->setProperty(ui::Menu::TICK_NOT_SAVED, true);
    // triggered(bool): a click in the menu or its keyboard equivalent, never setChecked from code
    QObject::connect(action, &QAction::triggered, action, [](bool checked) {
        setSettingOn(checked);
        KeysDisplay::instance().setTicked(checked);
    });
    menu->addAction(action);
    KeysDisplay::instance().setTicked(settingOn());
}

void keysonscreen::editorTook(QEvent* event) {
    if (!event || !KeysDisplay::instance().isOn()) {
        return;
    }
    switch (event->type()) {
        case QEvent::KeyPress: {
            auto key = static_cast<QKeyEvent*>(event);
            KeysDisplay::instance().feed([key](KeysOnScreenRow& row, qint64 now) {
                row.keyPress(key->key(), key->text(), key->modifiers(), key->isAutoRepeat(), now);
            });
            break;
        }
        case QEvent::KeyRelease: {
            auto key = static_cast<QKeyEvent*>(event);
            KeysDisplay::instance().feed([key](KeysOnScreenRow& row, qint64 now) {
                row.keyRelease(key->key(), key->isAutoRepeat(), now);
            });
            break;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick: {
            auto mouse = static_cast<QMouseEvent*>(event);
            KeysDisplay::instance().feed([mouse](KeysOnScreenRow& row, qint64 now) {
                row.buttonPress(mouse->button(), mouse->modifiers(), now);
            });
            break;
        }
        case QEvent::MouseButtonRelease: {
            auto mouse = static_cast<QMouseEvent*>(event);
            KeysDisplay::instance().feed([mouse](KeysOnScreenRow& row, qint64 now) {
                row.buttonRelease(mouse->button(), now);
            });
            break;
        }
        case QEvent::Wheel: {
            auto wheel = static_cast<QWheelEvent*>(event);
            KeysDisplay::instance().feed([wheel](KeysOnScreenRow& row, qint64 now) {
                row.wheel(wheel->angleDelta().y(), wheel->modifiers(), now);
            });
            break;
        }
        default:
            break;
    }
}
