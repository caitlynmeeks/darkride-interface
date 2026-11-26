//
//  ScreenHooks.cpp
//  interface/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ScreenHooks.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QList>
#include <QtGui/QInputMethodEvent>
#include <QtGui/QKeyEvent>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>

#include <DependencyManager.h>

#include "Application.h"
#include "InterfaceLogging.h"
#include "KeyboardFocus.h"
#include "Keyboard.h"
#include "Panels.h"
#include "QmlDock.h"

namespace {
    QList<ScreenSlotHook*> slotHooks;   // main thread: made and deleted with their slots
    const int TEXT_LIMIT = 512;         // one commit: a phrase at most

    // whether a text box has the keyboard: the one the typed text would go to answers the input method's question
    // (KeyboardFocus::deliverInputMethodEvent: the overlay's field, else the focused page's)
    bool textBoxHasKeyboard() {
        QInputMethodQueryEvent query(Qt::ImEnabled);
        return qApp->getKeyboardFocus().deliverInputMethodEvent(&query);   // true only when a field answered
    }

    bool keyAllowed(int key, Qt::KeyboardModifiers modifiers) {
        if (modifiers == Qt::NoModifier) {
            switch (key) {
                case Qt::Key_Backspace: case Qt::Key_Delete: case Qt::Key_Return: case Qt::Key_Enter:
                case Qt::Key_Left: case Qt::Key_Right: case Qt::Key_Up: case Qt::Key_Down:
                    return true;
                default:
                    return false;
            }
        }
        if (modifiers == Qt::ControlModifier) {
            return key == Qt::Key_A || key == Qt::Key_C || key == Qt::Key_X || key == Qt::Key_V;
        }
        return false;
    }
}

ScreenSlotHook::ScreenSlotHook(QObject* slot) : QObject(slot) {
    slotHooks.append(this);
}

ScreenSlotHook::~ScreenSlotHook() {
    slotHooks.removeAll(this);
}

void ScreenSlotHook::lowerAll() {
    for (ScreenSlotHook* hook : slotHooks) {
        QObject* slot = hook->parent();
        if (slot && slot->property("keyboardRaised").toBool()) {
            slot->setProperty("keyboardRaised", false);
            // typing ends there, as Done does on a phone: the text box in this slot gives up its focus, so the next
            // press on the same box is a focus change again and raises the keyboard (a box that kept its focus hears
            // nothing new: vr, 11-26). A web page's own box keeps the page's focus: not handled here
            auto item = qobject_cast<QQuickItem*>(slot);
            QQuickWindow* window = item ? item->window() : nullptr;
            QQuickItem* focused = window ? window->activeFocusItem() : nullptr;
            if (focused && focused != item && item->isAncestorOf(focused)) {
                QInputMethodQueryEvent query(Qt::ImEnabled);
                QCoreApplication::sendEvent(focused, &query);
                if (query.value(Qt::ImEnabled).toBool() && !QmlDock::holdsWebView(focused)) {
                    focused->setFocus(false);
                }
            }
        }
    }
}

void ScreenSlotHook::closeWanted() {
    Panels::screenCloseWanted();
}

void ScreenSlotHook::keyboardRaisedChanged() {
    QObject* slot = parent();
    auto keyboard = DependencyManager::get<Keyboard>();
    if (slot && keyboard && qApp->isHMDMode()) {
        keyboard->setRaised(slot->property("keyboardRaised").toBool());
    }
}

void ScreenKeysHook::commitText(const QString& text) {
    if (text.isEmpty() || text.size() > TEXT_LIMIT) {
        return;
    }
    QInputMethodEvent commit;
    commit.setCommitString(text);
    if (!qApp->getKeyboardFocus().deliverInputMethodEvent(&commit)) {
        qCDebug(interfaceapp) << "Screen keys: text with no text box to take it, dropped";   // never the text
    }
}

void ScreenKeysHook::keyPressed(int key, int modifiers) {
    const Qt::KeyboardModifiers held = Qt::KeyboardModifiers(modifiers);
    if (!keyAllowed(key, held)) {
        qCDebug(interfaceapp) << "Screen keys: a key that isn't one of the keyboard's, dropped";
        return;
    }
    if (!textBoxHasKeyboard()) {
        return;   // Copy, Paste or Backspace with no text box would land wherever the app's keys go
    }
    // as the in-world keyboard types (Keyboard::handleTriggerBegin): a press and a release, posted to the app
    QCoreApplication::postEvent(qApp, new QKeyEvent(QEvent::KeyPress, key, held));
    QCoreApplication::postEvent(qApp, new QKeyEvent(QEvent::KeyRelease, key, held));
}

void ScreenKeysHook::hideWanted() {
    if (auto keyboard = DependencyManager::get<Keyboard>()) {
        keyboard->setRaised(false);
    }
    ScreenSlotHook::lowerAll();
}
