//
//  ApplicationOverlay.cpp
//  interface/src/ui/overlays
//
//  Created by Benjamin Arnold on 5/27/14.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "ApplicationOverlay.h"

#include <glm/gtc/type_ptr.hpp>

#include <avatar/AvatarManager.h>
#include <GLMHelpers.h>
#include <GLMHelpers.h>
#include <OffscreenUi.h>
#include <CursorManager.h>
#include <PerfStat.h>

#include "AudioClient.h"
#include "audio/AudioScope.h"
#include "Application.h"

#include "Util.h"
#include "ui/Stats.h"
#include "ui/AvatarInputs.h"
#include "OffscreenUi.h"
#include "InterfaceLogging.h"
#include <QQmlContext>
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <qml/PanelPictures.h>   // the Mac's panels on Vulkan (master plan entry 61)
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <qml/PanelPictures.h>   // Windows' panels on Vulkan (master plan entry 63, N5c)
#endif

const vec4 CONNECTION_STATUS_BORDER_COLOR{ 1.0f, 0.0f, 0.0f, 0.8f };
static const float ORTHO_NEAR_CLIP = -1000.0f;
static const float ORTHO_FAR_CLIP = 1000.0f;

// How a view on Vulkan samples the 2D layer's picture. OpenGL never reads this: it takes an external
// texture by its id with the settings the QML texture cache gave it (libraries/qml TextureCache.cpp: smooth, between
// mips, 8x anisotropic, clamped), and GLExternalTexture::syncSampler does nothing. The Vulkan backend uses the gpu
// texture's own sampler, and createExternal's default is nearest on the top mip only: a 2D layer drawn at any display
// scale but 100 % came out stepped. So the same settings as OpenGL's are given here.
// RenderableWebEntityItem.cpp has the same lines for Web entities: keep the two alike.
static gpu::Sampler qmlPictureSampler() {
    gpu::Sampler::Desc desc(gpu::Sampler::FILTER_ANISOTROPIC, gpu::Sampler::WRAP_CLAMP);
    desc._maxAnisotropy = 8;
    return gpu::Sampler(desc);
}

