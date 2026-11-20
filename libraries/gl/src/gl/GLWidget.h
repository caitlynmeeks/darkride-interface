//
//  Created by Bradley Austin Davis on 2015/12/03
//  Derived from interface/src/GLCanvas.h created by Stephen Birarda on 8/14/13.
//  Copyright 2013-2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_GLWidget_h
#define hifi_GLWidget_h

#include <QtWidgets/QWidget>

#include <functional>

namespace gl {
    class Context;
}

class QOpenGLContext;
class QWindow;

/// customized canvas that simply forwards requests/events to the singleton application
class GLWidget : public QWidget {
    Q_OBJECT
    
public:
    GLWidget();
    ~GLWidget();
    int getDeviceWidth() const;
    int getDeviceHeight() const;
    QSize getDeviceSize() const { return QSize(getDeviceWidth(), getDeviceHeight()); }
    QPaintEngine* paintEngine() const override;
    void createContext(QOpenGLContext* shareContext = nullptr);
    bool makeCurrent();
    void doneCurrent();
    void swapBuffers();
    gl::Context* context() { return _context; }
    QOpenGLContext* qglContext();

    // A view that another graphics backend draws (the backend choice made at start-up, gpu/BackendChoice.h): it
    // gets no OpenGL context. makeViewWithoutOpenGL, in place of createContext: on macOS the view's window is made
    // again as a Metal surface (makeWindowAnOpenGLSurface's sequence); elsewhere it stays as Qt made it. From then
    // on makeCurrent, doneCurrent and swapBuffers do nothing and qglContext is null. The two hooks run on the main
    // thread when Qt takes the view's window away and when the view has its next one (a dock joining the main
    // window), so whoever draws to the view lets go of the old surface and takes the new.
    // endViewWithoutOpenGL: that backend could not start; the view is as before makeViewWithoutOpenGL, and
    // createContext makes it an OpenGL view as on every other launch. Start-up, main thread, all three.
    void makeViewWithoutOpenGL();
    void setViewWindowHooks(std::function<void()> windowGoing, std::function<void(QWindow*)> windowCame);
    void endViewWithoutOpenGL();


protected:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    virtual bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;   // Qt 6's result type
#else
    virtual bool nativeEvent(const QByteArray &eventType, void *message, long *result) override;
#endif
    virtual bool event(QEvent* event) override;
    gl::Context* _context { nullptr };
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The view's window made again as an OpenGL surface (Qt 6 creates a widget's window as a raster one, on every
    // platform), at the context's creation and, on macOS, whenever Qt replaces the window (QWidget::setParent's
    // recreate() for a texture-based widget in the main window); on macOS the guard round screen changes is
    // connected here too.
    void makeWindowAnOpenGLSurface();
    bool _remakingWindow { false };
#endif
    bool _viewWithoutOpenGL { false };
    std::function<void()> _viewWindowGoing;
    std::function<void(QWindow*)> _viewWindowCame;

private:
    QPaintEngine* _paintEngine { nullptr };
    bool _vsyncSupported { false };
};

#endif // hifi_GLCanvas_h
