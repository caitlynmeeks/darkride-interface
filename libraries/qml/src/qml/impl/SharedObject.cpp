//
//  Created by Bradley Austin Davis on 2018-01-04
//  Copyright 2013-2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "SharedObject.h"

#include <QtCore/qlogging.h>
#include <QtQuick/QQuickWindow>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtQuick/QQuickGraphicsDevice>
#include <QtQuick/QQuickRenderTarget>
#include <QtQuick/QSGRendererInterface>
#include <rhi/qrhi.h>            // Gui's private include set (Qt::GuiPrivate, libraries/qml/CMakeLists.txt)
#include <rhi/qrhi_platform.h>
#include <mutex>
#endif
#include <QtQuick/QQuickItem>
#include <QtQml/QQmlContext>
#include <QtQml/QQmlEngine>

#include <QtGui/QOpenGLContext>
#include <QPointer>

#include <NumericalConstants.h>
#include <shared/NsightHelpers.h>
#include <gl/QOpenGLContextWrapper.h>
#include <gl/GLHelpers.h>

#include "../OffscreenSurface.h"
#include "../Logging.h"

#include "Profiling.h"
#include "RenderControl.h"
#include "RenderEventHandler.h"
#include "TextureCache.h"

// THE MAC'S PANELS WHEN THE 3D VIEW IS DRAWN WITH VULKAN (master plan entry 61). In such a run (panelsOnMetal(),
// ../PanelPictures.h: one plain bool set once in main()) a panel is drawn by Qt Quick with Metal, by a
// MetalRenderHandler in place of the RenderEventHandler, and no OpenGL texture is ever handed out here. Every place
// below that differs tests panelsOnMetal() FIRST; the handler's atomic pointer is loaded only inside that branch. In
// every other run, and on every other platform and Qt, the lines are the ones that were here before.
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include "../PanelPictures.h"
#include "MetalSurfaces.h"
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// WINDOWS' PANELS WHEN THE 3D VIEW IS DRAWN WITH VULKAN (master plan entry 63): the twin of the above, in blocks of
// its own beside the Mac's (the Mac's lines are not changed by a byte). In such a run (panelsOnDirect3D(),
// ../PanelPictures.h: one plain bool set once in main()) a panel is drawn by Qt Quick with Direct3D 11, by a
// D3D11RenderHandler (D3D11Surfaces.h) in place of the RenderEventHandler. Every place below that differs tests
// panelsOnDirect3D() FIRST; the handler's atomic pointer is loaded only inside that branch. With OpenGL chosen on
// Windows each block is one load and one branch; the Mac and Qt 5 compile none of these lines.
#include "../PanelPictures.h"
#include "D3D11Surfaces.h"
#endif

// Time between receiving a request to render the offscreen UI actually triggering
// the render.  Could possibly be increased depending on the framerate we expect to
// achieve.
// This has the effect of capping the framerate at 200
static const int MIN_TIMER_MS = 5;

using namespace hifi::qml;
using namespace hifi::qml::impl;

TextureCache& SharedObject::getTextureCache() {
    static TextureCache offscreenTextures;
    return offscreenTextures;
}

#define OFFSCREEN_QML_SHARED_CONTEXT_PROPERTY "com.highfidelity.qml.gl.sharedContext"
void SharedObject::setSharedContext(QOpenGLContext* sharedContext) {
    qApp->setProperty(OFFSCREEN_QML_SHARED_CONTEXT_PROPERTY, QVariant::fromValue<void*>(sharedContext));
    if (QOpenGLContextWrapper::currentContext() != sharedContext) {
        qFatal("The shared context must be the current context when setting");
    }
}

QOpenGLContext* SharedObject::getSharedContext() {
    return static_cast<QOpenGLContext*>(qApp->property(OFFSCREEN_QML_SHARED_CONTEXT_PROPERTY).value<void*>());
}

