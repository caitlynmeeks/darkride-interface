//
//  Created by Bradley Austin Davis on 2018/01/09
//  Copyright 2013-2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "RenderCommonTask.h"

#include "FadeEffect.h"

#include <chrono>

#include <gpu/BuildAhead.h>
#include <gpu/Context.h>
#include <gpu/Framebuffer.h>
#include <gpu/Texture.h>
#include <graphics/ShaderConstants.h>
#include <graphics/Skybox.h>
#include <model-baker/MeshVertexLayout.h>

#include "render-utils/ShaderConstants.h"
#include "DeferredLightingEffect.h"
#include "GeometryCache.h"
#include "RenderUtilsLogging.h"

namespace ru {
    using render_utils::slot::texture::Texture;
    using render_utils::slot::buffer::Buffer;
}

namespace gr {
    using graphics::slot::texture::Texture;
    using graphics::slot::buffer::Buffer;
}


using namespace render;
extern void initForwardPipelines(ShapePlumber& plumber, const render::ShapePipeline::BatchSetter& batchSetter, const render::ShapePipeline::ItemSetter& itemSetter);

void WarmWebBrowserPipelines::run(const render::RenderContextPointer& renderContext) {
    if (!GeometryCache::takeWebBrowserWarmup()) {
        return;
    }
    auto geometryCache = DependencyManager::get<GeometryCache>();
    gpu::doInBatch("WarmWebBrowserPipelines", renderContext->args->_context, [&](gpu::Batch& batch) {
        // the opaque and the transparent (a page fading in) web-browser pipelines of this render method, not side by
        // side: setting a pipeline syncs its program, which compiles it the first time
        batch.setPipeline(geometryCache->getWebBrowserProgram(false, _forward, false));
        batch.setPipeline(geometryCache->getWebBrowserProgram(true, _forward, false));
    });
}

void BeginGPURangeTimer::run(const render::RenderContextPointer& renderContext, gpu::RangeTimerPointer& timer) {
    timer = _gpuTimer;
    gpu::doInBatch("BeginGPURangeTimer", renderContext->args->_context, [&](gpu::Batch& batch) {
        _gpuTimer->begin(batch);
    });
}

void EndGPURangeTimer::run(const render::RenderContextPointer& renderContext, const gpu::RangeTimerPointer& timer) {
    gpu::doInBatch("EndGPURangeTimer", renderContext->args->_context, [&](gpu::Batch& batch) {
        timer->end(batch);
    });
    
    auto config = std::static_pointer_cast<Config>(renderContext->jobConfig);
    config->setGPUBatchRunTime(timer->getGPUAverage(), timer->getBatchAverage());
}

void WarmPipelines::configure(const Config& config) {
    _perFrame = std::max(1, config.perFrame);
    if (_wasEnabled && !config.isEnabled() && !_done && _shapePlumber && _next > 0) {
        // the loading screen ended first: what was not reached compiles at its first use, as before. Only for a job
        // that ran: the main view's other branch (forward or deferred) never runs and is paused by the same signal.
        qCDebug(renderutils) << "WarmPipelines: paused at" << _warmed << "programs warmed,"
                             << (_shapePlumber->getFilteredPipelines().size() + _extras.size() - _next) << "pipelines not looked at";
    }
    _wasEnabled = config.isEnabled();
}

void WarmPipelines::run(const RenderContextPointer& renderContext) {
    if (_done || !_shapePlumber) {
        return;
    }
    const auto& pipelines = _shapePlumber->getFilteredPipelines();
    const size_t count = pipelines.size() + _extras.size();
    if (_next >= count) {
        _done = true;
        qCDebug(renderutils) << "WarmPipelines: done," << _warmed << "programs warmed of" << count << "pipelines";
        return;
    }
    gpu::doInBatch("WarmPipelines", renderContext->args->_context, [&](gpu::Batch& batch) {
        // binding a pipeline compiles its program the first time (the backend's sync); nothing is drawn; a program many
        // keys share is bound once, and a frame binds perFrame distinct programs (the keys sharing them cost nothing)
        int bound = 0;
        while (bound < _perFrame && _next < count) {
            const size_t index = _next++;
            gpu::PipelinePointer pipeline;
            if (index < pipelines.size()) {
                const auto& shapePipeline = pipelines[index].pipeline;
                if (shapePipeline) {
                    pipeline = shapePipeline->pipeline;
                }
            } else {
                pipeline = _extras[index - pipelines.size()];
            }
            if (!pipeline || !pipeline->getProgram()) {
                continue;
            }
            const gpu::Shader* program = pipeline->getProgram().get();
            if (!_programsBound.insert(program).second) {
                continue;   // already bound by an earlier key
            }
            batch.setPipeline(pipeline);
            ++bound;
            ++_warmed;
        }
    });
    auto config = std::static_pointer_cast<Config>(renderContext->jobConfig);
    if (config) {
        config->warmed = _warmed;
        config->left = (int)(count - _next);
    }
}

