//
//  Created by Bradley Austin Davis on 2018-01-04
//  Copyright 2013-2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//
#pragma once

#include <QtCore/QObject>
#include <QtCore/QSharedPointer>
#include <QtCore/QThread>
#include <QtCore/QWaitCondition>
#include <QtCore/QMutex>
#include <QtCore/QSize>

#include "TextureCache.h"

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// the Mac's panels when the 3D view is drawn with Vulkan (master plan entry 61; ../PanelPictures.h)
#include <atomic>
#include <memory>
class SharedSurfaceSource;   // libraries/shared, shared/SharedSurfaceSource.h
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Windows' panels when the 3D view is drawn with Vulkan (master plan entry 63; ../PanelPictures.h)
#include <atomic>
#include <memory>
class SharedSurfaceSource;   // libraries/shared, shared/SharedSurfaceSource.h
#endif

class QWindow;
class QTimer;
class QQuickWindow;
class QQuickItem;
class QOpenGLContext;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
class QSurface;
class QRhi;
#endif
class QQmlEngine;
class QQmlContext;

namespace hifi { namespace qml {

class OffscreenSurface;

namespace impl {

class RenderControl;
class RenderEventHandler;
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
class MetalRenderHandler;
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
class D3D11RenderHandler;
#endif

class SharedObject : public QObject {
    Q_OBJECT

    friend class RenderEventHandler;
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    friend class MetalRenderHandler;   // the render thread's handler when panels are drawn with Metal (MetalSurfaces.mm)
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    friend class D3D11RenderHandler;   // the render thread's handler when panels are drawn with Direct3D 11 for the Vulkan view (D3D11Surfaces.cpp)
#endif

public:
    static void setSharedContext(QOpenGLContext* context);
    static QOpenGLContext* getSharedContext();
    static TextureCache& getTextureCache();

    SharedObject();
    virtual ~SharedObject();

    void create(OffscreenSurface* surface);
    void setRootItem(QQuickItem* rootItem);
    void destroy();
    bool isQuit() const;

    QSize getSize() const;
    void setSize(const QSize& size);
    void setMaxFps(uint8_t maxFps);

    QQuickWindow* getWindow() { return _quickWindow; }
    QQuickItem* getRootItem() { return _rootItem; }
    QQmlContext* getContext() { return _qmlContext; }
    void setProxyWindow(QWindow* window);

    void pause();
    void resume();
    bool isPaused() const;
    bool fetchTexture(TextureAndFence& textureAndFence);
    void addToDeletionList(QObject* object);
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The producer of this panel's shared pictures, for the 3D side to name on the panel's texture; null when the
    // panels are drawn with OpenGL (every run but a Vulkan one) and before the panel's render thread exists. Not
    // virtual. Asked when a panel's surface is made or changed, never per frame.
    std::shared_ptr<SharedSurfaceSource> sharedSurfaceSource() const;
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // The same on Windows, for a run whose panels are drawn with Direct3D 11 (panelsOnDirect3D()): the handler's own
    // pool, the one whose pictures the 3D view imports; null in every other run. Not virtual.
    std::shared_ptr<SharedSurfaceSource> sharedSurfaceSource() const;
#endif

private:
    bool event(QEvent* e) override;

    bool preRender(bool sceneGraphSync);
    void shutdownRendering(const QSize& size);
    // Called by the render event handler, from the render thread
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // fallbackSurface: the canvas's own offscreen surface, the render interface's fallback (entry 23, Amendment A)
    void initializeRenderControl(QOpenGLContext* context, QSurface* fallbackSurface);
#else
    void initializeRenderControl(QOpenGLContext* context);
#endif
    void releaseTextureAndFence();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QSize getPixelSize() const;   // the render target's size, in pixels: the surface's size at Qt's pixel ratio
    void setRenderTarget(uint32_t fbo, uint32_t texture, const QSize& size);   // Qt's target round the texture
#else
    void setRenderTarget(uint32_t fbo, const QSize& size);
#endif

    QQmlEngine* acquireEngine(OffscreenSurface* surface);
    void releaseEngine(QQmlEngine* engine);

    void requestRender();
    void requestRenderSync();
    void wait();
    void wake();
    void onInitialize();
    void onRender();
    void onTimer();
    void onAboutToQuit();
    void updateTextureAndFence(const TextureAndFence& newTextureAndFence);

    QList<QPointer<QObject>> _deletionList;

    // Texture management
    TextureAndFence _latestTextureAndFence { 0, 0 };
    QQuickItem* _rootItem { nullptr };
    QQuickWindow* _quickWindow { nullptr };
    QQmlContext* _qmlContext { nullptr };
    mutable QMutex _mutex;
    QWaitCondition _cond;

    QWindow* _proxyWindow { nullptr };
    RenderControl* _renderControl { nullptr };
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QRhi* _rhi { nullptr };   // the render interface the window draws through, made on the canvas's context and surface, ours to delete after the render control
#endif
    RenderEventHandler* _renderObject { nullptr };

    QTimer* _renderTimer { nullptr };
    QThread* _renderThread { nullptr };

    uint64_t _lastRenderTime { 0 };
    QSize _size { 100, 100 };
    uint8_t _maxFps { 120 };

    bool _renderRequested { false };
    bool _syncRequested { false };
    bool _quit { false };
    bool _paused { false };

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // THE LAST MEMBER, so that no other member's place moves. The render thread's handler when this run's panels
    // are drawn with Metal (panelsOnMetal()); null in every other run, where _renderObject above is the handler as
    // always and this is never read. Written once on the main thread before the render thread starts, and set back
    // to null there when the handler is handed to its thread for deletion.
    std::atomic<MetalRenderHandler*> _metalRenderObject { nullptr };
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // THE LAST MEMBER on Windows, so that no other member's place moves. The render thread's handler when this run's
    // panels are drawn with Direct3D 11 (panelsOnDirect3D()); null in every other run, where _renderObject above is
    // the handler as always and this is never read. Written once on the main thread before the render thread starts,
    // and set back to null there before the handler is deleted.
    std::atomic<D3D11RenderHandler*> _d3d11RenderObject { nullptr };
#endif
};

}  // namespace impl
}}  // namespace hifi::qml