SharedObject::SharedObject() {

    // Create render control
    _renderControl = new RenderControl();

    // Create a QQuickWindow that is associated with our render control.
    // This window never gets created or shown, meaning that it will never get an underlying native (platform) window.
    // NOTE: Must be created on the main thread so that OffscreenQmlSurface can send it events
    // NOTE: Must be created on the rendering thread or it will refuse to render,
    //       so we wait until after its ctor to move object/context to this thread.
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Qt 6: the scene graph is told to draw through OpenGL once, before the first QQuickWindow in the process (our
    // renderer samples the surfaces' GL textures directly; any other backend would be a copy per frame). This is the
    // right call only if no QQuickWindow was made before the first surface: main() is where it belongs (R2, to do).
    static std::once_flag graphicsApiOnce;
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // not in a run whose panels are drawn with Metal: main() named Metal already, and this would name OpenGL over it
    if (!panelsOnMetal())
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // not in a run whose panels are drawn with Direct3D 11: main() named Direct3D 11 already, and this would name
    // OpenGL over it
    if (!panelsOnDirect3D())
#endif
    std::call_once(graphicsApiOnce, [] { QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL); });
#endif
    QQuickWindow::setDefaultAlphaBuffer(true);
    _quickWindow = new QQuickWindow(_renderControl);
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Panels on Direct3D 11: Qt is told WHICH graphics card before the panel's renderer starts: the 3D view's card,
    // named once at start beside the run's value. Qt makes the device itself later, on the panel's own thread.
    if (panelsOnDirect3D() && !D3D11RenderHandler::prepareWindow(_quickWindow)) {
        qCWarning(qmlLogging) << "A panel's window could not be told its graphics card: no card was named";
    }
#endif
    _quickWindow->setFormat(getDefaultOpenGLSurfaceFormat());
    _quickWindow->setColor(QColor(255, 255, 255, 0));
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    // (Qt 6 always clears to the window's colour)
    _quickWindow->setClearBeforeRendering(true);
#endif


    QObject::connect(qApp, &QCoreApplication::aboutToQuit, this, &SharedObject::onAboutToQuit);
}