ApplicationOverlay::ApplicationOverlay()
{
    auto geometryCache = DependencyManager::get<GeometryCache>();
    _domainStatusBorder = geometryCache->allocateID();
    _magnifierBorder = geometryCache->allocateID();
    _qmlGeometryId = geometryCache->allocateID();

#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    // Panels drawn with Metal (Vulkan chosen; the header). This object is a member of the application object: made
    // on the main thread, after the services (the 2D layer's surface among them) and long before the render thread.
    if (hifi::qml::panelsOnMetal()) {
        _uiTexture = gpu::Texture::createExternal(OffscreenQmlSurface::getDiscardLambda(), qmlPictureSampler());
        _uiTexture->setSource("ApplicationOverlay::renderQmlUi");
        if (auto offscreenUi = DependencyManager::get<OffscreenUi>()) {
            // main thread (this object's and the surface's), after the surface has made its producer. The surface is
            // asked again when the signal comes: nothing but `this` is carried by the connection.
            connect(offscreenUi.data(), &hifi::qml::OffscreenSurface::rootItemCreated, this, [this](QQuickItem*) {
                if (auto offscreenUi = DependencyManager::get<OffscreenUi>()) {
                    _uiTexture->setSharedSurfaceSource(offscreenUi->sharedSurfaceSource());
                }
            });
            // and now, should the surface have its root item already (today it never has: the desktop is made
            // later in the start-up; a changed order must not leave a run with no menus)
            if (offscreenUi->getRootItem()) {
                _uiTexture->setSharedSurfaceSource(offscreenUi->sharedSurfaceSource());
            }
        } else {
            qCWarning(interfaceapp) << "The 2D layer's surface does not exist yet; its pictures will not be drawn";
        }
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // WINDOWS' TWIN of the block above (master plan entry 63, N5c): panels drawn with Direct3D 11 (Vulkan chosen).
    // The same steps on the same thread at the same moment; on Windows the block above tests the constant false.
    if (hifi::qml::panelsOnDirect3D()) {
        _uiTexture = gpu::Texture::createExternal(OffscreenQmlSurface::getDiscardLambda(), qmlPictureSampler());
        _uiTexture->setSource("ApplicationOverlay::renderQmlUi");
        if (auto offscreenUi = DependencyManager::get<OffscreenUi>()) {
            connect(offscreenUi.data(), &hifi::qml::OffscreenSurface::rootItemCreated, this, [this](QQuickItem*) {
                if (auto offscreenUi = DependencyManager::get<OffscreenUi>()) {
                    _uiTexture->setSharedSurfaceSource(offscreenUi->sharedSurfaceSource());
                }
            });
            if (offscreenUi->getRootItem()) {
                _uiTexture->setSharedSurfaceSource(offscreenUi->sharedSurfaceSource());
            }
        } else {
            qCWarning(interfaceapp) << "The 2D layer's surface does not exist yet; its pictures will not be drawn";
        }
    }
#endif
}

#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
void ApplicationOverlay::letUiSurfaceGo() {
    if (hifi::qml::panelsOnMetal() && _uiTexture) {
        // the pointer the texture held is let go here, on the main thread, as the setter returns
        _uiTexture->setSharedSurfaceSource(nullptr);
    }
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Windows' twin (entry 63, N5c): the same letting go, main thread, before the 2D layer's surface is destroyed
    if (hifi::qml::panelsOnDirect3D() && _uiTexture) {
        _uiTexture->setSharedSurfaceSource(nullptr);
    }
#endif
}
#endif

ApplicationOverlay::~ApplicationOverlay() {
    auto geometryCache = DependencyManager::get<GeometryCache>();
    if (geometryCache) {
        geometryCache->releaseID(_domainStatusBorder);
        geometryCache->releaseID(_magnifierBorder);
        geometryCache->releaseID(_qmlGeometryId);
    }
}

// Renders the overlays either to a texture or to the screen
void ApplicationOverlay::renderOverlay(RenderArgs* renderArgs) {
    PROFILE_RANGE(render, __FUNCTION__);
    buildFramebufferObject();
    
    if (!_overlayFramebuffer) {
        return; // we can't do anything without our frame buffer.
    }

    // Execute the batch into our framebuffer
    doInBatch("ApplicationOverlay::render", renderArgs->_context, [&](gpu::Batch& batch) {
        PROFILE_RANGE_BATCH(batch, "ApplicationOverlayRender");
        renderArgs->_batch = &batch;
        batch.enableStereo(false);

        int width = _overlayFramebuffer->getWidth();
        int height = _overlayFramebuffer->getHeight();

        batch.setViewportTransform(glm::ivec4(0, 0, width, height));
        batch.setFramebuffer(_overlayFramebuffer);

        // colour only: the layer has no depth target (buildFramebufferObject)
        glm::vec4 color { 0.0f, 0.0f, 0.0f, 0.0f };
        batch.clearColorFramebuffer(gpu::Framebuffer::BUFFER_COLOR0, color);

        // Now render the overlay components together into a single texture
        renderDomainConnectionStatusBorder(renderArgs); // renders the connected domain line
        renderOverlays(renderArgs); // renders Scripts Overlay and AudioScope
        renderQmlUi(renderArgs); // renders a unit quad with the QML UI texture, and the text overlays from scripts
    });

    renderArgs->_batch = nullptr; // so future users of renderArgs don't try to use our batch
}

void ApplicationOverlay::renderQmlUi(RenderArgs* renderArgs) {
    // A view drawn by another graphics backend than OpenGL whose platform has no way yet to hand it the UI's picture
    // (set once at start-up, see the header): the picture is an OpenGL texture that view cannot read, and its quad
    // would cover the world with the backend's stand-in. So nothing is fetched and nothing is drawn; counted, said
    // once. NOT set where this run's panels are drawn with Metal (the Mac with Qt 6, hifi::qml::panelsOnMetal()):
    // there the branch below draws the quad from the 2D layer's shared pictures.
    if (_viewCannotReadUiPicture) {
        if (_uiDrawsSkipped++ == 0) {
            qCWarning(interfaceapp) << "The 2D layer (panels and menus) is not drawn on this graphics backend at this step";
        }
        return;
    }

    PROFILE_RANGE(render, __FUNCTION__);

#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    // Panels drawn with Metal (Vulkan chosen; the header): the texture was made by the constructor and names the 2D
    // layer's producer, from which the backend takes the pictures. Nothing is fetched, no lock is taken and no
    // surface is looked up: the quad is drawn as below and that is all. With OpenGL chosen: this test (two loads, the
    // global's address then its byte, a compare and a branch), then the lines as always.
    if (hifi::qml::panelsOnMetal()) {
        auto geometryCache = DependencyManager::get<GeometryCache>();
        gpu::Batch& batch = *renderArgs->_batch;
        geometryCache->useSimpleDrawPipeline(batch);
        batch.setProjectionTransform(mat4());
        batch.setModelTransform(Transform());
        batch.resetViewTransform();
        batch.setResourceTexture(0, _uiTexture);
        geometryCache->renderUnitQuad(batch, glm::vec4(1), _qmlGeometryId);
        batch.setResourceTexture(0, nullptr);
        return;
    }
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // WINDOWS' TWIN of the block above (master plan entry 63, N5c): panels drawn with Direct3D 11 (Vulkan chosen).
    // The same seven batch calls, nothing fetched, no lock, no look-up. With OpenGL chosen on Windows: one more load of
    // a global's byte and one branch, then the lines as always.
    if (hifi::qml::panelsOnDirect3D()) {
        auto geometryCache = DependencyManager::get<GeometryCache>();
        gpu::Batch& batch = *renderArgs->_batch;
        geometryCache->useSimpleDrawPipeline(batch);
        batch.setProjectionTransform(mat4());
        batch.setModelTransform(Transform());
        batch.resetViewTransform();
        batch.setResourceTexture(0, _uiTexture);
        geometryCache->renderUnitQuad(batch, glm::vec4(1), _qmlGeometryId);
        batch.setResourceTexture(0, nullptr);
        return;
    }
#endif

    if (!_uiTexture) {
        _uiTexture = gpu::Texture::createExternal(OffscreenQmlSurface::getDiscardLambda(), qmlPictureSampler());
        _uiTexture->setSource(__FUNCTION__);
    }
    // Once we move UI rendering and screen rendering to different
    // threads, we need to use a sync object to deteremine when
    // the current UI texture is no longer being read from, and only
    // then release it back to the UI for re-use
    auto offscreenUi = DependencyManager::get<OffscreenUi>();

    OffscreenQmlSurface::TextureAndFence newTextureAndFence;
    bool newTextureAvailable = offscreenUi->fetchTexture(newTextureAndFence);
    if (newTextureAvailable) {
        _uiTexture->setExternalTexture(newTextureAndFence.first, newTextureAndFence.second);
    }
    auto geometryCache = DependencyManager::get<GeometryCache>();
    gpu::Batch& batch = *renderArgs->_batch;
    geometryCache->useSimpleDrawPipeline(batch);
    batch.setProjectionTransform(mat4());
    batch.setModelTransform(Transform());
    batch.resetViewTransform();
    batch.setResourceTexture(0, _uiTexture);
    geometryCache->renderUnitQuad(batch, glm::vec4(1), _qmlGeometryId);
    batch.setResourceTexture(0, nullptr);
}

void ApplicationOverlay::renderOverlays(RenderArgs* renderArgs) {
    PROFILE_RANGE(render, __FUNCTION__);

    gpu::Batch& batch = *renderArgs->_batch;
    auto geometryCache = DependencyManager::get<GeometryCache>();
    geometryCache->useSimpleDrawPipeline(batch);
    auto textureCache = DependencyManager::get<TextureCache>();
    batch.setResourceTexture(0, textureCache->getWhiteTexture());
    int width = renderArgs->_viewport.z;
    int height = renderArgs->_viewport.w;
    mat4 legacyProjection = glm::ortho<float>(0, width, height, 0, ORTHO_NEAR_CLIP, ORTHO_FAR_CLIP);
    batch.setProjectionTransform(legacyProjection);
    batch.setModelTransform(Transform());
    batch.resetViewTransform();

    // Render all of the Script based "HUD" aka 2D overlays.
    qApp->getOverlays().render(renderArgs);
}

void ApplicationOverlay::renderDomainConnectionStatusBorder(RenderArgs* renderArgs) {
    auto geometryCache = DependencyManager::get<GeometryCache>();
    static std::once_flag once;
    std::call_once(once, [&] {
        QVector<vec2> points;
        static const float B = 0.99f;
        points.push_back(vec2(-B));
        points.push_back(vec2(B, -B));
        points.push_back(vec2(B));
        points.push_back(vec2(-B, B));
        points.push_back(vec2(-B));
        geometryCache->updateVertices(_domainStatusBorder, points, CONNECTION_STATUS_BORDER_COLOR);
    });
    auto nodeList = DependencyManager::get<NodeList>();
    if (nodeList && !nodeList->getDomainHandler().isConnected()) {
        gpu::Batch& batch = *renderArgs->_batch;
        auto geometryCache = DependencyManager::get<GeometryCache>();
        geometryCache->useSimpleDrawPipeline(batch);
        batch.setProjectionTransform(mat4());
        batch.setModelTransform(Transform());
        batch.resetViewTransform();
        batch.setResourceTexture(0, DependencyManager::get<TextureCache>()->getWhiteTexture());
        // FIXME: THe line width of CONNECTION_STATUS_BORDER_LINE_WIDTH is not supported anymore, we ll need a workaround

        // TODO animate the disconnect border for some excitement while not connected?
        //double usecs = usecTimestampNow();
        //double secs = usecs / 1000000.0;
        //float scaleAmount = 1.0f + (0.01f * sin(secs * 5.0f));
        //batch.setModelTransform(glm::scale(mat4(), vec3(scaleAmount)));

        geometryCache->renderVertices(batch, gpu::LINE_STRIP, _domainStatusBorder);
    }
}

static const auto COLOR_FORMAT = gpu::Element(gpu::VEC4, gpu::NUINT8, gpu::RGBA);

void ApplicationOverlay::buildFramebufferObject() {
    PROFILE_RANGE(render, __FUNCTION__);

    // On a screen the layer is made at the view's own pixels, the size the display plugin draws it over the view at
    // (getHUDOperator's viewport), so the panels' picture reaches the screen pixel for pixel at every display scale.
    // Made at the UI's size in points it was shrunk here and stretched back there whenever the scale was over 100 %
    // (0.8x then 1.25x at 125 %; half resolution on a Retina screen). Positions and the mouse stay in points
    // (getUiSize): everything drawn into the layer covers it by clip-space coordinates or sets its own projection.
    // In a headset the layer keeps the plugin's fixed UI size.
    // No depth target: every draw into the layer uses the simple draw pipeline, whose depth test is off, and only the
    // colour picture is read afterwards (getOverlayTexture).
    auto layerSize = qApp->isHMDMode() ? glm::uvec2(qApp->getUiSize())
                                       : glm::max(glm::uvec2(qApp->getDeviceSize()), glm::uvec2(1));
    if (!_overlayFramebuffer || layerSize != _overlayFramebuffer->getSize()) {
        _overlayFramebuffer = gpu::FramebufferPointer(gpu::Framebuffer::create("ApplicationOverlay"));
    }

    if (!_overlayFramebuffer->getRenderBuffer(0)) {
        const gpu::Sampler OVERLAY_SAMPLER(gpu::Sampler::FILTER_MIN_MAG_LINEAR, gpu::Sampler::WRAP_CLAMP);
        auto colorBuffer = gpu::Texture::createRenderBuffer(COLOR_FORMAT, layerSize.x, layerSize.y, gpu::Texture::SINGLE_MIP, OVERLAY_SAMPLER);
        _overlayFramebuffer->setRenderBuffer(0, colorBuffer);
    }
}

gpu::TexturePointer ApplicationOverlay::getOverlayTexture() {
    if (!_overlayFramebuffer) {
        return gpu::TexturePointer();
    }
    return _overlayFramebuffer->getRenderBuffer(0);
}
