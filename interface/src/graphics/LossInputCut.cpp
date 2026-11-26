//
//  LossInputCut.cpp
//  interface/src/graphics
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The app-wide input cut after a lost picture (LossInputCut.h).
//

#include "LossInputCut.h"

#include <atomic>

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtGui/QWindow>
#include <QtWidgets/QDialog>
#include <QtWidgets/QWidget>

namespace {

QPointer<QDialog> lossDialog;           // main thread only
std::atomic<bool> inputCut { false };   // written once, on the main thread, at the install; read from any thread

bool insideLossDialog(const QObject* receiver) {
    const QDialog* dialog = lossDialog.data();
    if (dialog == nullptr || receiver == nullptr) {
        return false;
    }
    if (receiver->isWidgetType()) {
        return static_cast<const QWidget*>(receiver)->window() == dialog;
    }
    if (receiver->isWindowType()) {
        return receiver == dialog->windowHandle();
    }
    return false;
}

class Filter : public QObject {
public:
    explicit Filter(QObject* parent) : QObject(parent) {}

    bool eventFilter(QObject* receiver, QEvent* event) override {
        switch (event->type()) {
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
            case QEvent::MouseButtonDblClick:
            case QEvent::MouseMove:
            case QEvent::Wheel:
            case QEvent::TouchBegin:
            case QEvent::TouchUpdate:
            case QEvent::TouchEnd:
            case QEvent::TouchCancel:
            case QEvent::TabletPress:
            case QEvent::TabletMove:
            case QEvent::TabletRelease:
            case QEvent::NativeGesture:
            case QEvent::Gesture:
            case QEvent::GestureOverride:
            case QEvent::KeyPress:
            case QEvent::KeyRelease:
            case QEvent::ShortcutOverride:
            case QEvent::Shortcut:
            case QEvent::InputMethod:
            case QEvent::ContextMenu:
            case QEvent::DragEnter:
            case QEvent::DragMove:
            case QEvent::DragLeave:
            case QEvent::Drop:
            case QEvent::FileOpen:   // a link or a file opened from outside (the Dock, a browser): it would move the
                                     // app to another world behind the picture; its receiver is the app object
                if (insideLossDialog(receiver)) {
                    return false;   // the closing dialog's own input: as always
                }
                event->accept();   // taken: it goes no further (a drag is thereby refused)
                return true;
            default:
                return false;
        }
    }
};

}   // namespace

bool losscut::install(QCoreApplication* app) {
    if (app == nullptr || inputCut.load()) {
        return false;
    }
    inputCut.store(true);
    app->installEventFilter(new Filter(app));
    return true;
}

bool losscut::isOn() {
    return inputCut.load();
}

void losscut::dialogIs(QDialog* dialog) {
    lossDialog = dialog;
}
