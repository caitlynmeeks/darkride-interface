//
//
//  Created by Bradley Austin Davis on 2015/12/03
//  Derived from interface/src/GLCanvas.cpp created by Stephen Birarda on 8/14/13.
//  Copyright 2013-2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "GLWidget.h"

#include "Config.h"

#include <mutex>

#include <QtGlobal>
#include <QtCore/QMimeData>
#include <QtCore/QUrl>
#include <QtCore/QCoreApplication>

#include <QtGui/QKeyEvent>
#include <QtGui/QPaintEngine>
#include <QtGui/QWindow>

#include "Context.h"
#include "GLHelpers.h"
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include "GLLogging.h"
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_WIN)
#include <QtGui/QPlatformSurfaceEvent>   // the view without OpenGL: its window's two moments (event())
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_MACOS)
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/QPlatformSurfaceEvent>
#endif

class GLPaintEngine : public QPaintEngine {
    bool begin(QPaintDevice *pdev) override { return true; }
    bool end() override { return true; } 
    void updateState(const QPaintEngineState &state) override { }
    void drawPixmap(const QRectF &r, const QPixmap &pm, const QRectF &sr) override { }
    Type type() const override { return OpenGL2; }
};

GLWidget::GLWidget() {
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAutoFillBackground(false);
    grabGesture(Qt::PinchGesture);
    setAcceptDrops(true);
    _paintEngine = new GLPaintEngine();
}

GLWidget::~GLWidget() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_MACOS)
    gl::setViewChangeContextUpdate(nullptr);
#endif
    delete _paintEngine;
    _paintEngine = nullptr;
}

int GLWidget::getDeviceWidth() const {
    return width() * (windowHandle() ? (float)windowHandle()->devicePixelRatio() : 1.0f);
}

int GLWidget::getDeviceHeight() const {
    return height() * (windowHandle() ? (float)windowHandle()->devicePixelRatio() : 1.0f);
}

void GLWidget::createContext(QOpenGLContext* shareContext) {
    _context = new gl::Context();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    makeWindowAnOpenGLSurface();
#endif
    _context->setWindow(windowHandle());
    _context->create(shareContext);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_MACOS)
    gl::setViewChangeContextUpdate([this] { _context->updateForViewChange(); });
#endif
    _context->makeCurrent();
    _context->clear();
    _context->doneCurrent();
}

void GLWidget::swapBuffers() {
    if (!_context) {
        return;   // the view without OpenGL (makeViewWithoutOpenGL)
    }
    _context->swapBuffers();
}

bool GLWidget::makeCurrent() {
    if (!_context) {
        return false;   // the view without OpenGL
    }
    gl::Context::makeCurrent(_context->qglContext(), windowHandle());
    return _context->makeCurrent();
}

QOpenGLContext* GLWidget::qglContext() {
    return _context ? _context->qglContext() : nullptr;
}

void GLWidget::doneCurrent() {
    if (!_context) {
        return;   // the view without OpenGL
    }
    _context->doneCurrent();
}

void GLWidget::makeViewWithoutOpenGL() {
    _viewWithoutOpenGL = true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_MACOS)
    // makeWindowAnOpenGLSurface's sequence, for a Metal surface: the QWindow object stays, and with it every
    // windowHandle() the callers hold; its native side is made again. Main thread, with no present under way
    // (before the present thread exists, or under the view-change guard).
    QWindow* window = windowHandle();
    if (!window) {
        winId();
        window = windowHandle();
    }
    _remakingWindow = true;
    window->destroy();
    window->setSurfaceType(QSurface::MetalSurface);
    window->create();
    window->setVisible(true);   // destroy() hid it and create() does not show it again
    winId();                    // the widget dropped its window id when the surface went: taken again
    _remakingWindow = false;
    qCDebug(glLogging) << "view window made again as a Metal surface, no OpenGL context:" << window->surfaceType();
#else
    // the window stays as Qt made it: its native handle exists before a surface is asked for on it
    winId();
#endif
}

void GLWidget::setViewWindowHooks(std::function<void()> windowGoing, std::function<void(QWindow*)> windowCame) {
    _viewWindowGoing = std::move(windowGoing);
    _viewWindowCame = std::move(windowCame);
}

