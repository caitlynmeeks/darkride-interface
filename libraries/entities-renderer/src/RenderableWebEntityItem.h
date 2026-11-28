//
//  Created by Bradley Austin Davis on 2015/05/12
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_RenderableWebEntityItem_h
#define hifi_RenderableWebEntityItem_h

#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtCore/QUuid>
#include <WebEntityItem.h>
#include "RenderableEntityItem.h"

// A Web entity's panel that could not start is let go and shows a card (WebPanelFailedStart.h). Only where a panel
// can fail that way: the Mac with Qt 6, and there only in a run whose app has given setPanelStartOperator a function
// (a run that draws with Vulkan). Everywhere else none of it is compiled, or none of it is made.
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#define TIVOLI_WEB_PANEL_FAILED_START 1
#include <atomic>
#include <memory>
#include <QtCore/QSize>
#include "WebPanelFailedStart.h"
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Windows' twin (master plan entry 63, N5c): the same parts, in a run whose panels are drawn with Direct3D 11 for a
// Vulkan view. No member is added: the ones under the name below are the Mac's.
#define TIVOLI_WEB_PANEL_FAILED_START 1
#include <atomic>
#include <memory>
#include <QtCore/QSize>
#include "WebPanelFailedStart.h"
#endif

class OffscreenQmlSurface;
class PointerEvent;

namespace render { namespace entities {

class WebEntityRenderer : public TypedEntityRenderer<WebEntityItem> {
    Q_OBJECT
    using Parent = TypedEntityRenderer<WebEntityItem>;
    friend class EntityRenderer;

public:
    WebEntityRenderer(const EntityItemPointer& entity);
    ~WebEntityRenderer();

    Q_INVOKABLE void hoverEnterEntity(const PointerEvent& event);
    Q_INVOKABLE void hoverLeaveEntity(const PointerEvent& event);
    Q_INVOKABLE void handlePointerEvent(const PointerEvent& event);

    static const QString QML;
    static const char* URL_PROPERTY;

    // The quit: every live Web entity's page is let go now (main thread, once, from the app's shutdown), and no
    // renderer makes a page after it. The number of pages let go.
    static int releaseAllWebSurfacesForQuit();

    // appOwned: a local Web entity that no world made (the app's own, or one of the person's own scripts')
    static void setAcquireWebSurfaceOperator(std::function<void(const QString&, bool, bool, QSharedPointer<OffscreenQmlSurface>&, bool&)> acquireWebSurfaceOperator) { _acquireWebSurfaceOperator = acquireWebSurfaceOperator; }
    // the app's own QML surfaces that it makes as local Web entities from C++ (the login dialog, the avatar inputs
    // bar, the bubble icon): the only QML a local Web entity may show that was not made on a client script's thread
    static void setTrustedQmlUrls(const QStringList& urls) { _trustedQmlUrls = urls; }
    // The app's own UI (the VR screen's panels, ui/VrScreen.cpp), exempt from the limits meant for what worlds bring: the
    // count of web views and Disable Web Entities. Their number is bounded by the app. Set from C++ only, never reachable
    // from a script, or a world could exempt its own. The list is touched on the main thread only.
    static void setAppSurface(const QUuid& entityID, bool appSurface);
    static void acquireWebSurface(const QString& url, bool htmlContent, bool appOwned, QSharedPointer<OffscreenQmlSurface>& webSurface, bool& cachedWebSurface) {
        if (_acquireWebSurfaceOperator) {
            _acquireWebSurfaceOperator(url, htmlContent, appOwned, webSurface, cachedWebSurface);
        }
    }

