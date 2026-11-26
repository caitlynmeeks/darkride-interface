//
//  VulkanDisplayPlugin.h
//  libraries/display-plugins-vk/src/display-plugins-vk
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The desktop display path of a run whose 3D view is drawn by Darkride's own Vulkan backend (libraries/gpu-vk).
//  It sits beside the OpenGL display plugin and changes none of it: a present thread of its own with no OpenGL
//  context, the same compositing batches, the composite copied into the window's swapchain image, and the
//  process's one frame pacer reached through PresentPacing exactly as its contract says (PresentPacing.h, items
//  1-8). One process draws with one backend: this plugin exists only in a run where start-up chose Vulkan and
//  startView succeeded.
//
//  NOT DRAWN AT THIS STEP, each said once in the log: the 2D layer (panels and menus; its operator draws nothing
//  until the panels step), headsets, a display texture. The second camera's picture cannot be read back: such a
//  snapshot is answered with a null picture.
//
//  A LOST PICTURE (the device lost or not answering, the backend not this run's, a new window with no surface): one
//  fixed line through the critical category and to stderr, the process's lost flag set once (gpu-vk's VKLive.h),
//  and the app told once through the record's viewLost function. Nothing more is asked of the GPU in that run, not
//  even a destroy; the present loop goes on in fixed rounds that draw nothing, feed the pacer nothing and keep the
//  game loop alive, until the app closes (its dialog, or at once: interface/src/graphics/GraphicsBackendChoice.cpp).
//
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <vector>

#include <QtCore/QTimer>
#include <QtGui/QImage>

#include <plugins/DisplayPlugin.h>
#include <gpu/BackendChoice.h>
#include <gpu/Forward.h>
#include <shared/RateCounter.h>
#include <SimpleMovingAverage.h>

class QWindow;
class RefreshRateController;

namespace vkdisplay {
    // THE START (the BackendChoice record's startBackend function calls this and nothing else). Main thread, once,
    // from Application::initializeViewWithoutOpenGL, with the view's window already made ready for a view without
    // OpenGL (GLWidget::makeViewWithoutOpenGL): the Vulkan instance, the window's surface, the device, the frame's
    // objects and a first swapchain when the view has a size. Then, as its LAST two steps and in this order: the
    // device is named to the backend (gpu::vk::VKBackend::setStartedDevice, the one place) and the gpu library's
    // backend type is set (gpu::Context::init<VKBackend>()). This function is the only path to either.
    // false = it could not start and HAS LEFT NOTHING BEHIND (everything it made is destroyed; neither of the last
    // two steps ran); error reads "at <stage>: <reason>" with stage one of library, instance, surface, device,
    // swapchain. The caller empties the record and the view starts on OpenGL.
    // Fills the hooks the view's widget calls when Qt takes the view's window away or gives it another.
    bool startView(QWindow* viewWindow, gpu::ViewWindowHooks& hooks, std::string& error);

    // After a startView that returned false, main thread: true when the device made by that start stopped answering
    // (a wait for it failed). Then, and only then, the start has NOT taken down what it made: nothing was destroyed
    // and nothing waited for again, and THIS LAUNCH MUST END (the caller says so in fixed words and ends the
    // process; it must not go on to OpenGL on a window that still carries the Vulkan surface). The device was never
    // named to the backend, and neither of startView's last two steps ran.
    bool startDeviceStoppedAnswering();

    // For the record's noteWorldPresented function: the app's arrival gate (true = the loading screen has gone and
    // the world is presented; false = a loading screen is up again). One atomic store; any thread. The present
    // thread tells the backend's pipeline cache at its next present, so "pipelines made after loading" counts
    // from the same moment on this path as the OpenGL path's warm-up and texture boost end.
    void noteWorldPresented(bool presented);

    // For the record's presentProgress function: two atomics kept by the present thread. Any thread.
    gpu::PresentProgress presentProgress();
}