void BuildPipelinesAhead::run(const RenderContextPointer& renderContext, const Inputs& forwardFramebuffer) {
    gpu::buildahead::List* const list = gpu::buildahead::list();
    if (!list || !list->isDrainOwner(static_cast<const QObject*>(renderContext->jobConfig.get())) || !forwardFramebuffer) {
        return;   // no list; or not the one job the application named (the main view's)
    }
    list->noteDrainSeen();
    // THE FIXED PAIRS, asked once a world visit by this job (the owner's: the main view's), before the step below so
    // they are handed with the visit's first pairs: the sky's forward pipeline. It takes no vertex input, so its
    // pair has no format (the backend keys such a program without one) and it is one pipeline whatever was drawn
    // before it. Asked whether or not this world draws a sky: one pipeline a process at most (later visits find
    // it kept). A frame after the first of a visit pays one atomic read and one compare here.
    const uint64_t visit = list->visit();
    if (visit != _fixedAskedVisit) {
        gpu::buildahead::Pair sky;
        sky.pipeline = graphics::Skybox::pipelineFor(true);
        sky.primitive = gpu::TRIANGLE_STRIP;
        sky.target = gpu::buildahead::Target::Forward;
        list->ask(sky);
        _fixedAskedVisit = visit;
    }
    // THE SIMPLE SHAPES' TWO PAIRS, asked at most once a world visit, in the first frame after a Shape entity was
    // made in it (its renderer's constructor notes that to the list; the pipelines are GeometryCache's, looked up
    // on this thread only). Once asked in this visit: the one compare below with the visit read above, and the
    // note is not read again, so a world that makes and deletes shapes every frame causes no ask a frame. Before
    // any Shape of the visit: the compare and one atomic read. No lock in either case.
    if (visit != _shapesAskedVisit && list->seen(gpu::buildahead::Seen::SimpleShapes)) {
        GeometryCache::askSimpleShapePipelinesAhead(*list);
        _shapesAskedVisit = visit;
    }
    // THE PLAIN MODEL'S TRIO, asked ONCE A PROCESS, in this job's first frame (so before the first arrival's gate,
    // and the hold covers them): the pipelines a static model with normals and one set of texture coordinates draws
    // with: forward opaque, forward translucent, and the shadow passes'. Why fixed: the interface's own overlay
    // models (the controllers' and the teleport's) always come, made by scripts that start at the arrival, often
    // just after the gate, where their first draws built these three (the laptop's round 17). The format is the
    // model baker's own function for every mesh (MeshVertexLayout.h), so it cannot drift from a built mesh's; the
    // keys are the ones ModelMeshPartPayload::setShapeKey and askAhead give such a part. An engine constant: no
    // world, script or file has a word in it. Marked to be kept over a world change (a first arrival that is
    // left before they were built); once built, the backend keeps the pipelines with their programs.
    // A model with another layout (vertex colours, a second set of coordinates, a normal map's key) asks its own
    // pairs when its parts are made, as before. From the second frame on: one bool read.
    if (!_plainModelAsked && list->hasRoom()) {
        _plainModelAsked = true;
        gpu::Offset stride = 0;
        gpu::buildahead::Pair pair;
        pair.format = baker::plainStaticMeshFormat(stride);
        pair.strides[0] = (uint16_t)stride;
        pair.primitive = gpu::TRIANGLES;
        pair.byShapeKey = true;
        pair.keptOverVisits = true;
        pair.target = gpu::buildahead::Target::Forward;
        pair.shapeKeyBits = (uint32_t)render::ShapeKey::Builder().withMaterial().build()._flags.to_ulong();
        list->ask(pair);
        pair.shapeKeyBits = (uint32_t)render::ShapeKey::Builder().withTranslucent().withMaterial().build()._flags.to_ulong();
        list->ask(pair);
        pair.target = gpu::buildahead::Target::Shadow;
        pair.shapeKeyBits = (uint32_t)render::ShapeKey::Builder().build()._flags.to_ulong();
        list->ask(pair);
    }
    size_t max = 0;
    switch (gpu::buildahead::drainStep(*list, max)) {
        case gpu::buildahead::Drain::Nothing:
            return;
        case gpu::buildahead::Drain::HeldForARide:
            list->noteHeldForARide();
            return;
        case gpu::buildahead::Drain::Take:
            break;
    }
    _handed.clear();
    const int64_t nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    list->take(max, ++_drainFrame, nowNs, _handed);
    // a pair given by its shape key gets its Pipeline here, as a draw's would, by a lookup alone
    size_t commands = 0;
    bool shadowPairs = false;
    for (gpu::buildahead::Handed& one : _handed) {
        if (one.pair.byShapeKey) {
            const render::ShapePlumberPointer& plumber = one.pair.target == gpu::buildahead::Target::Shadow ? _shadowPlumber : _forwardPlumber;
            const render::ShapePipelinePointer shapePipeline = plumber
                ? plumber->findPipeline(render::ShapeKey(render::ShapeKey::Flags(one.pair.shapeKeyBits))) : render::ShapePipelinePointer();
            if (!shapePipeline || !shapePipeline->pipeline) {
                list->refuse(one.ticket);   // no filter matches the key: done as refused, never handed again
                one.ticket = 0;
                continue;
            }
            one.pair.pipeline = shapePipeline->pipeline;
        }
        ++commands;
        shadowPairs = shadowPairs || one.pair.target == gpu::buildahead::Target::Shadow;
    }
    if (commands > 0) {
        if (shadowPairs && !_shadowFramebuffer) {
            // the shadow maps' formats and nothing else of them: no colour, this depth element, one sample (the
            // sun's cascades, LightStage.cpp; the lights' atlases, RenderLocalShadowTask.cpp). A few texels, made once.
            auto depthFormat = gpu::Element(gpu::SCALAR, gpu::FLOAT, gpu::DEPTH);
            const gpu::TexturePointer depth = gpu::Texture::createRenderBuffer(depthFormat, 4, 4);
            _shadowFramebuffer = gpu::FramebufferPointer(gpu::Framebuffer::create("Build-ahead shadow formats"));
            _shadowFramebuffer->setDepthBuffer(depth, depthFormat);
        }
        gpu::doInBatch("BuildPipelinesAhead", renderContext->args->_context, [&](gpu::Batch& batch) {
            // the shadow pairs first, the forward pairs last: the batch leaves the backend on the frame's own
            // framebuffer whenever it set that one, and the next job (PrepareForward) sets it in any case
            for (const gpu::buildahead::Target target : { gpu::buildahead::Target::Shadow, gpu::buildahead::Target::Forward }) {
                bool set = false;
                for (const gpu::buildahead::Handed& one : _handed) {
                    if (one.ticket == 0 || one.pair.target != target) {
                        continue;
                    }
                    if (!set) {
                        batch.setFramebuffer(target == gpu::buildahead::Target::Shadow ? _shadowFramebuffer : forwardFramebuffer);
                        set = true;
                    }
                    batch.buildPipelineAhead(one.pair.pipeline, one.pair.format, one.pair.primitive, one.pair.strides, one.ticket);
                }
            }
        });
    }
    _handed.clear();   // the list and the batch hold the pairs' objects from here on, not this job
}

