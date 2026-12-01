//
//  Created by Bradley Austin Davis on 2015/05/12
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "RenderableWebEntityItem.h"
#include <atomic>
#include <mutex>
#include <unordered_set>
#include <vector>

#include <QtCore/QCoreApplication>
#include <QtCore/QRegularExpression>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtGui/QOpenGLContext>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtGui/QPointingDevice>
#else
#include <QtGui/QTouchDevice>
#endif
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtQml/QQmlContext>


#include <GeometryCache.h>
#include <PathUtils.h>
#include <PointerEvent.h>
#include <PointerEventForPage.h>
#include <gl/GLHelpers.h>
#include <ui/OffscreenQmlSurface.h>
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <qml/PanelPictures.h>   // the Mac's panels on Vulkan (master plan entry 61)
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <memory>
#include <qml/impl/D3D11Surfaces.h>      // markAsWorldsPage only (master plan entry 63)
#include <qml/PanelPictures.h>           // Windows' panels on Vulkan (entry 63, N5c): panelsOnDirect3D()
#include <shared/SharedSurfaceSource.h>
#endif
#include <ui/TabletScriptingInterface.h>
#include <EntityScriptingInterface.h>
#include <shared/LocalFileAccessGate.h>

#include "EntitiesRendererLogging.h"
#include <NetworkingConstants.h>

#ifdef TIVOLI_WEB_PANEL_FAILED_START
#include <chrono>
#include <QtCore/QSet>
#include <QtGui/QImage>
#include <ColorUtils.h>
#include <TextureCache.h>
#endif

using namespace render;
using namespace render::entities;

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
namespace {
// A Web entity's surface that the app did not make itself shows A WORLD'S PAGE: its panel is told so the first time
// its source exists (Windows, the Vulkan view, panels drawn with Direct3D 11). The source is HELD here for the whole
// call, so the address given on is a live pool's. Main thread. EVERY NEW PLACE that shows a world-named page calls
// this too.
// THE MARK IS ONE WAY: it is never unsaid, also when the surface goes back to the spare panels and is taken again.
// The named limit of that: an app-made HTML page on a reused spare may end alone where a fresh one would close the
// app with the dialog. (A mark that could be cleared would let a world choose which of the two happens.)
void markIfAWorldsPage(const QSharedPointer<OffscreenQmlSurface>& surface, bool appOwned) {
    if (appOwned || !surface) {
        return;
    }
    const std::shared_ptr<SharedSurfaceSource> source = surface->sharedSurfaceSource();
    if (!source) {
        return;   // no root item yet (the second call place comes when there is one), or the panels are OpenGL's
    }
    ::hifi::qml::impl::markAsWorldsPage(source.get());
}
}

#endif
const QString WebEntityRenderer::QML = "Web3DSurface.qml";
const char* WebEntityRenderer::URL_PROPERTY = "url";

std::function<void(QString, bool, bool, QSharedPointer<OffscreenQmlSurface>&, bool&)> WebEntityRenderer::_acquireWebSurfaceOperator = nullptr;
std::function<void(QSharedPointer<OffscreenQmlSurface>&, bool&, std::vector<QMetaObject::Connection>&)> WebEntityRenderer::_releaseWebSurfaceOperator = nullptr;

static int MAX_WINDOW_SIZE = 4096;
const float METERS_TO_INCHES = 39.3701f;
static float OPAQUE_ALPHA_THRESHOLD = 0.999f;

// How a view on Vulkan samples a Web entity's picture. OpenGL never reads this: it takes an external
// texture by its id with the settings the QML texture cache gave it (libraries/qml TextureCache.cpp: smooth, between
// mips, 8x anisotropic, clamped). The Vulkan backend uses the gpu texture's own sampler, and createExternal's default
// is nearest on the top mip only, so a page seen from a distance or at an angle came out stepped.
// interface/src/ui/ApplicationOverlay.cpp has the same lines for the 2D layer: keep the two alike.
static gpu::Sampler qmlPictureSampler() {
    gpu::Sampler::Desc desc(gpu::Sampler::FILTER_ANISOTROPIC, gpu::Sampler::WRAP_CLAMP);
    desc._maxAnisotropy = 8;
    return gpu::Sampler(desc);
}

// If a web-view hasn't been rendered for 30 seconds, de-allocate the framebuffer
static uint64_t MAX_NO_RENDER_INTERVAL = 30 * USECS_PER_SECOND;

// Don't allow more than 20 concurrent web views
static std::atomic<uint32_t> _currentWebCount(0);
static const uint32_t MAX_CONCURRENT_WEB_VIEWS = 20;

// THE QUIT (releaseAllWebSurfacesForQuit): every renderer alive, so the app's shutdown can ask each for its page while
// the event loop that deletes pages still runs. A renderer is listed from its constructor to its destructor; both and
// the quit's walk run on the main thread, the mutex is for a reader on another thread. Once the quit has begun no
// renderer makes a page.
// Never destroyed (made once, on first use): a renderer that ends after main() has returned still finds them.
struct LiveRenderers {
    std::mutex mutex;
    std::unordered_set<WebEntityRenderer*> set;
};
static LiveRenderers& liveRenderers() {
    static LiveRenderers* live = new LiveRenderers();
    return *live;
}
static std::atomic<bool> _quitBegun(false);

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Qt 6: a pointing device is made with its properties, once the application exists (it registers itself)
static OffscreenTouchDevice& touchDevice() {
    static QPointingDevice* device = new QPointingDevice("WebEntityRendererTouchDevice", 0, QInputDevice::DeviceType::TouchScreen,
                                                        QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position, 4, 0);
    return *device;
}
#else
static QTouchDevice _touchDevice;
static QTouchDevice& touchDevice() { return _touchDevice; }
#endif

QStringList WebEntityRenderer::_trustedQmlUrls;
QSet<QUuid> WebEntityRenderer::_appSurfaces;

#ifdef TIVOLI_WEB_PANEL_FAILED_START
// A WEB PANEL THAT COULD NOT START (the Mac with Qt 6, in a run whose app set the panel start function: Vulkan).
// The rules are in WebPanelFailedStart.h; this file only wires them:
// - the draw sees that a newly built page's surface has an answer (started or failed) and asks the main thread for
//   one update, once a build;
// - that update takes the answer. Failed: the page and its surface are let go, as when the entity's content goes
//   (no page runs unseen), and the card is drawn in the page's place. Started: the card goes;
// - while failed, the two Web-specific update askers are silent at the failed size and address, and an update
//   builds nothing; a move still updates the quad's place, so a carried card rides;
// - a new size or address asks the session's one back-off for a retry: a build as at first show.
// With no function set none of this is made: _failedStart is null and every line below is today's.
std::function<WebEntityRenderer::PanelStart(const SharedSurfaceSource&)> WebEntityRenderer::_panelStartOperator = nullptr;
std::function<void()> WebEntityRenderer::_panelCouldNotStartOperator = nullptr;