class VulkanDisplayPlugin : public DisplayPlugin {
    using Parent = DisplayPlugin;
    using Mutex = std::mutex;
    using Lock = std::unique_lock<Mutex>;

public:
    VulkanDisplayPlugin();    // in the .cpp, as the destructor is: the diagnostics' reader is known only there
    ~VulkanDisplayPlugin() override;

    // "Desktop", the OpenGL desktop plugin's name: the saved display setting and the by-name lookups
    // (Display.cpp, PluginManager.cpp) find it in either run. The start-up line says which backend draws.
    const QString getName() const override { return NAME; }
    // what the OpenGL desktop plugin answers at every display rate (Basic2DWindowOpenGLDisplayPlugin.h)
    float getTargetFrameRate() const override { return 60.0f; }

    bool activate() override;
    void deactivate() override;
    bool eventFilter(QObject* receiver, QEvent* event) override;
    bool isDisplayVisible() const override { return true; }
    void submitFrame(const gpu::FramePointer& newFrame) override;

    glm::uvec2 getRecommendedRenderSize() const override { return getSurfacePixels(); }
    glm::uvec2 getRecommendedUiSize() const override { return getSurfaceSize(); }

    float presentRate() const override { return _presentRate.rate(); }
    float newFramePresentRate() const override { return _newFrameRate.rate(); }
    float droppedFrameRate() const override { return _droppedFrameRate.rate(); }
    float renderRate() const override { return _renderRate.rate(); }
    // the paced clock (the contract's item 6): the hand-over to the display never waits for the refresh here
    float getPresentPeriod() const override;
    // Test.tracePresents / Test.takePresentTrace, with OpenGLDisplayPlugin's sample fields. Two fields differ in
    // meaning on this path, and every result that quotes them says so: swapUsecs is the WHOLE hand-over (the
    // frame's submit to the GPU and the present call; neither waits for the display unless the swapchain's mode
    // does), and gpuMs is the figure the governor is handed (EARLIER NEW frames' GPU time, averaged: batches,
    // composite and the copy to the window, where OpenGL's spans the batches only; 0 where the device has no GPU
    // timer, which the start line says).
    void setPresentTracing(bool on) override;
    std::vector<PresentSample> takePresentTrace() override;
    int getRequiredThreadCount() const override { return 1; }

    // the 2D layer is not drawn at this step: the operator draws nothing (the panels step fills it)
    std::function<void(gpu::Batch&, const gpu::TexturePointer&)> getHUDOperator() override;
    void copyTextureToQuickFramebuffer(NetworkTexturePointer source, QOpenGLFramebufferObject* target, GLsync* fenceSync) override {}
    void pluginUpdate() override {}

private:
    friend class VulkanPresentThread;
    static const QString NAME;

    // present thread only
    void customize();
    void uncustomize();
    // false: the picture is lost (seen before this present, or in it): the loop must not call the pacer again
    bool present(RefreshRateController* pacer);
    void presentAfterLoss();
    void updateFrameData();
    void updateCompositeFramebuffer();
    void compositeLayers();
    void compositeScene();
    void compositePointer();
    void answerSnapshots(const QImage& composite);
    void render(std::function<void(gpu::Batch& batch)> f);
    void readerLines(int64_t nowNs);    // the diagnostics' 10 s lines (TIVOLI_VULKAN_DIAG only)
    void sayNeverExpected();            // the one line every run writes when the plugin lets go

    glm::uvec2 getSurfaceSize() const;
    glm::uvec2 getSurfacePixels() const;
    void followDisplay();   // main thread: the refresh signal of the display the window is on (the contract's item 7)

    // shared by the main thread and the present thread
    mutable Mutex _presentMutex;
    std::queue<gpu::FramePointer> _newFrameQueue;

    gpu::FramePointer _currentFrame;
    gpu::Frame* _lastFrame { nullptr };
    bool _presentedNewFrame { false };
    gpu::FramebufferPointer _compositeFramebuffer;
    gpu::PipelinePointer _drawTexturePipeline;
    gpu::PipelinePointer _cursorPipeline;
    // false when the gpu context's backend is not this run's Vulkan backend with its device (checked once, at
    // customize): nothing is drawn then and one critical line says so
    bool _backendReady { false };

