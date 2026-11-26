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
#include "VrScreen.h"

namespace {
    QList<ScreenSlotHook*> slotHooks;   // main thread: made and deleted with their slots
    const int TEXT_LIMIT = 512;         // one commit: a phrase at most

    // Where the keyboard's text or key goes: the field KeyboardFocus would type into now, only while the keyboard's
    // line still names it (VrScreen::keysTargetCurrent). If the focus moved, the page went or the box changed kind, the
    // line is told again and nothing is returned: this text or key goes nowhere, and the visitor sees the new line
    // before anything lands. The target returned is the one just checked, and the one delivered to
    KeyboardFocus::TypingTarget checkedTarget() {
        const KeyboardFocus::TypingTarget target = qApp->getKeyboardFocus().typingTarget();
        auto screen = DependencyManager::get<VrScreen>();
        if (!screen || !screen->keysTargetCurrent(target) || !target.field) {
            return KeyboardFocus::TypingTarget();
        }
        return target;
    }

    // whether an item is a web view or part of one. The item with the focus in a web page is the view itself or an
    // item the view made inside itself (which one is Qt's business and differs by version), so the item and everything
    // above it are asked
    bool inWebView(const QQuickItem* item) {
        for (; item; item = item->parentItem()) {
            if (item->inherits("QQuickWebEngineView")) {
                return true;
            }
        }
        return false;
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
                if (query.value(Qt::ImEnabled).toBool() && !inWebView(focused) && !QmlDock::holdsWebView(focused)) {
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
    // one turn later: the keyboard's own press is still being handled (under its Web entity renderer's lock), and what
    // the text lands in might open something of its own. Each text and key is one queued call, so they keep their order;
    // the check and the delivery happen together inside it
    QMetaObject::invokeMethod(this, [text] {
        const KeyboardFocus::TypingTarget target = checkedTarget();
        QInputMethodEvent commit;
        commit.setCommitString(text);
        if (!target.field || !qApp->getKeyboardFocus().deliverTo(target, &commit)) {
            qCDebug(interfaceapp) << "Screen keys: text with no text box the keyboard names, dropped";   // never the text
        }
    }, Qt::QueuedConnection);
}

void ScreenKeysHook::keyPressed(int key, int modifiers) {
    const Qt::KeyboardModifiers held = Qt::KeyboardModifiers(modifiers);
    if (!keyAllowed(key, held)) {
        qCDebug(interfaceapp) << "Screen keys: a key that isn't one of the keyboard's, dropped";
        return;
    }
    // one turn later, as text is (commitText)
    QMetaObject::invokeMethod(this, [key, held] {
        const KeyboardFocus::TypingTarget target = checkedTarget();
        if (!target.field) {
            return;   // no text box the keyboard names: Copy, Paste or Backspace aren't delivered
        }
        // a press and a release to the box's own window, which may hand one its field doesn't take to that window's own
        // items (a dialog's Return); never to the app's own keys, Build mode or a world's scripts
        auto& focus = qApp->getKeyboardFocus();
        QKeyEvent press(QEvent::KeyPress, key, held);
        if (!focus.deliverTo(target, &press)) {
            return;
        }
        QKeyEvent release(QEvent::KeyRelease, key, held);
        focus.deliverTo(target, &release);
    }, Qt::QueuedConnection);
}

void ScreenKeysHook::hideWanted() {
    if (auto keyboard = DependencyManager::get<Keyboard>()) {
        keyboard->setRaised(false);
    }
    ScreenSlotHook::lowerAll();
}