namespace {

// The session's one back-off and the panels that wait for it; main thread only. Both are left alive at exit on
// purpose: every failed panel's state holds a reference to the back-off, and a renderer deleted during the exit
// must not find it destroyed.
webpanel::RetryBackoff& retryBackoff() {
    static auto* backoff = new webpanel::RetryBackoff;
    return *backoff;
}

QSet<WebEntityRenderer*>& waitingPanels() {
    static auto* panels = new QSet<WebEntityRenderer*>;
    return *panels;
}

// a steady clock: a wall clock set back would hold every retry
uint64_t steadyNowMs() {
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// A surface's "failed" that names another size than the one it has now is an older try's (a spare surface made
// ahead fails at its spare size and tries again at the entity's): the answer is waited for, then taken as it is.
// The bound is in drawn frames: each such answer costs one more ask by the draw and one update, so 30 drawn frames
// at most (a panel that is not drawn waits without cost).
const int MAX_OLDER_FAILED_ANSWERS = 30;

// the card's two pictures (mary; interface/resources/images) and their fill, #1c1c1f
const char* const CARD_FULL_PICTURE = "images/panel-card-full.png";
const char* const CARD_TITLE_PICTURE = "images/panel-card-title.png";
const glm::vec3 CARD_FILL_SRGB { 0x1c / 255.0f, 0x1c / 255.0f, 0x1f / 255.0f };
// made once in a session on the main thread, at the first failure, BEFORE that panel's _showsCard is set; the draw
// reads them only after it has read _showsCard as true
gpu::TexturePointer cardFullPicture;
gpu::TexturePointer cardTitlePicture;
bool cardPicturesMade = false;

// A picture as the web quad's shader wants it: the file's bytes as they are (the shader turns sRGB into linear
// itself, so no sRGB format), sampled with a clamp so that coordinates outside the picture give its edge, the fill.
gpu::TexturePointer makeCardPicture(const char* resource) {
    const QString path = PathUtils::resourcesPath() + resource;
    QImage image(path);
    if (image.isNull() || image.width() > 2048 || image.height() > 2048) {
        qCWarning(entitiesrenderer) << "A failed Web panel's card picture could not be read; the plain card is drawn:" << resource;
        return nullptr;
    }
    // bottom row first, as the pages' own pictures are sampled
    image = image.convertToFormat(QImage::Format_RGBA8888).flipped(Qt::Vertical);
    auto texture = gpu::Texture::createStrict(gpu::Element::COLOR_RGBA_32, (uint16_t)image.width(), (uint16_t)image.height(),
                                              gpu::Texture::MAX_NUM_MIPS,
                                              gpu::Sampler(gpu::Sampler::FILTER_MIN_MAG_MIP_LINEAR, gpu::Sampler::WRAP_CLAMP));
    texture->setSource(resource);
    texture->setStoredMipFormat(texture->getTexelFormat());
    if (image.bytesPerLine() == image.width() * 4) {
        texture->assignStoredMip(0, (gpu::Size)image.sizeInBytes(), (const gpu::Byte*)image.constBits());
    } else {
        QByteArray rows;
        rows.reserve(image.width() * 4 * image.height());
        for (int y = 0; y < image.height(); ++y) {
            rows.append((const char*)image.constScanLine(y), image.width() * 4);
        }
        texture->assignStoredMip(0, (gpu::Size)rows.size(), (const gpu::Byte*)rows.constData());
    }
    texture->setAutoGenerateMips(true);
    return texture;
}

}  // namespace

void WebEntityRenderer::makeCardPictures() {
    if (cardPicturesMade) {
        return;
    }
    cardPicturesMade = true;
    cardFullPicture = makeCardPicture(CARD_FULL_PICTURE);
    cardTitlePicture = makeCardPicture(CARD_TITLE_PICTURE);
}

// The one single-shot timer: armed only while a panel waits for the back-off with a retry wanted, for the time the
// back-off names. When it fires it asks the waiting panels for an update through the renderer's own queued request
// (which does not pass the update askers); it is armed again only by an update that answers "wait" or by a report.
void WebEntityRenderer::armRetryTimer() {
    static QTimer* timer = nullptr;
    const int64_t delayMs = retryBackoff().timerDelayMs(steadyNowMs());
    if (delayMs == webpanel::RetryBackoff::NOT_ARMED) {
        if (timer) {
            timer->stop();
        }
        return;
    }
    if (!timer) {
        timer = new QTimer(qApp);
        timer->setSingleShot(true);
        QObject::connect(timer, &QTimer::timeout, qApp, [] {
            const auto panels = waitingPanels();   // a copy: an update may change the set
            for (WebEntityRenderer* panel : panels) {
                emit panel->requestRenderUpdate();
            }
        });
    }
    timer->start((int)std::max<int64_t>(delayMs, 1));
}

void WebEntityRenderer::forgetFailedStart() {
    if (!_failedStart->showsCard() && !_awaitsStartReport.load()) {
        return;
    }
    withWriteLock([&] {
        _failedStart->forget();
    });
    setShowsCard(false);
    _awaitsStartReport.store(false);
    _retryOverdueAtMs.store(0);
    _olderFailedAnswers = 0;
    waitingPanels().remove(this);
    armRetryTimer();
}

// The page and its surface go, as when the entity's content goes (the load stopped, the surface paused, a page from
// the cache set to about:blank before it returns there): no page runs unseen. The entity still shows a web page, so
// the content type stays.
void WebEntityRenderer::letFailedPanelGo() {
    const ContentType kept = _contentType;
    destroyWebSurface();
    _contentType = kept;
}

// Main thread, at the start of the entity's update: the answer of a surface built for a page, if it has one.
void WebEntityRenderer::takePanelStartReport(const TypedEntityPointer& entity) {
    if (!_awaitsStartReport.load()) {
        return;
    }
    const auto surface = resultWithReadLock<QSharedPointer<OffscreenQmlSurface>>([&] { return _webSurface; });
    if (!surface) {
        _awaitsStartReport.store(false);   // the surface went another way; nothing to hear from it
        return;
    }
    // The main thread is _panelSource's only writer, so it reads the member here with no lock and no copy. Null:
    // the surface has no root item yet, so nothing has started and there is no answer.
    if (!_panelSource) {
        return;
    }
    const PanelStart report = _panelStartOperator(*_panelSource);
    if (report.state == PanelStart::State::Starting) {
        return;
    }
    if (report.state == PanelStart::State::Started) {
        _awaitsStartReport.store(false);
        _retryOverdueAtMs.store(0);
        _olderFailedAnswers = 0;
        withWriteLock([&] {
            _failedStart->started();
        });
        setShowsCard(false);
        waitingPanels().remove(this);
        armRetryTimer();
        return;
    }

    // failed. At an older size than the surface has now: its try at this size is still to come
    const QSize size = surface->size();
    if (!report.failedAt.isEmpty() && report.failedAt != size && ++_olderFailedAnswers < MAX_OLDER_FAILED_ANSWERS) {
        _startReportWakeSent.store(false);   // the draw asks again
        return;
    }
    _awaitsStartReport.store(false);
    _retryOverdueAtMs.store(0);
    _olderFailedAnswers = 0;
    letFailedPanelGo();
    makeCardPictures();
    withWriteLock([&] {
        // failed at the surface's size, showing the entity's address as it is now: a retry is wanted when either
        // differs (the same update asks, a few lines on)
        _failedStart->startFailed(size.width(), size.height(), entity->getSourceUrl());
        const glm::vec2 windowSize = getWindowSize(entity);
        _cardFit = webpanel::fitCard((int)windowSize.x, (int)windowSize.y, entity->getTransparentBackground());
    });
    setShowsCard(true);
    // one fixed line a failure; the entity's id only: no address, no page title, no entity or world name
    qCDebug(entitiesrenderer) << "A Web entity's panel could not start with Vulkan; its page is let go and a card is shown. Entity" << entity->getID();
    armRetryTimer();
}

// Main thread. The card is drawn or not from the next frame. The app is told that a panel could not start ONCE in a
// session, and only when a card has been up for 2 s and one is still up then: a try that works sooner says nothing,
// and the next failure starts the 2 s again. It is told nothing else: no entity, no address.
void WebEntityRenderer::setShowsCard(bool shows) {
    static int cardsUp = 0;
    static bool appTold = false;
    static QTimer* timer = nullptr;
    const int TELL_AFTER_MS = 2000;
    if (_showsCard.load() == shows) {
        return;
    }
    _showsCard.store(shows);
    cardsUp += shows ? 1 : -1;
    if (!shows || appTold || !_panelCouldNotStartOperator) {
        return;
    }
    if (!timer) {
        timer = new QTimer(qApp);
        timer->setSingleShot(true);
        QObject::connect(timer, &QTimer::timeout, qApp, [] {
            if (!appTold && cardsUp > 0 && _panelCouldNotStartOperator) {
                appTold = true;
                _panelCouldNotStartOperator();
            }
        });
    }
    if (!timer->isActive()) {
        timer->start(TELL_AFTER_MS);
    }
}

// Render thread: the card in the page's place. One quad with the web quad's own program; no tint, no pulse.
void WebEntityRenderer::renderFailedCard(RenderArgs* args) {
    webpanel::CardFit fit;
    glm::vec4 color;
    Transform transform;
    bool forward;
    bool transparent;
    withReadLock([&] {
        fit = _cardFit;
        float fadeRatio = _isFading ? Interpolate::calculateFadeRatio(_fadeStartTime) : 1.0f;
        color = glm::vec4(1.0f, 1.0f, 1.0f, _alpha * fadeRatio);
        transform = _renderTransform;
        forward = _renderLayer != RenderLayer::WORLD || args->_renderMethod == render::Args::FORWARD;
        transparent = isTransparent();
    });
    if (fit.picture == webpanel::CardFit::Picture::None || color.a == 0.0f) {
        return;
    }

    gpu::TexturePointer picture = fit.picture == webpanel::CardFit::Picture::Full ? cardFullPicture : cardTitlePicture;
    if (!picture) {
        // a picture that could not be read: the plain card, never nothing
        picture = DependencyManager::get<TextureCache>()->getWhiteTexture();
        const glm::vec3 fill = ColorUtils::sRGBToLinearVec3(CARD_FILL_SRGB);
        color = glm::vec4(fill, color.a);
    }

    gpu::Batch& batch = *args->_batch;
    batch.setResourceTexture(0, picture);
    applyBillboard(transform, _billboardMode, args);
    batch.setModelTransform(transform);
    batch.pushProjectionJitter();
    DependencyManager::get<GeometryCache>()->bindWebBrowserProgram(batch, transparent, forward, false);
    DependencyManager::get<GeometryCache>()->renderQuad(batch, glm::vec2(-fit.quadHalfWidth, -fit.quadHalfHeight),
                                                        glm::vec2(fit.quadHalfWidth, fit.quadHalfHeight),
                                                        glm::vec2(fit.texMinU, fit.texMinV), glm::vec2(fit.texMaxU, fit.texMaxV),
                                                        color, _geometryId);
    batch.popProjectionJitter();
    batch.setResourceTexture(0, nullptr);
}
#endif

void WebEntityRenderer::setAppSurface(const QUuid& entityID, bool appSurface) {
    if (appSurface) {
        _appSurfaces.insert(entityID);
    } else {
        _appSurfaces.remove(entityID);
    }
}

// a web page's address: what a Web entity that is not the app's own may show
static bool isWebPageUrl(const QString& urlString) {
    const QString scheme = QUrl(urlString).scheme().toLower();
    return scheme == HIFI_URL_SCHEME_HTTP || scheme == HIFI_URL_SCHEME_HTTPS || scheme == URL_SCHEME_DATA ||
           scheme == HIFI_URL_SCHEME_ABOUT;
}

WebEntityRenderer::ContentType WebEntityRenderer::getContentType(const QString& urlString) {
    if (urlString.isEmpty()) {
        return ContentType::NoContent;
    }

    const QUrl url(urlString);
    auto path = url.path().toLower();
    auto scheme = url.scheme();

    if (
        scheme == HIFI_URL_SCHEME_ABOUT ||
        scheme == HIFI_URL_SCHEME_HTTP ||
        scheme == HIFI_URL_SCHEME_HTTPS ||
        scheme == URL_SCHEME_DATA ||
        path.endsWith(".html") ||
        path.endsWith(".htm")
    ) {
        return ContentType::HtmlContent;
    }

    return ContentType::QmlContent;
}

WebEntityRenderer::WebEntityRenderer(const EntityItemPointer& entity) : Parent(entity) {
    static std::once_flag once;
    std::call_once(once, [&]{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        _touchDevice.setCapabilities(QTouchDevice::Position);
        _touchDevice.setType(QTouchDevice::TouchScreen);
        _touchDevice.setName("WebEntityRendererTouchDevice");
        _touchDevice.setMaximumTouchPoints(4);
#endif
    });
    _geometryId = DependencyManager::get<GeometryCache>()->allocateID();

    _texture = gpu::Texture::createExternal(OffscreenQmlSurface::getDiscardLambda(), qmlPictureSampler());
    _texture->setSource(__FUNCTION__);

    // made on the main thread (the entities' renderer adds an entity to the scene there), so deleteLater, the
    // renderer's deleter, ends it there too: what the quit's walk relies on
    Q_ASSERT(QThread::currentThread() == qApp->thread());
    {
        auto& live = liveRenderers();
        std::lock_guard<std::mutex> lock(live.mutex);
        live.set.insert(this);
    }

    _contentType = ContentType::HtmlContent;
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    if (_panelStartOperator) {
        _failedStart = std::make_unique<webpanel::FailedStart>(retryBackoff());
    }
#endif
    // The app's own QML surfaces (the VR screen's pieces, listed by setAppSurface before their renderer is made) get theirs
    // at the first update: a placeholder web view made here for them was only thrown away there, and at the VR screen's
    // first show (an empty web-view cache) it made two new web views, 2.6 ms each on the main thread, plus the empty
    // address's "Invalid empty URL" at every show
    if (!_appSurfaces.contains(entity->getID())) {
        buildWebSurface(entity, "");
    }

    _timer.setInterval(MSECS_PER_SECOND);
    connect(&_timer, &QTimer::timeout, this, &WebEntityRenderer::onTimeout);
}

WebEntityRenderer::~WebEntityRenderer() {
    {
        auto& live = liveRenderers();
        std::lock_guard<std::mutex> lock(live.mutex);
        live.set.erase(this);
    }
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // main thread (a renderer is deleted through deleteLater). A retry under way is abandoned by the state itself
    if (_failedStart) {
        setShowsCard(false);
        waitingPanels().remove(this);
        _failedStart.reset();
        armRetryTimer();
    }
#endif
    destroyWebSurface();

    auto geometryCache = DependencyManager::get<GeometryCache>();
    if (geometryCache) {
        geometryCache->releaseID(_geometryId);
    }
}

bool WebEntityRenderer::isTransparent() const {
    float fadeRatio = _isFading ? Interpolate::calculateFadeRatio(_fadeStartTime) : 1.0f;
    return _transparentBackground || fadeRatio < OPAQUE_ALPHA_THRESHOLD || _alpha < 1.0f || _pulseProperties.getAlphaMode() != PulseMode::NONE;
}

bool WebEntityRenderer::needsRenderUpdateFromTypedEntity(const TypedEntityPointer& entity) const {
    if (resultWithReadLock<bool>([&] {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
        // A failed panel has no page whose sound position could differ: at the size and address it failed at this
        // asker is silent, at another it asks (a retry is wanted). The base check is not asked through here: a move
        // still updates the entity, and its card rides.
        if (_failedStart) {
            const int asks = failedPanelAsks(entity);
            if (asks >= 0) {
                return asks != 0;
            }
        }
#endif
        if (_webSurface && uvec2(getWindowSize(entity)) != toGlm(_webSurface->size())) {
            return true;
        }

        if (_contextPosition != entity->getWorldPosition()) {
            return true;
        }

        return false;
    })) {
        return true;
    }

    return false;
}

bool WebEntityRenderer::needsRenderUpdate() const {
    if (resultWithReadLock<bool>([this] {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
        // a failed panel has no surface on purpose: "no surface" asks only when a retry is wanted (another size or
        // address than the failed one)
        if (_failedStart) {
            const int asks = failedPanelAsksOfOwnEntity();
            if (asks >= 0) {
                return asks != 0;
            }
        }
#endif
        return !_webSurface;
    })) {
        return true;
    }

    return Parent::needsRenderUpdate();
}

#ifdef TIVOLI_WEB_PANEL_FAILED_START
Q_NEVER_INLINE int WebEntityRenderer::failedPanelAsks(const TypedEntityPointer& entity) const {
    if (!_failedStart->failed()) {
        return -1;
    }
    const glm::vec2 windowSize = getWindowSize(entity);
    return _failedStart->silences((int)windowSize.x, (int)windowSize.y, entity->getSourceUrl()) ? 0 : 1;
}

Q_NEVER_INLINE int WebEntityRenderer::failedPanelAsksOfOwnEntity() const {
    if (!_failedStart->failed()) {
        return -1;   // before the cast: a panel that has not failed pays no reference count
    }
    return failedPanelAsks(std::static_pointer_cast<WebEntityItem>(_entity));
}
#endif

void WebEntityRenderer::onTimeout() {
    uint64_t lastRenderTime;
    if (!resultWithReadLock<bool>([&] {
        lastRenderTime = _lastRenderTime;
        return (_lastRenderTime != 0 && (bool)_webSurface);
    })) {
        return;
    }

    if (usecTimestampNow() - lastRenderTime > MAX_NO_RENDER_INTERVAL) {
        destroyWebSurface();
    }
}

void WebEntityRenderer::doRenderUpdateSynchronousTyped(const ScenePointer& scene, Transaction& transaction, const TypedEntityPointer& entity) {
    // If the content type has changed, or the old content type was QML, we need to
    // destroy the existing surface (because surfaces don't support changing the root
    // object, so subsequent loads of content just overlap the existing content
    bool urlChanged = false;
    auto newSourceURL = entity->getSourceUrl();
    {
        auto newContentType = getContentType(newSourceURL);
        // The app's own Web entities are the local ones its scripts made (a client script's thread; the tablet) and
        // the local ones it makes from C++ for its own QML surfaces (the login dialog, the avatar inputs bar, the
        // bubble icon, listed by the app at start). Every other Web entity, a world's, another avatar's, or a local
        // one a world's entity script made, shows a web page (http, https, data, about) or nothing: not QML, the
        // app's own UI language with the app's objects in reach, and not a page from the visitor's own files. QML only
        // on an entity the app made: only the app may show its own interface.
        const bool trusted = entity->isLocalEntity() && !entity->isMadeByWorld() &&
            (entity->getLocalSafeContext() || _trustedQmlUrls.contains(newSourceURL));
        const bool refused = !trusted && newContentType != ContentType::NoContent && !isWebPageUrl(newSourceURL);
        if (refused) {
            newContentType = ContentType::NoContent;
        }
        ContentType currentContentType;
        withReadLock([&] {
            urlChanged = newSourceURL.isEmpty() || newSourceURL != _tryingToBuildURL;
        });
        currentContentType = _contentType;

        if (urlChanged) {
            if (refused) {
                qCWarning(entitiesrenderer) << "Web entity" << entity->getID() << "is not the app's own; only a web page is shown, not:" << newSourceURL;
            }
            if (newContentType != ContentType::HtmlContent || currentContentType != ContentType::HtmlContent) {
                destroyWebSurface();
            }
            _contentType = newContentType;
        }
    }

#ifdef TIVOLI_WEB_PANEL_FAILED_START
    if (_failedStart) {
        if (_contentType != ContentType::HtmlContent) {
            forgetFailedStart();   // no web page any more (nothing, or the app's own QML): nothing is failed
        } else {
            takePanelStartReport(entity);
            // a retry with no answer by the back-off's limit: failed like the others, its surface let go (the
            // clock is read only while a retry is under way)
            if (_failedStart->retrying() &&
                resultWithWriteLock<bool>([&] { return _failedStart->retryOverdue(steadyNowMs()); })) {
                _awaitsStartReport.store(false);
                _retryOverdueAtMs.store(0);
                letFailedPanelGo();
                armRetryTimer();
            }
        }
    }
#endif

    withWriteLock([&] {
        _inputMode = entity->getInputMode();
        _dpi = entity->getDPI();
        _color = entity->getColor();
        _alpha = entity->getAlpha();
        _pulseProperties = entity->getPulseProperties();
        _billboardMode = entity->getBillboardMode();

        if (_contentType == ContentType::NoContent) {
            _tryingToBuildURL = newSourceURL;
            _sourceURL = newSourceURL;
            return;
        }

#ifdef TIVOLI_WEB_PANEL_FAILED_START
        // A failed panel (or one whose retry is under way: the card stays until the retry's first picture).
        if (_failedStart && _failedStart->showsCard()) {
            const glm::vec2 windowSize = getWindowSize(entity);
            const bool wasWaiting = _failedStart->waiting();
            const auto ask = _failedStart->retryAsk((int)windowSize.x, (int)windowSize.y, newSourceURL, steadyNowMs());
            if (_failedStart->waiting() != wasWaiting) {   // the set is touched only when the answer changes
                if (wasWaiting) {
                    waitingPanels().remove(this);
                } else {
                    waitingPanels().insert(this);
                }
            }
            _transparentBackground = entity->getTransparentBackground();   // the pass the card is drawn in
            _cardFit = webpanel::fitCard((int)windowSize.x, (int)windowSize.y, _transparentBackground);
            if (ask == webpanel::FailedStart::Ask::Nothing || ask == webpanel::FailedStart::Ask::Wait) {
                if (ask == webpanel::FailedStart::Ask::Wait) {
                    armRetryTimer();
                }
                // No build, no surface call, no event, no log line. Only the card's quad follows the entity (its
                // place and size), after the update as the page's quad does.
                AbstractViewStateInterface::instance()->pushPostUpdateLambda((void*)this, [this, entity] {
                    withWriteLock([&] {
                        _renderTransform = getModelTransform();
                        _renderTransform.setScale(1.0f);
                        _renderTransform.postScale(entity->getScaledDimensions());
                    });
                });
                return;
            }
            if (ask == webpanel::FailedStart::Ask::Build) {
                _reapplyAfterRetry = true;   // the lines below build, as at first show
                _retryOverdueAtMs.store(steadyNowMs() + webpanel::RetryBackoff::UNRESOLVED_LIMIT_MS);
            }
        }
#endif

        // This work must be done on the main thread
        bool localSafeContext = entity->getLocalSafeContext();
        if (!_webSurface) {
            if (localSafeContext) {
                ::hifi::scripting::setLocalAccessSafeThread(true);
            }
            buildWebSurface(entity, newSourceURL);
            ::hifi::scripting::setLocalAccessSafeThread(false);
#ifdef TIVOLI_WEB_PANEL_FAILED_START
            // a retry's build that made no surface (Web entities off, too many web views): failed as before
            if (_failedStart && !_webSurface && _failedStart->retrying()) {
                _failedStart->buildNotStarted();
                _reapplyAfterRetry = false;
                _retryOverdueAtMs.store(0);
            }
#endif
        }

        if (_webSurface) {
            if (_webSurface->getRootItem()) {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
                // A retry's surface is another one than the values below were last given to (the address came with
                // the build): give it this entity's, once; the lines after it then find nothing changed.
                if (_reapplyAfterRetry) {
                    _reapplyAfterRetry = false;
                    _scriptURL = entity->getScriptURL();
                    _webSurface->getRootItem()->setProperty("scriptURL", _scriptURL);
                    _transparentBackground = entity->getTransparentBackground();
                    _webSurface->getRootItem()->setProperty("transparentBackground", false);
                    _webSurface->getRootItem()->setProperty("transparentBackground", _transparentBackground);
                    _maxFPS = entity->getMaxFPS();
                    _webSurface->setMaxFps(_maxFPS);
                    _contextPosition = entity->getWorldPosition();
                    if (_countedWebView) {
                        _webSurface->getSurfaceContext()->setContextProperty("globalPosition", vec3toVariant(_contextPosition));
                    }
                }
#endif
                if (_contentType == ContentType::HtmlContent && _sourceURL != newSourceURL) {
                    if (localSafeContext) {
                        ::hifi::scripting::setLocalAccessSafeThread(true);
                    }
                    _webSurface->getRootItem()->setProperty(URL_PROPERTY, newSourceURL);
                    ::hifi::scripting::setLocalAccessSafeThread(false);
                    _sourceURL = newSourceURL;
                } else if (_contentType != ContentType::HtmlContent) {
                    _sourceURL = newSourceURL;
                }

                {
                    auto scriptURL = entity->getScriptURL();
                    if (_scriptURL != scriptURL) {                
                        _webSurface->getRootItem()->setProperty("scriptURL", scriptURL);
                        _scriptURL = scriptURL;
                    }
                }

                {
                    auto transparentBackground = entity->getTransparentBackground();
                    if (_transparentBackground != transparentBackground) {
                        _webSurface->getRootItem()->setProperty("transparentBackground", false); // otherwise it doesnt always update
                        _webSurface->getRootItem()->setProperty("transparentBackground", transparentBackground);
                        _transparentBackground = transparentBackground;
                    }
                }

                {
                    auto maxFPS = entity->getMaxFPS();
                    if (_maxFPS != maxFPS) {
                        _webSurface->setMaxFps(maxFPS);
                        _maxFPS = maxFPS;
                    }
                }

                {
                    auto contextPosition = entity->getWorldPosition();
                    if (_contextPosition != contextPosition) {
                        // not on the app's own surfaces: nothing there reads it, and a surface carried on a ride would
                        // write it every frame and sync every frame (performance, the VR screen's timing run)
                        if (_countedWebView) {
                            _webSurface->getSurfaceContext()->setContextProperty("globalPosition", vec3toVariant(contextPosition));
                        }
                        _contextPosition = contextPosition;
                    }
                }

                {
                    auto userData = entity->getUserData();
                    if (_userData != userData) {
                        _userData = userData;

                        auto userDataObject = QJsonDocument::fromJson(userData.toUtf8()).object();
                        _sideBySide = userDataObject.contains("sbs") ?
                            userDataObject["sbs"].toBool() : false;
                    }
                }
            }

            void* key = (void*)this;
            AbstractViewStateInterface::instance()->pushPostUpdateLambda(key, [this, entity] {
                // The surface is resized with NO lock of this renderer held. A resize lays the page out at once, on
                // this (the main) thread; a focused text box that moves makes Qt ask the input method, and that
                // question comes back to this renderer through getEventHandler. Under the write lock that was a
                // thread waiting for itself, for good (Qt's read-write lock cannot be taken for reading by the
                // thread that holds it for writing), and the drawing thread queued behind it.
                QSharedPointer<OffscreenQmlSurface> webSurface;
                glm::vec2 windowSize;
                withWriteLock([&] {
                    windowSize = getWindowSize(entity);
                    webSurface = _webSurface;
                    _renderTransform = getModelTransform();
                    _renderTransform.setScale(1.0f);
                    _renderTransform.postScale(entity->getScaledDimensions());
                });
                if (webSurface) {
                    webSurface->resize(QSize(windowSize.x, windowSize.y));
                }
            });
        }
    });
}

Item::Bound WebEntityRenderer::getBound() {
    auto bound = Parent::getBound();
    if (_billboardMode != BillboardMode::NONE) {
        glm::vec3 dimensions = bound.getScale();
        float max = glm::max(dimensions.x, glm::max(dimensions.y, dimensions.z));
        const float SQRT_2 = 1.41421356237f;
        bound.setScaleStayCentered(glm::vec3(SQRT_2 * max));
    }
    return bound;
}

void WebEntityRenderer::doRender(RenderArgs* args) {

    // const bool hasChanged = evaluateEntityZoneCullState(_entity);

    PerformanceTimer perfTimer("WebEntityRenderer::render");
    withWriteLock([&] {
        _lastRenderTime = usecTimestampNow();
    });

    // Try to update the texture
    OffscreenQmlSurface::TextureAndFence newTextureAndFence;
    bool newTextureAvailable = false;
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    bool startAnswered = false;
#endif
    if (!resultWithReadLock<bool>([&] {
        if (!_webSurface) {
            return false;
        }

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        // WINDOWS' OWN STATEMENT (entry 63, N5c), whole and braced; the Mac's lines are under the #else, unedited.
        // Panels drawn with Direct3D 11 (Vulkan chosen): no picture is fetched here; the backend takes the page's
        // pictures from the source named on _texture (namePanelSource). With OpenGL chosen: one load of a global's
        // byte and one branch, then the fetch as always.
        if (!::hifi::qml::panelsOnDirect3D()) {
            newTextureAvailable = _webSurface->fetchTexture(newTextureAndFence);
        }
#else
#ifdef TIVOLI_WEB_PANEL_FAILED_START
        // Panels drawn with Metal (Vulkan chosen): no picture is fetched here. The backend takes the page's pictures
        // from the source named on _texture (namePanelSource). With OpenGL chosen: this test (two loads,
        // the global's address then its byte, and a branch), then the fetch as always; further down the draw also
        // loads _failedStart (null with OpenGL) and branches, twice with a surface, once without.
        if (!::hifi::qml::panelsOnMetal())
#endif
        newTextureAvailable = _webSurface->fetchTexture(newTextureAndFence);
#endif
#ifdef TIVOLI_WEB_PANEL_FAILED_START
        // only between a page's build and the main thread taking its answer: has the surface an answer yet
        if (_failedStart && _awaitsStartReport.load() && !_startReportWakeSent.load()) {
            // asked THROUGH the kept member, under the read lock this lambda runs in: no copy of the pointer, no
            // reference-count write. Null (no root item yet) = no answer yet.
            startAnswered = _panelSource && _panelStartOperator(*_panelSource).state != PanelStart::State::Starting;
            // a retry with no answer at its limit: the main thread is asked the same way (the clock is read here
            // only while a retry's answer is awaited)
            const uint64_t overdueAtMs = _retryOverdueAtMs.load();
            if (!startAnswered && overdueAtMs != 0 && steadyNowMs() >= overdueAtMs) {
                startAnswered = true;
            }
        }
#endif
        return true;
    })) {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
        if (_failedStart && _showsCard.load()) {
            renderFailedCard(args);
        }
#endif
        return;
    }

    if (newTextureAvailable) {
        _texture->setExternalTexture(newTextureAndFence.first, newTextureAndFence.second);
    }

#ifdef TIVOLI_WEB_PANEL_FAILED_START
    if (_failedStart) {
        // the main thread takes the answer in the entity's next update: asked for once a build (a queued request)
        if (startAnswered && !_startReportWakeSent.exchange(true)) {
            emit requestRenderUpdate();
        }
        // a retry under way: the card stays until the main thread has taken the retry's first picture
        if (_showsCard.load()) {
            renderFailedCard(args);
            return;
        }
    }
#endif

    static const glm::vec2 texMin(0.0f), texMax(1.0f), topLeft(-0.5f), bottomRight(0.5f);

    gpu::Batch& batch = *args->_batch;
    glm::vec4 color;
    Transform transform;
    bool forward;
    bool transparent;
    withReadLock([&] {
        float fadeRatio = _isFading ? Interpolate::calculateFadeRatio(_fadeStartTime) : 1.0f;
        color = glm::vec4(toGlm(_color), _alpha * fadeRatio);
        color = EntityRenderer::calculatePulseColor(color, _pulseProperties, _created);
        transform = _renderTransform;
        forward = _renderLayer != RenderLayer::WORLD || args->_renderMethod == render::Args::FORWARD;
        transparent = isTransparent();
    });

    if (color.a == 0.0f) {
        return;
    }

    batch.setResourceTexture(0, _texture);

    applyBillboard(transform, _billboardMode, args);   // turned to the camera; mirrored with the selfie picture
    batch.setModelTransform(transform);

    // Turn off jitter for these entities
    batch.pushProjectionJitter();
    DependencyManager::get<GeometryCache>()->bindWebBrowserProgram(batch, transparent, forward, _sideBySide);
    DependencyManager::get<GeometryCache>()->renderQuad(batch, topLeft, bottomRight, texMin, texMax, color, _geometryId);
    batch.popProjectionJitter();
    batch.setResourceTexture(0, nullptr);
}

// The page's web view names a format the engine refused as one of three fixed codes, with the file's name when it is
// 1 to 40 plain characters (controls/FlickableWebViewCore.qml, mediaProblem; html/mediaProblems.js finds it). The
// words are ours; nothing else of the page comes through, and the name is checked again here (no character that
// could start markup reaches a tooltip). For builders only: the page itself tells visitors in plain words, over the
// video's box.
QStringList WebEntityRenderer::loadFailures() const {
    if (QThread::currentThread() != qApp->thread()) {
        return QStringList();   // the surface's root item lives on the main thread
    }
    auto webSurface = resultWithReadLock<QSharedPointer<OffscreenQmlSurface>>([&] { return _webSurface; });
    QQuickItem* root = webSurface ? webSurface->getRootItem() : nullptr;
    if (!root) {
        return QStringList();
    }
    static const QRegularExpression PROBLEM("^(mp4|hls|aac)(?::([A-Za-z0-9._-]{1,40}))?$");
    const auto found = PROBLEM.match(root->property("mediaProblem").toString());
    if (!found.hasMatch()) {
        return QStringList();
    }
    const QString code = found.captured(1);
    const QString name = found.captured(2);
    if (code == "mp4") {
        return { (name.isEmpty() ? QString("Couldn't play a video on this page") : "Couldn't play video " + name)
                 + ": it's an MP4 file, which Darkride can't play. Convert it to WebM (VP9 or AV1)." };
    }
    if (code == "hls") {
        return { (name.isEmpty() ? QString("Couldn't play a live stream on this page") : "Couldn't play live stream " + name)
                 + ": it's HLS, which Darkride can't play. Stream in VP9 or AV1 instead." };
    }
    return { (name.isEmpty() ? QString("Couldn't play a sound on this page") : "Couldn't play sound " + name)
             + ": it's an AAC file, which Darkride can't play. Convert it to MP3 or Ogg." };
}

void WebEntityRenderer::buildWebSurface(const EntityItemPointer& entity, const QString& newSourceURL) {
    if (_quitBegun) {
        return;   // the app is closing: a page made now would outlive the loop that deletes it
    }

    const bool appSurface = _appSurfaces.contains(entity->getID());
    auto entityTreeRenderer = DependencyManager::get<EntityTreeRenderer>();
    if (!appSurface && entityTreeRenderer->getDisableWebEntities()) return;

    if (!appSurface && _currentWebCount >= MAX_CONCURRENT_WEB_VIEWS) {
        qWarning() << "Too many concurrent web views to create new view";
        return;
    }

    _countedWebView = !appSurface;
    if (_countedWebView) {
        ++_currentWebCount;
    }
    const bool appOwned = entity->isLocalEntity() && !entity->isMadeByWorld();
    WebEntityRenderer::acquireWebSurface(newSourceURL, _contentType == ContentType::HtmlContent, appOwned, _webSurface, _cachedWebSurface);
    _fadeStartTime = usecTimestampNow();
    _webSurface->resume();

#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // A world's page is marked as soon as its surface has a source: now if the surface came back from the spare
    // panels with its root item, else when the root item is made (the surface says so on the main thread, after its
    // producer exists). The connection carries `this` and the bool only and goes with the surface's other
    // connections. A second mark of the same pool stores true again. In a run whose panels are not shared with the
    // Vulkan view the surface has no source and the helper returns at its null check. This block is its own, outside
    // the naming below, and needs nothing that a later commit opens for Windows.
    // LOCKS: the update's call of buildWebSurface runs under this renderer's WRITE lock (the withWriteLock block of
    // doRenderUpdateSynchronousTyped); the constructor's call holds none. Neither the helper's two calls nor the
    // connection's lambda takes the renderer's lock or calls into the page: the getter is null tests and one load,
    // the mark is one store under the pools' own small mutex. No layout, no input method, no wait on the panel's
    // thread. KEEP IT SO: nothing that can come back for this renderer's lock belongs in this block.
    if (_webSurface) {
        markIfAWorldsPage(_webSurface, appOwned);
        _connections.push_back(QObject::connect(_webSurface.data(), &::hifi::qml::OffscreenSurface::rootItemCreated, this,
                                                [this, appOwned](QQuickItem*) { markIfAWorldsPage(_webSurface, appOwned); }));
    }

#endif
    _connections.push_back(QObject::connect(this, &WebEntityRenderer::scriptEventReceived, _webSurface.data(), &OffscreenQmlSurface::emitScriptEvent));
    _connections.push_back(QObject::connect(this, &WebEntityRenderer::sendToQmlReceived, _webSurface.data(), &OffscreenQmlSurface::sendToQml));

    const EntityItemID entityItemID = entity->getID();
    
    _connections.push_back(QObject::connect(_webSurface.data(), &OffscreenQmlSurface::webEventReceived, this, &WebEntityRenderer::webEventReceived));
    _connections.push_back(QObject::connect(_webSurface.data(), &OffscreenQmlSurface::webEventReceived, this, [entityItemID](const QVariant& message) {
        emit DependencyManager::get<EntityScriptingInterface>()->webEventReceived(entityItemID, message);
    }));

    _connections.push_back(QObject::connect(_webSurface.data(), &OffscreenQmlSurface::fromQml, this, &WebEntityRenderer::fromQml));
    _connections.push_back(QObject::connect(_webSurface.data(), &OffscreenQmlSurface::fromQml, this, [entityItemID](const QVariant& message) {
        emit DependencyManager::get<EntityScriptingInterface>()->fromQml(entityItemID, message);
    }));

    _tryingToBuildURL = newSourceURL;

#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // The surface's pictures are named on the texture now if the surface has its root item (one back from the spare
    // panels, or one of the VR screen's kept ones), else when the root item is made: the surface says so on the main
    // thread, after its producer exists (OffscreenSurface::rootItemCreated). The connection carries `this` only and
    // goes with the surface's other connections when the surface is let go.
    // buildWebSurface runs ONLY while this renderer holds no surface: its two callers are the constructor (a new
    // object: _webSurface is null) and the update's `if (!_webSurface)` branch. The naming relies on it: a surface
    // acquired over a held one would never be named (namePanelSource refuses while the old one's kept copy is there).
    if (::hifi::qml::panelsOnMetal() && _webSurface) {
        namePanelSource();
        if (!_panelSource) {
            _connections.push_back(QObject::connect(_webSurface.data(), &::hifi::qml::OffscreenSurface::rootItemCreated, this,
                                                    [this](QQuickItem*) { namePanelSource(); }));
        }
    }
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // WINDOWS' TWIN of the block above (entry 63, N5c), the same steps under the same reliance (buildWebSurface runs
    // only while this renderer holds no surface): the Direct3D 11 pictures' source is named now, or when the root
    // item is made.
    if (::hifi::qml::panelsOnDirect3D() && _webSurface) {
        namePanelSource();
        if (!_panelSource) {
            _connections.push_back(QObject::connect(_webSurface.data(), &::hifi::qml::OffscreenSurface::rootItemCreated, this,
                                                    [this](QQuickItem*) { namePanelSource(); }));
        }
    }
#endif
    // a web page's surface: the draw watches for its answer (started or failed) from now on
    if (_failedStart && _contentType == ContentType::HtmlContent) {
        _olderFailedAnswers = 0;
        _startReportWakeSent.store(false);
        _awaitsStartReport.store(true);
    }
#endif
}

#ifdef TIVOLI_WEB_PANEL_FAILED_START
// Main thread: this renderer's surface, if it has one that can say so, is named on the texture as the producer of its
// pictures, and kept in _panelSource for startState. Called at two events (the surface was built; its root item was
// made); the member's own null-ness makes a second call for one surface do nothing. No address is compared.
void WebEntityRenderer::namePanelSource() {
    if (_panelSource || !_webSurface) {   // the main thread writes both: read here without the lock
        return;
    }
    std::shared_ptr<SharedSurfaceSource> source = _webSurface->sharedSurfaceSource();
    if (!source) {
        return;   // no root item yet
    }
    std::shared_ptr<SharedSurfaceSource> kept = source;
    withWriteLock([&] {
        _panelSource.swap(kept);
    });
    // `kept` now holds what the member had (null): let go here, after the unlock
    _texture->setSharedSurfaceSource(std::move(source));
}
#endif

// The app's shutdown calls this once, on the main thread, from inside the quit (Application::cleanupBeforeQuit). Why:
// at a quit the renderers themselves end only when the application object is destroyed, after the event loop has
// returned, and a page's Quick window and web view are deleted by a deferred delete, which nothing delivers by then;
// the web view was then still alive when Qt took its web profile down (a crash at the very end of a quit). A page
// let go here ends inside the quit, like a page of an entity deleted in a running world (the same call,
// destroyWebSurface): a page of its own is deleted by the loop's last delivery of deferred deletes; a page from the
// page cache goes back into it and ends when the app's shutdown destroys the cache, later in the same quit. The
// renderers stay, holding no page.
// NOT let go by this call: a surface the VR screen keeps (the app's release operator hands it over instead of ending
// it). Those are the VR screen's own to end, in its own quit handler (ui/VrScreen.cpp, stopKeeping).
int WebEntityRenderer::releaseAllWebSurfacesForQuit() {
    Q_ASSERT(QThread::currentThread() == qApp->thread());
    _quitBegun = true;
    std::vector<WebEntityRenderer*> renderers;
    {
        auto& live = liveRenderers();
        std::lock_guard<std::mutex> lock(live.mutex);
        renderers.assign(live.set.begin(), live.set.end());
    }
    // a renderer ends on the main thread only (its deleter is deleteLater, RenderableEntityItem.cpp), and no event
    // is handled inside this loop: every pointer copied above stays good until it is done
    int released = 0;
    for (auto renderer : renderers) {
        if (renderer->resultWithReadLock<bool>([&] { return !renderer->_webSurface.isNull(); })) {
            ++released;
        }
        renderer->destroyWebSurface();
    }
    return released;
}

void WebEntityRenderer::destroyWebSurface() {
    QSharedPointer<OffscreenQmlSurface> webSurface;
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // destroyWebSurface runs on the main thread, always: the update (also through letFailedPanelGo), the one-second
    // timer of this object, and the destructor (a renderer is deleted through deleteLater). It is the ONLY way this
    // renderer loses its surface: the surface goes back to the spare panels, or to the VR screen, inside
    // releaseWebSurface below and nowhere else.
    // Panels drawn with Metal: the texture stops naming the surface's pictures FIRST, then the kept copy is taken
    // out in the write-locked step that releases the surface, before the release. A frame in flight that still
    // holds the texture keeps its own reference to the producer and reads no new picture through the texture.
    // With OpenGL chosen _panelSource is always null: one load and one branch here, an empty swap below. The copy
    // swapped out is let go as this function returns: after the unlock, on the main thread.
    std::shared_ptr<SharedSurfaceSource> panelSource;
    if (_panelSource) {
        _texture->setSharedSurfaceSource(nullptr);
    }
#endif
    withWriteLock([&] {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
        panelSource.swap(_panelSource);
#endif
        webSurface.swap(_webSurface);
        _contentType = ContentType::NoContent;

        if (webSurface) {
            if (_countedWebView) {
                --_currentWebCount;
                _countedWebView = false;
            }
            WebEntityRenderer::releaseWebSurface(webSurface, _cachedWebSurface, _connections);
        }
    });
}

glm::vec2 WebEntityRenderer::getWindowSize(const TypedEntityPointer& entity) const {
    glm::vec2 dims = glm::vec2(entity->getScaledDimensions());
    dims *= METERS_TO_INCHES * _dpi;

    // ensure no side is never larger then MAX_WINDOW_SIZE
    float max = (dims.x > dims.y) ? dims.x : dims.y;
    if (max > MAX_WINDOW_SIZE) {
        dims *= MAX_WINDOW_SIZE / max;
    }

    return dims;
}

void WebEntityRenderer::hoverEnterEntity(const PointerEvent& event) {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // While the card is up no input reaches a page: during a retry the new page is alive behind the card, and a
    // click meant for the card must not land on a page nobody can see.
    if (_failedStart && _showsCard.load()) {
        return;
    }
#endif
    if (_inputMode == WebInputMode::MOUSE) {
        handlePointerEvent(event);
        return;
    }

    withReadLock([&] {
        if (_webSurface) {
            PointerEvent webEvent = pointerEventForPage(event);  // as handlePointerEvent: PointerEventForPage.h
            webEvent.setPos2D(event.getPos2D() * (METERS_TO_INCHES * _dpi));
            _webSurface->hoverBeginEvent(webEvent, touchDevice());
        }
    });
}

void WebEntityRenderer::hoverLeaveEntity(const PointerEvent& event) {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // While the card is up no input reaches a page: during a retry the new page is alive behind the card, and a
    // click meant for the card must not land on a page nobody can see.
    if (_failedStart && _showsCard.load()) {
        return;
    }
#endif
    if (_inputMode == WebInputMode::MOUSE) {
        PointerEvent endEvent(PointerEvent::Release, event.getID(), event.getPos2D(), event.getPos3D(), event.getNormal(), event.getDirection(),
            event.getButton(), event.getButtons(), event.getKeyboardModifiers());
        handlePointerEvent(endEvent);
        // QML onReleased is only triggered if a click has happened first.  We need to send this "fake" mouse move event to properly trigger an onExited.
        PointerEvent endMoveEvent(PointerEvent::Move, event.getID());
        handlePointerEvent(endMoveEvent);
        return;
    }

    withReadLock([&] {
        if (_webSurface) {
            PointerEvent webEvent = pointerEventForPage(event);  // as handlePointerEvent: PointerEventForPage.h
            webEvent.setPos2D(event.getPos2D() * (METERS_TO_INCHES * _dpi));
            _webSurface->hoverEndEvent(webEvent, touchDevice());
        }
    });
}

void WebEntityRenderer::handlePointerEvent(const PointerEvent& sent) {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // While the card is up no input reaches a page: during a retry the new page is alive behind the card, and a
    // click meant for the card must not land on a page nobody can see.
    if (_failedStart && _showsCard.load()) {
        return;
    }
#endif
    if (_inputMode == WebInputMode::NONE) return;

    const PointerEvent event = pointerEventForPage(sent);  // which held buttons a move may bring: PointerEventForPage.h
    withReadLock([&] {
        if (!_webSurface) return;

        if (_inputMode == WebInputMode::TOUCH) {
            handlePointerEventAsTouch(event);
        } else {
            handlePointerEventAsMouse(event);
        }
    });
}

void WebEntityRenderer::handlePointerEventAsTouch(const PointerEvent& event) {
    PointerEvent webEvent = event;
    webEvent.setPos2D(event.getPos2D() * (METERS_TO_INCHES * _dpi));
    _webSurface->handlePointerEvent(webEvent, touchDevice());
}

void WebEntityRenderer::handlePointerEventAsMouse(const PointerEvent& event) {
    glm::vec2 windowPos = event.getPos2D() * (METERS_TO_INCHES * _dpi);
    QPointF windowPoint(windowPos.x, windowPos.y);

    Qt::MouseButtons buttons = Qt::NoButton;
    if (event.getButtons() & PointerEvent::PrimaryButton) {
        buttons |= Qt::LeftButton;
    }

    Qt::MouseButton button = Qt::NoButton;
    if (event.getButton() == PointerEvent::PrimaryButton) {
        button = Qt::LeftButton;
    }

    QEvent::Type type;
    switch (event.getType()) {
        case PointerEvent::Press:
            type = QEvent::MouseButtonPress;
            break;
        case PointerEvent::Release:
            type = QEvent::MouseButtonRelease;

            // you cant release "no button" or it will never click
            // this happens in vr and needs to be fixed elsewhere i think
            if (button == Qt::NoButton)
                button = Qt::LeftButton;

            break;
        case PointerEvent::Move:
            type = QEvent::MouseMove;
            break;
        default:
            return;
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // as the surface's own mouse device, never as the real mouse (OffscreenQmlSurface::mouseDevice)
    QMouseEvent mouseEvent(type, windowPoint, windowPoint, windowPoint, button, buttons, event.getKeyboardModifiers(),
                           _webSurface->mouseDevice());
#else
    QMouseEvent mouseEvent(type, windowPoint, windowPoint, windowPoint, button, buttons, event.getKeyboardModifiers());
#endif
    QCoreApplication::sendEvent(_webSurface->getWindow(), &mouseEvent);
}

void WebEntityRenderer::setProxyWindow(QWindow* proxyWindow) {
    withReadLock([&] {
        if (_webSurface) {
            _webSurface->setProxyWindow(proxyWindow);
        }
    });
}

QObject* WebEntityRenderer::getEventHandler() {
#ifdef TIVOLI_WEB_PANEL_FAILED_START
    // While the card is up no input reaches a page: during a retry the new page is alive behind the card, and a
    // click meant for the card must not land on a page nobody can see.
    if (_failedStart && _showsCard.load()) {
        return nullptr;
    }
#endif
    // On the main thread the surface is read WITHOUT the lock: only the main thread ever sets or clears _webSurface
    // (buildWebSurface, destroyWebSurface), so its own read needs none, and this is the one call Qt makes back into
    // this renderer from inside the surface's own work (an input-method question during a layout, a page change or
    // the surface's making), some of which runs under this renderer's write lock.
    if (QThread::currentThread() == qApp->thread()) {
        return _webSurface ? _webSurface->getEventHandler() : nullptr;
    }
    return resultWithReadLock<QObject*>([&]() -> QObject* {
        if (!_webSurface) {
            return nullptr;
        }
        return _webSurface->getEventHandler();
    });
}

void WebEntityRenderer::emitScriptEvent(const QVariant& message) {
    emit scriptEventReceived(message);
}

void WebEntityRenderer::sendToQml(const QVariant& message) {
    emit sendToQmlReceived(message);
}