    struct CursorData {
        QImage image;
        glm::uvec2 size;
        gpu::TexturePointer texture;
    };
    std::map<uint16_t, CursorData> _cursorsData;

    RateCounter<200> _droppedFrameRate;
    RateCounter<200> _newFrameRate;
    RateCounter<200> _presentRate;
    RateCounter<200> _renderRate;

    std::mutex _presentTraceMutex;
    std::vector<PresentSample> _presentTrace;
    std::atomic<bool> _presentTracing { false };
    int _tracePresentRefreshes { 0 };   // refreshes the current gpu frame has been shown for, for the frame trace

    QTimer* _linkTimer { nullptr };
    std::atomic<bool> _pacing { false };   // activated: the paced period is reported upward

    // THE GOVERNOR'S GPU FIGURE (notePresentCost's second argument; RefreshRateController and RefreshRateManager
    // are unchanged). Present thread only. On a device with GPU timestamps: the whole frame's timestamp pair, NEW
    // FRAMES ONLY (a held frame's present only composites), a moving average over 8 readings (the window of the
    // OpenGL path's range timer, gpu/Query.h), read without a wait, so an earlier frame's. On a device without:
    // see governorGpuMs in the .cpp (0 = "no reading").
    MovingAverage<float, 8> _gpuAverage;
    bool _gpuAverageHasSample { false };
    float _lastMadeWaitFigureMs { 0.0f };   // no timestamps: submit to finished, from a wait that was really made
    int64_t _lastMadeWaitAtNs { 0 };
    float governorGpuMs(int64_t nowNs);

    // Plain counts, kept in every run (integer adds on the present thread); the line at uncustomize reads them.
    struct Counts {
        uint64_t presents { 0 }, newFrames { 0 }, notDrawn { 0 };
        uint64_t waitsOverOneMs { 0 };
        float longestWaitMs { 0.0f };
        uint64_t acquiresOverOneMs { 0 };   // the swapchain's next image, waited for inside the clocked work
        float longestAcquireMs { 0.0f };
        uint64_t submitsOverThreeMs { 0 };
        float longestSubmitMs { 0.0f };
        uint64_t frameMemoryFull { 0 }, constantsNotWritten { 0 }, instanceListsNotWritten { 0 };
        uint64_t secondCameraSnapshots { 0 }, snapshotsOfNothing { 0 };
        uint64_t roundsAfterLoss { 0 };
    };
    Counts _counts;
    bool _refusalSaid { false };
    bool _worldPresentedTold { false };   // present thread: what the pipeline cache was last told

    // The diagnostics' reader: made at activate only when TIVOLI_VULKAN_DIAG is set (read once, there), filled and
    // printed on the present thread. Without it nothing is kept, sorted or built into a string.
    struct Diag;
    std::unique_ptr<Diag> _diag;

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // THE 2D LAYER'S DRAW (the Mac with Qt 6: gpu/Texture.h's GPU_TEXTURE_SHARED_SURFACE_SOURCE, the same test; master
    // plan entry 61, M8). The last two members of the class. The pipeline is made and let go on the present thread
    // and copied by the render thread in getHUDOperator; the mutex is for that pointer ALONE: held for a pointer
    // copy, an assignment or a swap out, never while anything else is done.
    gpu::PipelinePointer _hudPipeline;
    std::mutex _hudPipelineMutex;
#endif
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // WINDOWS' TWIN of the block above (master plan entry 63, N5c): the same two members under the same rule, the
    // last two of the class on Windows. The .cpp's lines that use them are under gpu/Texture.h's
    // GPU_TEXTURE_SHARED_SURFACE_SOURCE, which is 1 on Windows with Qt 6 from the same commit.
    gpu::PipelinePointer _hudPipeline;
    std::mutex _hudPipelineMutex;
#endif
};