void GLWidget::endViewWithoutOpenGL() {
    _viewWithoutOpenGL = false;
    _viewWindowGoing = nullptr;
    _viewWindowCame = nullptr;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void GLWidget::makeWindowAnOpenGLSurface() {
    // Qt 6 creates a widget's native window as a raster surface on every platform, which QOpenGLContext::makeCurrent
    // refuses (Qt 5 created it GL-capable, so this view worked unchanged; the first Qt 6 launch on Windows failed the
    // same way, 11-05), and a surface type set after the creation is not enough:
    // the Cocoa plugin set the view up for raster drawing, and AppKit traps in -[NSOpenGLContext update] on the
    // present thread (run 3, 11-04). So the window's native side is made again as an OpenGL surface, the way the
    // offscreen context's own window is made (gl::OffscreenContext::create); the QWindow object, and so every
    // windowHandle() the callers hold, stays the same. Main thread, with no present under way (before the present
    // thread exists, or under the view-change guard).
    QWindow* window = windowHandle();
    _remakingWindow = true;
    window->destroy();
    window->setSurfaceType(QSurface::OpenGLSurface);
    window->setFormat(getDefaultOpenGLSurfaceFormat());
    window->create();
    // destroy() hid the window and create() doesn't show it again (Qt restores that only when a window changes
    // screen): shown again here, else the view is never exposed and Qt's Cocoa GL skips every flush (run 4, 11-04)
    window->setVisible(true);
    // the widget dropped its window id when the surface went (QWidget's SurfaceAboutToBeDestroyed handling): taken
    // again, so its native-window bookkeeping matches the window it has
    winId();
    _remakingWindow = false;
    qCDebug(glLogging) << "view window made again as an OpenGL surface:" << window->surfaceType() << window->format().majorVersion() << window->format().minorVersion() << window->format().profile();
    // A screen change outside the main window's own events (the window dragged to another display, a display's
    // parameters changed) is a view change too: the guard runs the context's update for it. Per QWindow object (this
    // runs once per object: at the context's creation, and for each window Qt replaces), so no unique-connection
    // flag, which Qt refuses for a lambda anyway (run 12's warning).
#if defined(Q_OS_MACOS)
    // (macOS only: the context's update on a view change is the NSOpenGLContext's)
    connect(window, &QWindow::screenChanged, this, [](QScreen*) { gl::ViewChangeGuard guard(0); });
#endif
}

#endif
bool GLWidget::event(QEvent* event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_WIN)
    // The view without OpenGL (makeViewWithoutOpenGL): the two moments of the macOS branch below. The window stays
    // as Qt made it here, so nothing is made again: the old surface is let go, the new handle's surface is taken.
    // With OpenGL (every launch unless another backend was chosen at start-up) this is one test of a bool.
    if (_viewWithoutOpenGL && !_remakingWindow) {
        if (event->type() == QEvent::PlatformSurface) {
            if (static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                qCDebug(glLogging) << "view window about to be destroyed: its surface is let go";
                if (_viewWindowGoing) {
                    _viewWindowGoing();
                }
            }
        } else if (event->type() == QEvent::WinIdChange && windowHandle()) {
            qCDebug(glLogging) << "view window replaced: its surface is taken";
            if (_viewWindowCame) {
                _viewWindowCame(windowHandle());
            }
        }
    }
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_MACOS)
    if (_context && !_remakingWindow) {
        if (event->type() == QEvent::PlatformSurface) {
            // Qt takes the view's window away (QWidget::setParent's recreate() when a texture-based widget joins the
            // main window): the context lets go of it before it is gone
            if (static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                qCDebug(glLogging) << "view window about to be destroyed under the context: let go";
                _context->replaceWindow(nullptr);
            }
        } else if (event->type() == QEvent::WinIdChange) {
            QWindow* window = windowHandle();
            if (window && window != _context->getWindow()) {
                // the new window: an OpenGL surface again, and the context's drawable, under the guard (which nests
                // inside the one the change itself runs under)
                gl::ViewChangeGuard guard(event->type());
                makeWindowAnOpenGLSurface();
                _context->replaceWindow(window);
                qCDebug(glLogging) << "view window replaced under the context: taken";
            }
        }
    } else if (_viewWithoutOpenGL && !_remakingWindow) {
        // The view without OpenGL (makeViewWithoutOpenGL): the same two moments. With an OpenGL context this
        // branch is never reached: the test above is the one that ran before it existed.
        if (event->type() == QEvent::PlatformSurface) {
            if (static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                qCDebug(glLogging) << "view window about to be destroyed: its surface is let go";
                if (_viewWindowGoing) {
                    _viewWindowGoing();
                }
            }
        } else if (event->type() == QEvent::WinIdChange && windowHandle()) {
            // the new window: a Metal surface again, under the guard, then the surface on it is taken
            gl::ViewChangeGuard guard(event->type());
            makeViewWithoutOpenGL();
            qCDebug(glLogging) << "view window replaced: its surface is taken";
            if (_viewWindowCame) {
                _viewWindowCame(windowHandle());
            }
        }
    }
#endif
    switch (event->type()) {
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        case QEvent::FocusIn:
        case QEvent::FocusOut:
        case QEvent::Resize:
        case QEvent::TouchBegin:
        case QEvent::TouchEnd:
        case QEvent::TouchUpdate:
        case QEvent::Gesture:
        case QEvent::Wheel:
        case QEvent::DragEnter:
        case QEvent::Drop:
            if (QCoreApplication::sendEvent(QCoreApplication::instance(), event)) {
                return true;
            }
            break;

        default:
            break;
    }
    return QWidget::event(event);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
bool GLWidget::nativeEvent(const QByteArray &eventType, void *message, qintptr *result) {
#else
bool GLWidget::nativeEvent(const QByteArray &eventType, void *message, long *result) {
#endif
#ifdef Q_OS_WIN32
    MSG* win32message = static_cast<MSG*>(message);
    switch (win32message->message) {
        case WM_ERASEBKGND:
            *result = 1L;
            return TRUE;

        default: 
            break;
    }
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

QPaintEngine* GLWidget::paintEngine() const {
    return _paintEngine;
}
