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
    // started and before the first frame (Application::initializeViewWithoutOpenGL): that view cannot read the UI's
    // picture (an OpenGL texture), so renderQmlUi issues nothing. Never set with OpenGL; never changed afterwards.
    void setViewCannotReadUiPicture() { _viewCannotReadUiPicture = true; }
    uint64_t uiDrawsSkipped() const { return _uiDrawsSkipped; }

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