DrawLayered3D::DrawLayered3D(bool opaque) :
    _shapePlumber(std::make_shared<ShapePlumber>()),
    _opaquePass(opaque) {
    auto fadeEffect = DependencyManager::get<FadeEffect>();
    initForwardPipelines(*_shapePlumber, fadeEffect->getBatchSetter(), fadeEffect->getItemUniformSetter());
}

void DrawLayered3D::run(const RenderContextPointer& renderContext, const Inputs& inputs) {
    assert(renderContext->args);
    assert(renderContext->args->hasViewFrustum());

    auto config = std::static_pointer_cast<Config>(renderContext->jobConfig);

    const auto& inItems = inputs.get0();
    const auto& lightingModel = inputs.get1();
    // inputs.get2() is the frame's haze list; the layered pass reads the default haze from the stage instead
    const auto jitter = inputs.get3();
    
    config->setNumDrawn((int)inItems.size());
    emit config->numDrawnChanged();

    RenderArgs* args = renderContext->args;

    graphics::HazePointer haze;
    const auto& hazeStage = renderContext->args->_scene->getStage<HazeStage>();
    if (hazeStage) {
        // The layered pass wants the engine's default haze, which has haze disabled: read it by the index the stage
        // recorded for it (null until it exists, then no haze). Until 2026-11-07 this took the frame's last pushed haze
        // as "always the disabled default", which held only while SetupZones pushed index 0 last and index 0 was the
        // default's; a zone drawn before the default existed held index 0 and its haze was taken for the whole session.
        haze = hazeStage->getHaze(hazeStage->getDefaultHaze());
    }

    // Clear the framebuffer without stereo
    // Needs to be distinct from the other batch because using the clear call 
    // while stereo is enabled triggers a warning
    if (_opaquePass) {
        gpu::doInBatch("DrawLayered3D::run::clear", args->_context, [&](gpu::Batch& batch) {
            batch.enableStereo(false);
            batch.clearFramebuffer(gpu::Framebuffer::BUFFER_DEPTH, glm::vec4(), 0.0f, 0, false); // depth 0 is the far plane (reversed-Z)
        });
    }

    if (!inItems.empty()) {
        // Render the items
        gpu::doInBatch("DrawLayered3D::main", args->_context, [&](gpu::Batch& batch) {
            args->_batch = &batch;
            batch.setViewportTransform(args->_viewport);
            batch.setStateScissorRect(args->_viewport);

            glm::mat4 projMat;
            Transform viewMat;
            args->getViewFrustum().evalProjectionMatrix(projMat);
            args->getViewFrustum().evalViewTransform(viewMat);

            batch.setProjectionTransform(projMat);
            batch.setProjectionJitter(jitter.x, jitter.y);
            batch.setViewTransform(viewMat);

            // Setup lighting model for all items;
            batch.setUniformBuffer(ru::Buffer::LightModel, lightingModel->getParametersBuffer());
            batch.setResourceTexture(ru::Texture::AmbientFresnel, lightingModel->getAmbientFresnelLUT());

            if (haze) {
                batch.setUniformBuffer(graphics::slot::buffer::Buffer::HazeParams, haze->getHazeParametersBuffer());
            }

            if (_opaquePass) {
                renderStateSortShapes(renderContext, _shapePlumber, inItems, _maxDrawn);
            } else {
                renderShapes(renderContext, _shapePlumber, inItems, _maxDrawn);
            }
            args->_batch = nullptr;
        });
    }
}

