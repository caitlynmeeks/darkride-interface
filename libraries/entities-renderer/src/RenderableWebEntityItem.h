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
    virtual bool wantsKeyboardFocus() const override { return _inputMode != WebInputMode::NONE; }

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