    static void setReleaseWebSurfaceOperator(std::function<void(QSharedPointer<OffscreenQmlSurface>&, bool&, std::vector<QMetaObject::Connection>&)> releaseWebSurfaceOperator) { _releaseWebSurfaceOperator = releaseWebSurfaceOperator; }
    static void releaseWebSurface(QSharedPointer<OffscreenQmlSurface>& webSurface, bool& cachedWebSurface, std::vector<QMetaObject::Connection>& connections) {
        if (_releaseWebSurfaceOperator) {
            _releaseWebSurfaceOperator(webSurface, cachedWebSurface, connections);
        }
    }

#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // How a web page's panel has started, as its surface tells it. Starting: no answer yet. Failed: it could not
    // start at failedAt (the surface's own size then). Started: its first picture is ready.
    struct PanelStart {
        enum class State { Starting, Failed, Started };
        State state { State::Starting };
        QSize failedAt;
    };
    // Set ONCE by the app, at start, before the first Web entity, and only in a run whose panels can fail to start
    // (Vulkan chosen); never set, nothing below exists in a renderer and every line is today's. The function is
    // called on the main thread and on the render thread and must only read (atomics): no lock, no wait. It is
    // handed the producer of the panel's shared pictures, which the renderer keeps itself (_panelSource below):
    // never a surface, an id or a name to look one up by.
    static void setPanelStartOperator(std::function<PanelStart(const SharedSurfaceSource&)> panelStartOperator) { _panelStartOperator = panelStartOperator; }
    // Called on the main thread, at most ONCE in a session (the once is kept here), when a Web panel's card has been
    // up for 2 s and one is still up. It carries nothing: no address, no name. The app passes it to its notices.
    static void setPanelCouldNotStartOperator(std::function<void()> panelCouldNotStartOperator) { _panelCouldNotStartOperator = panelCouldNotStartOperator; }
#endif

    virtual void setProxyWindow(QWindow* proxyWindow) override;
    virtual QObject* getEventHandler() override;

    // why a video or sound on the page can't play (the web engine carries no licensed codecs), for Build mode's red
    // row and Inspector line; asked on the main thread
    QStringList loadFailures() const override;

protected:
    virtual bool needsRenderUpdate() const override;
    virtual bool needsRenderUpdateFromTypedEntity(const TypedEntityPointer& entity) const override;
    virtual void doRenderUpdateSynchronousTyped(const ScenePointer& scene, Transaction& transaction, const TypedEntityPointer& entity) override;
    virtual void doRender(RenderArgs* args) override;
    virtual bool isTransparent() const override;
    Item::Bound getBound() override;

    virtual bool wantsHandControllerPointerEvents() const override { return _inputMode != WebInputMode::NONE; }
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // a card takes no typing: a click on it focuses nothing
    virtual bool wantsKeyboardFocus() const override { return _inputMode != WebInputMode::NONE && !(_failedStart && _showsCard.load()); }
#else
    virtual bool wantsKeyboardFocus() const override { return _inputMode != WebInputMode::NONE; }
#endif

    void handlePointerEventAsTouch(const PointerEvent& event);
    void handlePointerEventAsMouse(const PointerEvent& event);

private:
    void onTimeout();
    void buildWebSurface(const EntityItemPointer& entity, const QString& newSourceURL);
    void destroyWebSurface();
    glm::vec2 getWindowSize(const TypedEntityPointer& entity) const;

    int _geometryId{ 0 };
    enum class ContentType {
        NoContent,
        HtmlContent,
        QmlContent
    };
    static ContentType getContentType(const QString& urlString);
    ContentType _contentType { ContentType::NoContent };

    QSharedPointer<OffscreenQmlSurface> _webSurface { nullptr };
    bool _cachedWebSurface { false };
    gpu::TexturePointer _texture;
    QString _tryingToBuildURL;

    glm::u8vec3 _color;
    float _alpha { 1.0f };
    PulsePropertyGroup _pulseProperties;
    BillboardMode _billboardMode;

    QString _sourceURL;
    uint16_t _dpi;
    QString _scriptURL;
    uint8_t _maxFPS;
    WebInputMode _inputMode;
    bool _transparentBackground;

    QString _userData;
    bool _sideBySide { false };

    glm::vec3 _contextPosition;

    QTimer _timer;
    uint64_t _lastRenderTime { 0 };

    std::vector<QMetaObject::Connection> _connections;