void Blit::run(const RenderContextPointer& renderContext, const gpu::FramebufferPointer& srcFramebuffer) {
    assert(renderContext->args);
    assert(renderContext->args->_context);

    RenderArgs* renderArgs = renderContext->args;
    auto blitFbo = renderArgs->_blitFramebuffer;

    if (!blitFbo) {
        qCWarning(renderutils) << "Blit::run - no blit frame buffer.";
        return;
    }

    // Determine size from viewport
    int width = renderArgs->_viewport.z;
    int height = renderArgs->_viewport.w;

    // Blit primary to blit FBO
    auto primaryFbo = srcFramebuffer;

    gpu::doInBatch("Blit", renderArgs->_context, [&](gpu::Batch& batch) {
        batch.setFramebuffer(blitFbo);

        gpu::Vec4i rect;
        rect.z = width;
        rect.w = height;

        batch.blit(primaryFbo, rect, blitFbo, rect);
    });
}

NewFramebuffer::NewFramebuffer(gpu::Element pixelFormat) {
    _pixelFormat = pixelFormat;
}

void NewFramebuffer::run(const render::RenderContextPointer& renderContext, Output& output) {
    RenderArgs* args = renderContext->args;
    glm::uvec2 frameSize(args->_viewport.z, args->_viewport.w);
    output.reset();

    if (_outputFramebuffer && _outputFramebuffer->getSize() != frameSize) {
        _outputFramebuffer.reset();
    }

    if (!_outputFramebuffer) {
        _outputFramebuffer = gpu::FramebufferPointer(gpu::Framebuffer::create("newFramebuffer.out"));
        auto colorFormat = _pixelFormat;
        auto defaultSampler = gpu::Sampler(gpu::Sampler::FILTER_MIN_MAG_LINEAR);
        auto colorTexture = gpu::Texture::createRenderBuffer(colorFormat, frameSize.x, frameSize.y, gpu::Texture::SINGLE_MIP, defaultSampler);
        _outputFramebuffer->setRenderBuffer(0, colorTexture);
    }

    output = _outputFramebuffer;
}

