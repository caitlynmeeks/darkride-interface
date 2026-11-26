//
//  ApplicationOverlay.h
//  interface/src/ui/overlays
//
//  Created by Benjamin Arnold on 5/27/14.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_ApplicationOverlay_h
#define hifi_ApplicationOverlay_h

#include <cstdint>

#include <gpu/Texture.h>
#include <render/Args.h>


// Handles the drawing of the overlays to the screen
// TODO, move divide up the rendering, displaying and input handling
// facilities of this class
class ApplicationOverlay : public QObject {
    Q_OBJECT
public:
    ApplicationOverlay();
    ~ApplicationOverlay();

    void renderOverlay(RenderArgs* renderArgs);

    gpu::TexturePointer getOverlayTexture(); 

    // Once, by the start-up code, main thread, after a view that another graphics backend than OpenGL draws has
    // started and before the first frame (Application::initializeViewWithoutOpenGL), and ONLY where this run's
    // panels are not drawn with Metal (!hifi::qml::panelsOnMetal(): every such start but the Mac's with Qt 6): that
    // view cannot read the UI's picture (an OpenGL texture), so renderQmlUi issues nothing. Never set with OpenGL,
    // never set where the panels are on Metal (there the view imports the 2D layer's shared pictures and the
    // overlays are drawn); never changed afterwards.
    void setViewCannotReadUiPicture() { _viewCannotReadUiPicture = true; }
    uint64_t uiDrawsSkipped() const { return _uiDrawsSkipped; }

#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    // THE 2D LAYER'S SHARED PICTURES (master plan entry 61, the Mac when the view is drawn with Vulkan:
    // hifi::qml::panelsOnMetal()). renderQmlUi runs on the RENDER thread and the 2D layer's surface gives its
    // producer on the main thread only, so the producer is NAMED on the UI's texture from the main thread, at events:
    // - the constructor (main thread, before the render thread exists) makes the texture, which is never written
    //   again, and asks to hear when the 2D layer's surface has its root item;
    // - then the producer is named on it (once in a run: the 2D layer's surface is made once, at start-up);
    // - letUiSurfaceGo, main thread, once, at shutdown BEFORE the 2D layer's surface is destroyed: null.
    // In such a run renderQmlUi fetches nothing, takes no lock and looks nothing up. With OpenGL none of this is
    // made and the texture is made by the first draw, as always.
    void letUiSurfaceGo();
#endif

private:
    void renderStatsAndLogs(RenderArgs* renderArgs);
    void renderDomainConnectionStatusBorder(RenderArgs* renderArgs);
    void renderQmlUi(RenderArgs* renderArgs);
    void renderOverlays(RenderArgs* renderArgs);
    void buildFramebufferObject();

    float _alpha{ 1.0f };
    float _trailingAudioLoudness{ 0.0f };

    int _domainStatusBorder;
    int _magnifierBorder;

    gpu::TexturePointer _uiTexture;
    gpu::TexturePointer _overlayDepthTexture;
    gpu::TexturePointer _overlayColorTexture;
    gpu::FramebufferPointer _overlayFramebuffer;
    int _qmlGeometryId { 0 };

    bool _viewCannotReadUiPicture { false };
    uint64_t _uiDrawsSkipped { 0 };
};

#endif // hifi_ApplicationOverlay_h
