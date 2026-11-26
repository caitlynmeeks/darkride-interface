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
#include "ScreenKeysLine.h"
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
                if (query.value(Qt::ImEnabled).toBool() && !ScreenKeysLine::inWebView(focused) &&
                    !QmlDock::holdsWebView(focused)) {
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

void ScreenKeysHook::replaceWord(const QString& text, int typed) {
    if (text.isEmpty() || text.size() > TEXT_LIMIT || typed < 1 || typed >= text.size()) {
        return;
    }
    // one turn later, as text is (commitText): the box is asked about its text and caret in the same call that
    // commits, so nothing can move between the check and the commit. A password box is never asked for its text (its
    // hints first). What a box says stays here: never logged or kept
    QMetaObject::invokeMethod(this, [text, typed] {
        const KeyboardFocus::TypingTarget target = checkedTarget();
        auto& focus = qApp->getKeyboardFocus();
        QInputMethodQueryEvent kind(Qt::ImHints);
        if (!target.field || !focus.deliverTo(target, &kind)) {
            qCDebug(interfaceapp) << "Screen keys: a suggestion with no text box the keyboard names, dropped";
            return;
        }
        const int hints = kind.value(Qt::ImHints).toInt();
        if (ScreenKeysLine::forField(hints).password) {
            qCDebug(interfaceapp) << "Screen keys: a suggestion for a password box, dropped";
            return;
        }
        QInputMethodQueryEvent query(Qt::ImSurroundingText | Qt::ImCursorPosition | Qt::ImAnchorPosition);
        if (!focus.deliverTo(target, &query)) {
            return;
        }
        const QVariant anchor = query.value(Qt::ImAnchorPosition);
        const QVariant cursor = query.value(Qt::ImCursorPosition);
        const ScreenKeysLine::Commit commit = ScreenKeysLine::commitFor(query.value(Qt::ImSurroundingText).toString(),
            cursor.isValid() ? cursor.toInt() : -1, anchor.isValid() ? anchor.toInt() : -1, text, typed, hints);
        QInputMethodEvent event;
        event.setCommitString(commit.text, commit.replaceFrom, commit.replaceLength);
        if (commit.text.isEmpty() || !focus.deliverTo(target, &event)) {
            qCDebug(interfaceapp) << "Screen keys: a suggestion the text box didn't take, dropped";   // never the text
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