void NewOrDefaultFramebuffer::run(const render::RenderContextPointer& renderContext, const Input& input, Output& output) {
    RenderArgs* args = renderContext->args;
    // auto frameSize = input;
    glm::uvec2 frameSize(args->_viewport.z, args->_viewport.w);
    output.reset();

    // First if the default Framebuffer is the correct size then use it
    auto destBlitFbo = args->_blitFramebuffer;
    if (destBlitFbo && destBlitFbo->getSize() == frameSize) {
        output = destBlitFbo;
        return;
    }

    // Else use the lodal Framebuffer
    if (_outputFramebuffer && _outputFramebuffer->getSize() != frameSize) {
        _outputFramebuffer.reset();
    }

    if (!_outputFramebuffer) {
        _outputFramebuffer = gpu::FramebufferPointer(gpu::Framebuffer::create("newOrDefaultFramebuffer.out"));
        auto colorFormat = gpu::Element::COLOR_SRGBA_32;
        auto defaultSampler = gpu::Sampler(gpu::Sampler::FILTER_MIN_MAG_LINEAR);
        auto colorTexture = gpu::Texture::createRenderBuffer(colorFormat, frameSize.x, frameSize.y, gpu::Texture::SINGLE_MIP, defaultSampler);
        _outputFramebuffer->setRenderBuffer(0, colorTexture);
    }

    output = _outputFramebuffer;
}

void ResolveFramebuffer::run(const render::RenderContextPointer& renderContext, const Inputs& inputs, Outputs& outputs) {
    RenderArgs* args = renderContext->args;
    auto srcFbo = inputs.get0();
    auto destFbo = inputs.get1();

    if (!destFbo) {
        destFbo = args->_blitFramebuffer;
    }
    outputs = destFbo;

    // Check valid src and dest
    if (!srcFbo || !destFbo) {
        return;
    }
    
    // Check valid size for sr and dest
    auto frameSize(srcFbo->getSize());
    if (destFbo->getSize() != frameSize) {
        return;
    }

    gpu::Vec4i rectSrc;
    rectSrc.z = frameSize.x;
    rectSrc.w = frameSize.y;
    gpu::doInBatch("Resolve", args->_context, [&](gpu::Batch& batch) { 
        batch.blit(srcFbo, rectSrc, destFbo, rectSrc);
    });
}

 void ExtractFrustums::run(const render::RenderContextPointer& renderContext, const Inputs& inputs, Outputs& output) {
    assert(renderContext->args);
    assert(renderContext->args->_context);

    RenderArgs* args = renderContext->args;

    const auto& shadowFrame = inputs;

    // Return view frustum
    auto& viewFrustum = output[VIEW_FRUSTUM].edit<ViewFrustumPointer>();
    if (!viewFrustum) {
        viewFrustum = std::make_shared<ViewFrustum>(args->getViewFrustum());
    } else {
        *viewFrustum = args->getViewFrustum();
    }

    // Return shadow frustum
    LightStage::ShadowPointer globalShadow;
    if (shadowFrame && !shadowFrame->_objects.empty() && shadowFrame->_objects[0]) {
        globalShadow = shadowFrame->_objects[0];
    }
    for (auto i = 0; i < SHADOW_CASCADE_FRUSTUM_COUNT; i++) {
        auto& shadowFrustum = output[SHADOW_CASCADE0_FRUSTUM+i].edit<ViewFrustumPointer>();
        if (globalShadow && i<(int)globalShadow->getCascadeCount()) {
            auto& cascade = globalShadow->getCascade(i);
            shadowFrustum = cascade.getFrustum();
        } else {
            shadowFrustum.reset();
        }
    }
}