    static std::function<void(QString, bool, bool, QSharedPointer<OffscreenQmlSurface>&, bool&)> _acquireWebSurfaceOperator;
    static QStringList _trustedQmlUrls;
    static QSet<QUuid> _appSurfaces;
    bool _countedWebView { false };   // this surface is in the count of web views: false on an app surface
    static std::function<void(QSharedPointer<OffscreenQmlSurface>&, bool&, std::vector<QMetaObject::Connection>&)> _releaseWebSurfaceOperator;

#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // main thread
    void takePanelStartReport(const TypedEntityPointer& entity);
    void letFailedPanelGo();
    void forgetFailedStart();
    void setShowsCard(bool shows);
    void armRetryTimer();
    static void makeCardPictures();
    // render thread
    void renderFailedCard(RenderArgs* args);
    // The two update askers' question about a failed panel, OUT OF LINE AND NEVER INLINED (performance's row A2b, R9):
    // inlined, its floats and shared pointer gave the askers a frame to set up and unwind on every call, a panel's
    // or not, failed or not. Called only when _failedStart is not null (never with OpenGL chosen), under the
    // caller's read lock. -1: the panel has not failed (the asker goes on); 0: failed, at the size and address it
    // failed at (silent); 1: failed, at another size or address (a retry is wanted: the asker asks).
    int failedPanelAsks(const TypedEntityPointer& entity) const;
    int failedPanelAsksOfOwnEntity() const;

    static std::function<PanelStart(const SharedSurfaceSource&)> _panelStartOperator;
    static std::function<void()> _panelCouldNotStartOperator;

    // THE PANEL'S SHARED PICTURES (master plan entry 61, the Mac when the view is drawn with Vulkan:
    // hifi::qml::panelsOnMetal()). The page's pictures are not fetched by the draw: the surface's producer is NAMED on
    // _texture (gpu::Texture::setSharedSurfaceSource) and the backend takes them from it. Named on the main thread
    // at three events only: the surface is built (when it has its root item already), its root item is made, it is
    // let go (null). Never per update, never per frame. A size change names nothing anew: the pool lives for the
    // panel's life.
    //
    // _panelSource is the ONE copy of that pointer kept outside the texture, for one use: startState() (atomics),
    // the answer to "how has this panel started". No picture, size or serial is read through it. Written on the
    // main thread only, under the write lock, by a swap; the value swapped out is let go after the unlock. The
    // draw reads THROUGH it under the read lock and makes no copy. Null with OpenGL, and whenever the renderer has
    // no surface or the surface has no root item yet.
    void namePanelSource();   // main thread
    std::shared_ptr<SharedSurfaceSource> _panelSource;

    // Null unless the app set the panel start function before this renderer was made. Changed on the main thread
    // under the write lock; its const questions are asked under the read lock (WebPanelFailedStart.h).
    std::unique_ptr<webpanel::FailedStart> _failedStart;
    // the card's place and picture for the panel's size now; written under the write lock, read by the draw under
    // the read lock
    webpanel::CardFit _cardFit;
    // written on the main thread, read by the draw: the card is drawn in place of the page
    std::atomic<bool> _showsCard { false };
    // a page's surface was built and has not said yet how it started (set at the build, cleared when the main
    // thread has taken the report); while it is set the draw asks the surface, once a frame
    std::atomic<bool> _awaitsStartReport { false };
    // the draw has asked the main thread for the update that takes the report (once a build)
    std::atomic<bool> _startReportWakeSent { false };
    // a steady clock's time after which a retry with no answer is failed (0: no retry awaited); written on the
    // main thread, read by the draw while it awaits the retry's answer
    std::atomic<uint64_t> _retryOverdueAtMs { 0 };
    // main thread: "failed" answers that named an older size than the surface has (takePanelStartReport)
    int _olderFailedAnswers { 0 };
    // main thread, under the write lock: a retry's surface has not been given this entity's values yet
    bool _reapplyAfterRetry { false };
#endif

public slots:
    void emitScriptEvent(const QVariant& scriptMessage) override;
    void sendToQml(const QVariant& message) override;

signals:
    void scriptEventReceived(const QVariant& message);
    void sendToQmlReceived(const QVariant& message);

    void webEventReceived(const QVariant& message);
    void fromQml(const QVariant& message);
};

} }

#endif // hifi_RenderableWebEntityItem_h
