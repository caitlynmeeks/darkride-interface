//
//  Created by Bradley Austin Davis on 2018/01/09
//  Copyright 2013-2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_RenderCommonTask_h
#define hifi_RenderCommonTask_h

#include <set>
#include <vector>
#include <gpu/BuildAhead.h>
#include <gpu/Pipeline.h>
#include "LightStage.h"
#include "HazeStage.h"
#include "LightingModel.h"

class BeginGPURangeTimer {
public:
    using JobModel = render::Job::ModelO<BeginGPURangeTimer, gpu::RangeTimerPointer>;

    BeginGPURangeTimer(const std::string& name) : _gpuTimer(std::make_shared<gpu::RangeTimer>(name)) {}

    void run(const render::RenderContextPointer& renderContext, gpu::RangeTimerPointer& timer);

protected:
    gpu::RangeTimerPointer _gpuTimer;
};

using GPURangeTimerConfig = render::GPUJobConfig;

class EndGPURangeTimer {
public:
    using Config = GPURangeTimerConfig;
    using JobModel = render::Job::ModelI<EndGPURangeTimer, gpu::RangeTimerPointer, Config>;

    EndGPURangeTimer() {}

    void configure(const Config& config) {}
    void run(const render::RenderContextPointer& renderContext, const gpu::RangeTimerPointer& timer);

protected:
};

// Entry 29 step 2a: while the loading screen is up, the shape plumber's programs are compiled ahead of their first
// draw, one a frame, on the thread that executes the frame (on a Mac every program compiles from source at its first
// bind, 5-130 ms each, and a ride met them as content came into view). Off when the world is presented (the
// interstitial mode's end turns it off); whatever was not reached compiles at first use as before.
class WarmPipelinesConfig : public render::Job::Config {
    Q_OBJECT
    Q_PROPERTY(int perFrame MEMBER perFrame NOTIFY dirty)
    Q_PROPERTY(int warmed READ getWarmed NOTIFY dirty)
    Q_PROPERTY(int left READ getLeft NOTIFY dirty)
public:
    WarmPipelinesConfig() : render::Job::Config(true) {}   // enableable, on until the world is presented
    int perFrame { 4 };   // distinct programs bound per frame (the plumber's pipelines share programs: ~960 keys, ~90 programs)
    int getWarmed() const { return warmed; }
    int getLeft() const { return left; }
    int warmed { 0 };
    int left { 0 };
signals:
    void dirty();
};

class WarmPipelines {
public:
    using Config = WarmPipelinesConfig;
    using JobModel = render::Job::Model<WarmPipelines, Config>;

    // extras: pipelines outside the plumber, bound after its (the sun shadow pass's shape pipelines, 2026-11-07)
    WarmPipelines(const render::ShapePlumberPointer& shapePlumber, const std::vector<gpu::PipelinePointer>& extras = {}) :
        _shapePlumber(shapePlumber), _extras(extras) {}

    void configure(const Config& config);
    void run(const render::RenderContextPointer& renderContext);

protected:
    render::ShapePlumberPointer _shapePlumber;
    std::vector<gpu::PipelinePointer> _extras;
    int _perFrame { 4 };
    size_t _next { 0 };       // the next pipeline to look at: the plumber's filtered ones, then the extras
    int _warmed { 0 };        // distinct programs bound so far
    bool _done { false };
    bool _wasEnabled { true };
    std::set<const gpu::Shader*> _programsBound;   // a program shared by many keys is bound once
};

// Entry 57 (pipeline precompilation): the drain of the build-ahead list (gpu/BuildAhead.h). Once a frame it takes
// waiting pairs from the list and records one Batch::buildPipelineAhead command for each, with the framebuffer the
// pipeline is for set before it: the job's own small depth-only framebuffer for shadow pairs (the shadow maps'
// format; never drawn into), the frame's real forward framebuffer for forward pairs. Nothing is drawn and no pass
// begins. The job exists only where the backend builds ahead (RenderForwardTask::build), and ONLY THE MAIN VIEW'S
// job drains: every view's task carries one, and each asks the list whether it is THE drain (List::isDrainOwner with
// its own config object's address; the application names the main view's job to the list once, by its full path).
// Not a property of the job's config (a script can write those) and not the render mode (the main view runs in
// mirror mode with a mirror camera).
// The deferred task carries no such job: while the main view runs its deferred branch nothing drains (asked pairs wait,
// at most the list's 256), and the display's end line says "the main view's drain job ran NO".
//
// ITS PLACE in the forward task: after the job that makes the frame's framebuffer and before PrepareForward, which
// sets and clears that framebuffer. A set between two draw jobs of the frame would end the target's pass.
// A FRAME: gpu::buildahead::drainStep (atomic reads only; a frame with nothing waiting takes no lock and reads no
// clock), then List::take, then the one batch. A pair given by its shape key is turned into a Pipeline through this
// job's plumbers with ShapePlumber::findPipeline (a lookup; never pickPipeline, which sets the pipeline and binds
// its resources); a key no filter matches is refused to the list (List::refuse: this job is its only caller).
class BuildPipelinesAhead {
public:
    using Inputs = gpu::FramebufferPointer;   // the forward frame's own framebuffer
    using JobModel = render::Job::ModelI<BuildPipelinesAhead, Inputs>;