SharedObject::~SharedObject() {
    // After destroy returns, the rendering thread should be gone
    destroy();

    // _renderTimer is created with `this` as the parent, so need no explicit destruction
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Qt 6: the render control owns the QRhi it made from the canvas's context (setGraphicsDevice) and destroys it
    // in its destructor, making that context current (this thread holds the context again after the render
    // thread's quit): so the render control goes first, while the canvas and its context are still there (run 13,
    // 11-05: a makeCurrent on the freed context). Qt 5's render control touched no GL at destruction.
    if (_renderControl) {
        delete _renderControl;
        _renderControl = nullptr;
    }
    // the render interface after the control that drew through it and before the canvas it rests on goes with the
    // event handler: its destroy makes the context current on the canvas's surface, here on the main thread, where
    // onQuit moved them back
    if (_rhi) {
        delete _rhi;
        _rhi = nullptr;
    }
#endif
    // Destroy the event hand
    if (_renderObject) {
        delete _renderObject;
        _renderObject = nullptr;
    }
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The Metal handler (never both): the pointer is set to null FIRST, then the handler is deleted, both here on
    // the main thread, the only thread that reads the pointer for its pool (sharedSurfaceSource). Its render thread
    // has ended (destroy() above waited for it).
    if (panelsOnMetal()) {
        MetalRenderHandler* metal = _metalRenderObject.exchange(nullptr);
        delete metal;
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The Direct3D 11 handler (never both): the pointer is set to null FIRST, then the handler is deleted, both here
    // on the main thread, the only thread that reads the pointer for its pool (sharedSurfaceSource). Its render
    // thread has ended (destroy() above waited for it).
    if (panelsOnDirect3D()) {
        D3D11RenderHandler* direct3d = _d3d11RenderObject.exchange(nullptr);
        delete direct3d;
    }
#endif

    if (_renderControl) {
        delete _renderControl;
        _renderControl = nullptr;
    }

    // already deleted objects will be reset to null by QPointer so it should be safe just iterate here
    for (auto qmlObject : _deletionList) {
        if (qmlObject) {
            // manually delete not-deleted-yet qml items
            QQmlEngine::setObjectOwnership(qmlObject, QQmlEngine::CppOwnership);
            delete qmlObject;
        }
    }

    if (_rootItem) {
        delete _rootItem;
        _rootItem = nullptr;
    }

    if (_quickWindow) {
        _quickWindow->destroy();
        delete _quickWindow;
        _quickWindow = nullptr;
    }
    if (_qmlContext) {
        auto engine = _qmlContext->engine();
        delete _qmlContext;
        _qmlContext = nullptr;
        releaseEngine(engine);
    }
}

void SharedObject::create(OffscreenSurface* surface) {
    if (_rootItem) {
        qFatal("QML surface root item already set");
    }

    QObject::connect(_quickWindow, &QQuickWindow::focusObjectChanged, surface, &OffscreenSurface::onFocusObjectChanged);

    // Create a QML engine.
    auto qmlEngine = acquireEngine(surface);
    {
        PROFILE_RANGE(startup, "new QQmlContext");
        _qmlContext = new QQmlContext(qmlEngine->rootContext(), qmlEngine);
    }
    surface->onRootContextCreated(_qmlContext);
    emit surface->rootContextCreated(_qmlContext);

    if (!qmlEngine->incubationController()) {
        qmlEngine->setIncubationController(_quickWindow->incubationController());
    }
    _qmlContext->setContextProperty("offscreenWindow", QVariant::fromValue(_quickWindow));
}

void SharedObject::setRootItem(QQuickItem* rootItem) {
    if (_quit) {
        return;
    }

    _rootItem = rootItem;
    _rootItem->setSize(_quickWindow->size());

    // Create the render thread
    _renderThread = new QThread();
    _renderThread->setObjectName(objectName());
    _renderThread->start();

    // Create event handler for the render thread
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (panelsOnMetal()) {
        // made here, on the main thread, before any event reaches the render thread; _renderObject stays null
        _metalRenderObject.store(new MetalRenderHandler(this, _renderThread));
    } else
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (panelsOnDirect3D()) {
        // made here, on the main thread, before any event reaches the render thread; _renderObject stays null
        _d3d11RenderObject.store(new D3D11RenderHandler(this, _renderThread));
    } else
#endif
    _renderObject = new RenderEventHandler(this, _renderThread);
    QCoreApplication::postEvent(this, new OffscreenEvent(OffscreenEvent::Initialize));

    QObject::connect(_renderControl, &QQuickRenderControl::renderRequested, this, &SharedObject::requestRender);
    QObject::connect(_renderControl, &QQuickRenderControl::sceneChanged, this, &SharedObject::requestRenderSync);
}

void SharedObject::destroy() {
    // `destroy` is idempotent, it can be called multiple times without issues
    if (_quit) {
        return;
    }

    if (!_rootItem) {
        return;
    }

    _paused = true;
    if (_renderTimer) {
        _renderTimer->stop();
        QObject::disconnect(_renderTimer);
    }

    if (_renderControl) {
        QObject::disconnect(_renderControl);
    }

    QObject::disconnect(qApp);

    {
        QMutexLocker lock(&_mutex);
        _quit = true;
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (panelsOnMetal()) {
            if (MetalRenderHandler* metal = _metalRenderObject.load()) {
                QCoreApplication::postEvent(metal, new OffscreenEvent(OffscreenEvent::Quit), Qt::HighEventPriority);
            }
        } else
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (panelsOnDirect3D()) {
            if (D3D11RenderHandler* direct3d = _d3d11RenderObject.load()) {
                QCoreApplication::postEvent(direct3d, new OffscreenEvent(OffscreenEvent::Quit), Qt::HighEventPriority);
            }
        } else
#endif
        if (_renderObject) {
            QCoreApplication::postEvent(_renderObject, new OffscreenEvent(OffscreenEvent::Quit), Qt::HighEventPriority);
        }
    }
    // Block until the rendering thread has stopped
    // FIXME this is undesirable because this is blocking the main thread,
    // but I haven't found a reliable way to do this only at application
    // shutdown
    if (_renderThread) {
        _renderThread->wait();
        delete _renderThread;
        _renderThread = nullptr;
    }
}

#define SINGLE_QML_ENGINE 0

#if SINGLE_QML_ENGINE
static QQmlEngine* globalEngine{ nullptr };
static size_t globalEngineRefCount{ 0 };
#endif

QQmlEngine* SharedObject::acquireEngine(OffscreenSurface* surface) {
    PROFILE_RANGE(startup, "acquireEngine");
    Q_ASSERT(QThread::currentThread() == qApp->thread());

    QQmlEngine* result = nullptr;
    if (QThread::currentThread() != qApp->thread()) {
        qCWarning(qmlLogging) << "Cannot acquire QML engine on any thread but the main thread";
    }

#if SINGLE_QML_ENGINE
    if (!globalEngine) {
        Q_ASSERT(0 == globalEngineRefCount);
        globalEngine = new QQmlEngine();
        surface->initializeEngine(result);
    }
    ++globalEngineRefCount;
    result = globalEngine;
#else
    result = new QQmlEngine();
    surface->initializeEngine(result);
#endif

    return result;
}

void SharedObject::releaseEngine(QQmlEngine* engine) {
    Q_ASSERT(QThread::currentThread() == qApp->thread());
#if SINGLE_QML_ENGINE
    Q_ASSERT(0 != globalEngineRefCount);
    if (0 == --globalEngineRefCount) {
        globalEngine->deleteLater();
        globalEngine = nullptr;
    }
#else
    engine->deleteLater();
#endif
}

bool SharedObject::event(QEvent* e) {
    switch (static_cast<OffscreenEvent::Type>(e->type())) {
        case OffscreenEvent::Initialize:
            onInitialize();
            return true;

        case OffscreenEvent::Render:
            onRender();
            return true;

        default:
            break;
    }
    return QObject::event(e);
}

// Called by the render event handler, from the render thread
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void SharedObject::initializeRenderControl(QOpenGLContext* context, QSurface* fallbackSurface) {
    if (context->shareContext() != getSharedContext()) {
        qFatal("QML rendering context has no share context");
    }

    if (!nsightActive()) {
        // Qt 6: the render interface the window draws through is made here, on our context and the canvas's own
        // offscreen surface, and handed to the window. Made by Qt inside initialize() (the context given as the
        // graphics device) it brought a fallback offscreen surface of Qt's own, created on this thread: on Windows a
        // hidden window, which must be made on the GUI thread (a start-up crash one launch in three, 11-06); macOS
        // has a native offscreen surface and never minded. The canvas's surface is made on the main thread, and this
        // thread makes the context current on it round every frame already.
        QRhiGles2InitParams params;
        params.format = context->format();
        params.fallbackSurface = fallbackSurface;
        QRhiGles2NativeHandles native;
        native.context = context;
        _rhi = QRhi::create(QRhi::OpenGLES2, &params, {}, &native);
        if (!_rhi) {
            qFatal("QML render interface could not be made on the surface's context");
        }
        _quickWindow->setGraphicsDevice(QQuickGraphicsDevice::fromRhi(_rhi));
        _renderControl->initialize();
    }
}
#else
void SharedObject::initializeRenderControl(QOpenGLContext* context) {
    if (context->shareContext() != getSharedContext()) {
        qFatal("QML rendering context has no share context");
    }

    if (!nsightActive()) {
        _renderControl->initialize(context);
    }
}
#endif

void SharedObject::releaseTextureAndFence() {
    QMutexLocker lock(&_mutex);
    // If the most recent texture was unused, we can directly recycle it
    if (_latestTextureAndFence.first) {
        getTextureCache().releaseTexture(_latestTextureAndFence);
        _latestTextureAndFence = TextureAndFence{ 0, 0 };
    }
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Qt's own render target round the texture (Qt builds its depth-stencil; our FBO is unused): shape (A) gives it this
// frame's cache texture, shape (B) one fixed texture per surface size (RenderEventHandler, entry 21)
void SharedObject::setRenderTarget(uint32_t fbo, uint32_t texture, const QSize& size) {
    Q_UNUSED(fbo);
    _quickWindow->setRenderTarget(QQuickRenderTarget::fromOpenGLTexture(texture, size));
}

// Qt 6 draws the scene at the pixel ratio of the surface's render window (the proxy window; the desktop's is the main
// window, so 1.25 at Windows' 125 % and 2 on a Retina screen) and shows the target's pixels / that ratio of the scene.
// A target sized in the surface's own units showed only the scene's top-left part, enlarged by the ratio, while
// clicks are read in the surface's units: the sign-in page and the loading screen drawn off-centre, their buttons
// dead. (Qt 5 fitted the whole scene to the target.) So the target is the surface's size times the ratio Qt takes:
// the render window's, read on the render thread as Qt reads it for the same frame. Without a render window Qt takes
// the target's own ratio, left at 1
QSize SharedObject::getPixelSize() const {
    const QSize size = getSize();
    QWindow* renderWindow = QQuickRenderControl::renderWindowFor(_quickWindow);
    const qreal ratio = renderWindow ? renderWindow->devicePixelRatio() : 1.0;
    return ratio == 1.0 ? size : size * ratio;
}
#else
void SharedObject::setRenderTarget(uint32_t fbo, const QSize& size) {
    _quickWindow->setRenderTarget(fbo, size);
}
#endif

QSize SharedObject::getSize() const {
    QMutexLocker locker(&_mutex);
    return _size;
}

void SharedObject::setSize(const QSize& size) {
    if (getSize() == size) {
        return;
    }

    {
        QMutexLocker locker(&_mutex);
        _size = size;
    }
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // a panel that could not start at a size tries once more at the next: its tick compares this count (no lock)
    if (panelsOnMetal()) {
        if (MetalRenderHandler* metal = _metalRenderObject.load()) {
            metal->sizeChanged();
        }
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // a panel that could not start at a size tries once more at the next: its tick compares this count (no lock)
    if (panelsOnDirect3D()) {
        if (D3D11RenderHandler* direct3d = _d3d11RenderObject.load()) {
            direct3d->sizeChanged();
        }
    }
#endif

    qCDebug(qmlLogging) << "Offscreen UI resizing to " << size.width() << "x" << size.height();
    _quickWindow->setGeometry(QRect(QPoint(), size));
    _quickWindow->contentItem()->setSize(size);

    if (_rootItem) {
        _qmlContext->setContextProperty("surfaceSize", size);
        _rootItem->setSize(size);
    }

    requestRenderSync();
}

void SharedObject::setMaxFps(uint8_t maxFps) {
    QMutexLocker locker(&_mutex);
    _maxFps = maxFps;
}

bool SharedObject::preRender(bool sceneGraphSync) {
    QMutexLocker lock(&_mutex);
    if (_paused) {
        if (sceneGraphSync) {
            wake();
        }
        return false;
    }

    if (sceneGraphSync) {
        bool syncResult = true;
        if (!nsightActive()) {
            PROFILE_RANGE(render_qml_gl, "sync")
            syncResult = _renderControl->sync();
        }
        wake();
        if (!syncResult) {
            return false;
        }
    }

    return true;
}

void SharedObject::shutdownRendering(const QSize& size) {
    QMutexLocker locker(&_mutex);
    if (size != QSize()) {
        getTextureCache().releaseSize(size);
        if (_latestTextureAndFence.first) {
            getTextureCache().releaseTexture(_latestTextureAndFence);
        }
    }
    _renderControl->invalidate();
    wake();
}

bool SharedObject::isQuit() const {
    QMutexLocker locker(&_mutex);
    return _quit;
}

void SharedObject::requestRender() {
    if (_quit) {
        return;
    }
    _renderRequested = true;
}

void SharedObject::requestRenderSync() {
    if (_quit) {
        return;
    }
    _renderRequested = true;
    _syncRequested = true;
}

bool SharedObject::fetchTexture(TextureAndFence& textureAndFence) {
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // no OpenGL texture exists to hand out: the 3D side takes the panel's pictures from sharedSurfaceSource()
    if (panelsOnMetal()) {
        return false;
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // no OpenGL texture exists to hand out: the 3D side takes the panel's pictures from sharedSurfaceSource()
    if (panelsOnDirect3D()) {
        return false;
    }
#endif
    QMutexLocker locker(&_mutex);
    if (!_latestTextureAndFence.first) {
        return false;
    }
    textureAndFence = { 0, 0 };
    std::swap(textureAndFence, _latestTextureAndFence);
    return true;
}

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// THE MAIN THREAD ONLY, checked here: the handler is made (setRootItem), its pointer set to null and it is deleted
// (the destructor) on the main thread and nowhere else, so on this thread the pointer loaded below cannot be of a
// deleted handler. Off the main thread the answer is null and one warning. The pool's pointer inside the handler is
// set in its constructor and never assigned again, so the copy made here races no write. After quit: null.
std::shared_ptr<SharedSurfaceSource> SharedObject::sharedSurfaceSource() const {
    if (!panelsOnMetal()) {
        return nullptr;
    }
    if (!qApp) {
        return nullptr;   // the application object is gone (the app's last steps): no thread to compare, no warning
    }
    if (QThread::currentThread() != qApp->thread()) {
        qCWarning(qmlLogging) << "A panel's shared pictures were asked for off the main thread; not given";
        return nullptr;
    }
    if (_quit) {
        return nullptr;
    }
    const MetalRenderHandler* metal = _metalRenderObject.load();
    return metal ? metal->source() : nullptr;
}
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// THE MAIN THREAD ONLY, checked here: the handler is made (setRootItem), its pointer set to null and it is deleted
// (the destructor) on the main thread and nowhere else, so on this thread the pointer loaded below cannot be of a
// deleted handler. Off the main thread the answer is null and one warning. The pool's pointer inside the handler is
// set in its constructor and never assigned again, so the copy made here races no write. After quit: null.
std::shared_ptr<SharedSurfaceSource> SharedObject::sharedSurfaceSource() const {
    if (!panelsOnDirect3D()) {
        return nullptr;
    }
    if (!qApp) {
        return nullptr;   // the application object is gone (the app's last steps): no thread to compare, no warning
    }
    if (QThread::currentThread() != qApp->thread()) {
        qCWarning(qmlLogging) << "A panel's shared pictures were asked for off the main thread; not given";
        return nullptr;
    }
    if (_quit) {
        return nullptr;
    }
    const D3D11RenderHandler* direct3d = _d3d11RenderObject.load();
    return direct3d ? direct3d->source() : nullptr;
}
#endif

void SharedObject::addToDeletionList(QObject* object) {
    _deletionList.append(QPointer<QObject>(object));
}

void SharedObject::setProxyWindow(QWindow* window) {
    _proxyWindow = window;
    _renderControl->setRenderWindow(window);
}

void SharedObject::wait() {
    _cond.wait(&_mutex);
}

void SharedObject::wake() {
    _cond.wakeOne();
}

void SharedObject::onInitialize() {
    // Associate root item with the window.
    _rootItem->setParentItem(_quickWindow->contentItem());
    _renderControl->prepareThread(_renderThread);

    // Set up the render thread
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (panelsOnMetal()) {
        QCoreApplication::postEvent(_metalRenderObject.load(), new OffscreenEvent(OffscreenEvent::Initialize));
    } else
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (panelsOnDirect3D()) {
        QCoreApplication::postEvent(_d3d11RenderObject.load(), new OffscreenEvent(OffscreenEvent::Initialize));
    } else
#endif
    QCoreApplication::postEvent(_renderObject, new OffscreenEvent(OffscreenEvent::Initialize));

    requestRender();

    // Set up timer to trigger renders
    _renderTimer = new QTimer(this);
    QObject::connect(_renderTimer, &QTimer::timeout, this, &SharedObject::onTimer);

    _renderTimer->setTimerType(Qt::PreciseTimer);
    _renderTimer->setInterval(MIN_TIMER_MS);  // 5ms, Qt::PreciseTimer required
    _renderTimer->start();
}

void SharedObject::onRender() {
    PROFILE_RANGE(render_qml, __FUNCTION__);
    if (_quit) {
        return;
    }

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // one frame in flight: the tick starts no other until the panel's thread has ended this one
    if (panelsOnMetal()) {
        if (MetalRenderHandler* metal = _metalRenderObject.load()) {
            metal->frameStarted();
        }
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // one frame in flight: the tick starts no other until the panel's thread has ended this one
    if (panelsOnDirect3D()) {
        if (D3D11RenderHandler* direct3d = _d3d11RenderObject.load()) {
            direct3d->frameStarted();
        }
    }
#endif
    if (_syncRequested) {
        _renderControl->polishItems();
        QMutexLocker lock(&_mutex);
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (panelsOnMetal()) {
            QCoreApplication::postEvent(_metalRenderObject.load(), new OffscreenEvent(OffscreenEvent::RenderSync));
        } else
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (panelsOnDirect3D()) {
            // The handler cannot be null here: this function runs only for a Render event that onTimer posted, and
            // onTimer returns when there is no handler; the pointer is set once (setRootItem, before the timer
            // starts) and cleared only in the destructor. A null receiver would leave the wait below with nobody to
            // end it. The handler wakes the main thread on every way through its frame (D3D11Surfaces.cpp).
            QCoreApplication::postEvent(_d3d11RenderObject.load(), new OffscreenEvent(OffscreenEvent::RenderSync));
        } else
#endif
        QCoreApplication::postEvent(_renderObject, new OffscreenEvent(OffscreenEvent::RenderSync));
        // sync and render request, main and render threads must be synchronized
        wait();
        _syncRequested = false;
    } else {
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (panelsOnMetal()) {
            QCoreApplication::postEvent(_metalRenderObject.load(), new OffscreenEvent(OffscreenEvent::Render));
        } else
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (panelsOnDirect3D()) {
            QCoreApplication::postEvent(_d3d11RenderObject.load(), new OffscreenEvent(OffscreenEvent::Render));
        } else
#endif
        QCoreApplication::postEvent(_renderObject, new OffscreenEvent(OffscreenEvent::Render));
    }
    _renderRequested = false;
}

void SharedObject::onTimer() {
    getTextureCache().report();
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Panels on Metal: a tick only reads (atomics, no lock). A sync that is owed (a frame given up, or new surfaces
    // just made) is asked again; a frame starts only when a shared surface is free, no finished picture waits to be
    // taken, no new surfaces are being made, and the panel has not failed to start.
    if (panelsOnMetal()) {
        MetalRenderHandler* metal = _metalRenderObject.load();
        if (!metal) {
            return;
        }
        if (metal->takeRetrySync()) {
            requestRenderSync();
        }
        if (!_renderRequested || !metal->canStartFrame()) {
            return;
        }
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Panels on Direct3D 11: a tick only reads (atomics, no lock). A sync that is owed (a frame given up, or new
    // surfaces just made) is asked again; a frame starts only when a shared surface is free, no finished picture
    // waits to be taken, no new surfaces are being made, and the panel has not failed to start or been held.
    if (panelsOnDirect3D()) {
        D3D11RenderHandler* direct3d = _d3d11RenderObject.load();
        if (!direct3d) {
            return;
        }
        if (direct3d->takeRetrySync()) {
            requestRenderSync();
        }
        if (!_renderRequested || !direct3d->canStartFrame()) {
            return;
        }
    }
#endif
    if (!_renderRequested) {
        return;
    }

    {
        QMutexLocker locker(&_mutex);
        // Don't queue more than one frame at a time
        if (_latestTextureAndFence.first) {
            return;
        }

        if (!_maxFps) {
            return;
        }
        auto minRenderInterval = USECS_PER_SECOND / _maxFps;
        auto lastInterval = usecTimestampNow() - _lastRenderTime;
        // Don't exceed the framerate limit
        if (lastInterval < minRenderInterval) {
            return;
        }
    }

    QCoreApplication::postEvent(this, new OffscreenEvent(OffscreenEvent::Render));
}

void SharedObject::onAboutToQuit() {
    destroy();
}

void SharedObject::updateTextureAndFence(const TextureAndFence& newTextureAndFence) {
    QMutexLocker locker(&_mutex);
    // If the most recent texture was unused, we can directly recycle it
    if (_latestTextureAndFence.first) {
        getTextureCache().releaseTexture(_latestTextureAndFence);
        _latestTextureAndFence = { 0, 0 };
    }

    _latestTextureAndFence = newTextureAndFence;
}

// A paused surface costs no timer wakeups: its 5 ms render timer (onTimer, which checks for a requested render) is
// stopped with it and started again on resume. Both run on the main thread, the timer's own (the acquire and release
// operators, the surface cache, the VR screen's pool of kept surfaces, which stay paused for a whole headset session).
// A render requested while paused waits for the resume, which requests one anyway.
void SharedObject::pause() {
    _paused = true;
    if (_renderTimer) {
        _renderTimer->stop();
    }
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // a finished picture nobody took is not kept across a pause (the panel may come back as another page's): one
    // posted event, dropped on the panel's own thread
    if (panelsOnMetal()) {
        if (MetalRenderHandler* metal = _metalRenderObject.load()) {
            metal->paused();
        }
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // a finished picture nobody took is not kept across a pause (the panel may come back as another page's): one
    // posted event, dropped on the panel's own thread
    if (panelsOnDirect3D()) {
        if (D3D11RenderHandler* direct3d = _d3d11RenderObject.load()) {
            direct3d->paused();
        }
    }
#endif
}

void SharedObject::resume() {
    _paused = false;
    if (_renderTimer && !_quit) {
        _renderTimer->start();
    }
    requestRender();
}

bool SharedObject::isPaused() const {
    return _paused;
}