    // forwardPlumber: the forward draw jobs' own. shadowPlumber: one made with the shadow tasks' state values.
    BuildPipelinesAhead(const render::ShapePlumberPointer& forwardPlumber, const render::ShapePlumberPointer& shadowPlumber) :
        _forwardPlumber(forwardPlumber), _shadowPlumber(shadowPlumber) {}

    void run(const render::RenderContextPointer& renderContext, const Inputs& forwardFramebuffer);

protected:
    render::ShapePlumberPointer _forwardPlumber;
    render::ShapePlumberPointer _shadowPlumber;
    gpu::FramebufferPointer _shadowFramebuffer;      // made at the first frame that hands a shadow pair
    std::vector<gpu::buildahead::Handed> _handed;    // this frame's; emptied before run() returns
    uint64_t _drainFrame { 0 };
    uint64_t _fixedAskedVisit { 0 };                 // the world visit the fixed pairs (the sky) were last asked in
    uint64_t _shapesAskedVisit { 0 };                // and the one the simple shapes' two pairs were asked in
    bool _plainModelAsked { false };                 // the plain model's trio was asked (once a process)
};

class DrawLayered3DConfig : public render::Job::Config {
    Q_OBJECT
        Q_PROPERTY(int numDrawn READ getNumDrawn NOTIFY numDrawnChanged)
        Q_PROPERTY(int maxDrawn MEMBER maxDrawn NOTIFY dirty)
public:
    int getNumDrawn() { return numDrawn; }
    void setNumDrawn(int num) { numDrawn = num; emit numDrawnChanged(); }

    int maxDrawn{ -1 };

signals:
    void numDrawnChanged();
    void dirty();

protected:
    int numDrawn{ 0 };
};

class DrawLayered3D {
public:
    using Inputs = render::VaryingSet4<render::ItemBounds, LightingModelPointer, HazeStage::FramePointer, glm::vec2>;
    using Config = DrawLayered3DConfig;
    using JobModel = render::Job::ModelI<DrawLayered3D, Inputs, Config>;

    DrawLayered3D(bool opaque);

    void configure(const Config& config) { _maxDrawn = config.maxDrawn; }
    void run(const render::RenderContextPointer& renderContext, const Inputs& inputs);

protected:
    render::ShapePlumberPointer _shapePlumber;
    int _maxDrawn; // initialized by Config
    bool _opaquePass { true };
};

class Blit {
public:
    using JobModel = render::Job::ModelI<Blit, gpu::FramebufferPointer>;

    void run(const render::RenderContextPointer& renderContext, const gpu::FramebufferPointer& srcFramebuffer);
};

class NewFramebuffer {
public:
    using Output = gpu::FramebufferPointer;
    using JobModel = render::Job::ModelO<NewFramebuffer, Output>;

    NewFramebuffer(gpu::Element pixelFormat = gpu::Element::COLOR_SRGBA_32);

    void run(const render::RenderContextPointer& renderContext, Output& output);
protected:
    gpu::Element _pixelFormat;
private:
    gpu::FramebufferPointer _outputFramebuffer;
};

class NewOrDefaultFramebuffer {
public:
    using Input = glm::uvec2;
    using Output = gpu::FramebufferPointer;
    using JobModel = render::Job::ModelIO<NewOrDefaultFramebuffer, Input, Output>;

    void run(const render::RenderContextPointer& renderContext, const Input& input, Output& output);
private:
    gpu::FramebufferPointer _outputFramebuffer;
};

class ResolveFramebuffer {
public:
    using Inputs = render::VaryingSet2<gpu::FramebufferPointer, gpu::FramebufferPointer>;
    using Outputs = gpu::FramebufferPointer;
    using JobModel = render::Job::ModelIO<ResolveFramebuffer, Inputs, Outputs>;

    void run(const render::RenderContextPointer& renderContext, const Inputs& source, Outputs& dest);
};

class ExtractFrustums {
public:

    enum Frustum {
        SHADOW_CASCADE0_FRUSTUM = 0,
        SHADOW_CASCADE1_FRUSTUM,
        SHADOW_CASCADE2_FRUSTUM,
        SHADOW_CASCADE3_FRUSTUM,

        SHADOW_CASCADE_FRUSTUM_COUNT,

        VIEW_FRUSTUM = SHADOW_CASCADE_FRUSTUM_COUNT,

        FRUSTUM_COUNT
    };

    using Inputs = LightStage::ShadowFramePointer;
    using Outputs = render::VaryingArray<ViewFrustumPointer, FRUSTUM_COUNT>;
    using JobModel = render::Job::ModelIO<ExtractFrustums, Inputs, Outputs>;

    void run(const render::RenderContextPointer& renderContext, const Inputs& inputs, Outputs& output);
};

// Sets the pipelines a warm-up asked for (GeometryCache::warmWebBrowserPrograms) so their programs compile in this
// frame on the GPU thread with nothing drawn; nothing at all while no warm-up is pending.
class WarmWebBrowserPipelines {
public:
    using JobModel = render::Job::Model<WarmWebBrowserPipelines>;

    WarmWebBrowserPipelines(bool forward) : _forward(forward) {}

    void run(const render::RenderContextPointer& renderContext);

protected:
    bool _forward;
};

class SetRenderMethod {
public:
    using JobModel = render::Job::Model<SetRenderMethod>;

    SetRenderMethod(render::Args::RenderMethod method) : _method(method) {}

    void run(const render::RenderContextPointer& renderContext) { renderContext->args->_renderMethod = _method; }

protected:
    render::Args::RenderMethod _method;
};

#endif // hifi_RenderDeferredTask_h
