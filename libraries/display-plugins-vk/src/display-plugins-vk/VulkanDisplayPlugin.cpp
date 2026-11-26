//
//  VulkanDisplayPlugin.cpp
//  libraries/display-plugins-vk/src/display-plugins-vk
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See VulkanDisplayPlugin.h. Three parts: the view (device, surface, swapchain, a frame's hand-over), the present
//  thread (the OpenGL plugin's loop without a context), and the display plugin (the pacer's contract, item by item).
//
//  ONE ENVIRONMENT READ in this library: TIVOLI_VULKAN_DIAG, once, at activate. It turns on counters and log lines
//  only; it chooses no present mode, no validation and no path.
//
#include "VulkanDisplayPlugin.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include <QtCore/QCoreApplication>
#include <QtCore/QThread>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtWidgets/QWidget>

#include <DependencyManager.h>
#include <GLMHelpers.h>
#include <SharedUtil.h>
#include <CursorManager.h>
#include <FrameTrace.h>

#include <gl/GLWidget.h>   // the container's primary widget is one: its size and its window
#include <gl/GLHelpers.h>
#include <gl/Context.h>

#include <gpu/Batch.h>
#include <gpu/BuildAhead.h>
#include <gpu/Context.h>
#include <gpu/Frame.h>
#include <gpu/FrameIOKeys.h>
#include <gpu/Texture.h>
#include <gpu/vk/VKBackend.h>
#include <gpu/vk/VKCompiledIn.h>
#include <gpu/vk/VKLive.h>
#include <gpu/vk/VKPipeline.h>
#include <gpu/vk/VKShader.h>
#include <gpu/vk/VKTexture.h>
#include <shaders/Shaders.h>
#include <vk/Context.h>
#include <vk/Swapchain.h>
#include <vk/MetalSurface.h>
#include <vk/Win32Surface.h>

#include <ui-plugins/PluginContainer.h>

#include <display-plugins/CompositorHelper.h>
#include <display-plugins/DisplayLink.h>
#include <display-plugins/Logging.h>
#include <display-plugins/PresentPacing.h>
#include <display-plugins/RefreshRateController.h>

using namespace shader::gpu::program;

extern QThread* RENDER_THREAD;

namespace {

int64_t steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The presents' progress, for the once-a-second stall report (the record's presentProgress function). Kept by the
// present thread: one relaxed add a present, as the OpenGL loop pays.
std::atomic<uint64_t> presentsDone { 0 };
std::atomic<bool> loopIdle { true };
// the app's arrival gate as the main thread last said it (vkdisplay::noteWorldPresented); read once a present
std::atomic<bool> worldPresented { false };

// The swapchain's present mode in words, for the line written each time a swapchain is made. What each can do to a
// picture or to a ride figure is part of the line, so a report quotes it and judges nothing the mode cannot show.
const char* presentModeWords(VkPresentModeKHR mode) {
    switch (mode) {
        case VK_PRESENT_MODE_IMMEDIATE_KHR:
#if defined(Q_OS_MACOS)
            return "IMMEDIATE (display sync off): a tear is possible, not judged";
#else
            return "IMMEDIATE (not synced to the display): can tear";
#endif
        case VK_PRESENT_MODE_MAILBOX_KHR:
            return "MAILBOX (not synced; whole pictures only: the newest replaces a waiting one)";
        case VK_PRESENT_MODE_FIFO_KHR:
            return "FIFO (the present call waits for the display, a second wait beside the pacer: a ride figure on it is not comparable)";
        case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
            return "FIFO_RELAXED";
        default:
            return "another mode";
    }
}

// THE LOSS. The GPU was reset under this process or the device no longer answers (eight places below), the gpu
// context's backend is not this run's (customize), or the view's new window takes no surface (windowCame): the view
// has no picture any more and nothing more may be asked of the GPU. THE ONE PLACE the process's lost flag is set
// (gpu::vk::noteDeviceLost, VKLive.h); its compare-exchange decides, so whichever threads see a loss, ONE line is
// written and ONE call is made in a process. The process lives on: the app's side (the record's viewLost function,
// which only queues a call to the main thread) unticks the setting, cuts the view's input and tells the person, or
// closes at once (interface/src/graphics/GraphicsBackendChoice.cpp). The caller may hold the view's mutex.
// THE LINE'S FIRST WORDS ARE FIXED (a runner and a timing kit match them: a leg with this line is void for time).
// The place and the cause are words of this file; the only outside value is the result's number.
const char* const LOSS_LINE_PREFIX = "Vulkan view: PICTURE LOST at";
// a START whose device stopped answering (VulkanView::lost while _inStart): its own fixed first words, once
const char* const FAILED_START_LINE_PREFIX = "Vulkan view: THE START'S DEVICE STOPPED ANSWERING at";
const char* const CAUSE_DEVICE = "DEVICE LOST";
// a frame the GPU did not take (the submit failed with a result other than a lost device): the run ends the same way
const char* const CAUSE_REFUSED = "FRAME REFUSED";

// the pipeline build-ahead list's counts in words (gpu/BuildAhead.h), or that this process has none
static std::string buildAheadListText() {
    const gpu::buildahead::List* const list = gpu::buildahead::list();
    return list ? gpu::buildahead::text(list->counts()) : std::string("none in this process");
}

void pictureLost(gpu::ViewLoss::Kind kind, const char* place, const char* cause, int result) {
    if (!gpu::vk::noteDeviceLost()) {
        return;   // seen before, by this thread or another: said and sent already
    }
    // nothing more can be built: the pipeline build-ahead list hands nothing from here on and refuses every ask
    // (atomics only: no lock, nothing let go; gpu/BuildAhead.h). No frame is executed after a loss
    // (presentAfterLoss), so without this its drain would hand the same pairs again at every no-answer backstop.
    if (gpu::buildahead::List* const buildAhead = gpu::buildahead::list()) {
        buildAhead->stopHanding();
    }
    qCCritical(displayPlugins).nospace() << LOSS_LINE_PREFIX << " " << place << " (" << cause << ", result " << result
        << "): nothing more is asked of the GPU in this run. Send this log.";
    // the same words to the terminal, flushed: a runner's capture reads them whatever becomes of the log file's queue
    fprintf(stderr, "%s %s (%s, result %d): nothing more is asked of the GPU in this run.\n", LOSS_LINE_PREFIX, place, cause, result);
    fflush(stderr);
    const auto listener = gpu::backendChoice().viewLost;
    if (!listener) {
        // never expected (the record's slot is filled with the others, before the view starts): a view that is lost
        // with nobody to tell must not run on blank, so the process ends as it did before there was a listener
        fprintf(stderr, "Vulkan view: nobody listens for the loss: the client ends here (exit %d).\n", gpu::ViewLoss::EXIT_CODE);
        fflush(stdout);
        fflush(stderr);
        std::_Exit(gpu::ViewLoss::EXIT_CODE);
    }
    gpu::ViewLoss loss;
    loss.kind = kind;
    loss.place = place;
    loss.result = result;
    listener(loss);
}

// The view's size in pixels: ONE expression, asked by the start for the first swapchain and by the present thread
// at every frame, so the start's swapchain is the one the first frame finds wherever the view's size has not
// changed in between.
glm::uvec2 viewPixels(const QSize& size, qreal pixelRatio) {
    return toGlm(size * pixelRatio);
}

// The view's Vulkan side: the instance and device, the view's surface and its swapchain, two command buffers a
// frame. The mutex is held by the present thread through a whole frame (beginFrame to endFrame) and by the main
// thread when Qt takes the view's window away or gives it another, so a surface never goes while a frame draws to
// it. The main thread waits for the device under it at those moments (a dock joining or leaving the main window,
// full screen): a ride in front never meets one mid-ride.
class VulkanView {
public:
    static VulkanView& instance() {
        // Kept for the life of the process: no destructor runs on the device at exit. The present thread's last
        // act empties the backend's trash up to the last finished frame; the device goes with the process.
        static VulkanView* view = new VulkanView();
        return *view;
    }

    bool start(QWindow* window, gpu::ViewWindowHooks& hooks, std::string& error);
    const vkutil::Context& context() const { return _context; }
    bool started() const { return _started; }
    // a START's device wait failed (item 7): start() returned false and NOTHING it made was destroyed or waited for
    // again; the launch must end (vkdisplay::startDeviceStoppedAnswering). Main thread, start-up.
    bool startDeviceFailed() const { return _startDeviceFailed; }
    bool frameInFlight() {
        std::lock_guard<std::mutex> lock(_mutex);
        return _frameInFlight;
    }

    // Present thread: THE ONE WAIT for the frame handed over last (so its command buffers and the backend's
    // per-frame memory can be used again). Bounded: 2 s, then asked again at the next present and counted. Returns
    // the milliseconds it took. On success the frame is noted finished (gpu::vk::noteFrameFinished, site 1 of 2).
    // Takes the view's mutex for the whole call: the main thread's swapchain change (windowGoing, windowCame) reads
    // and writes the same flag and fence under it, and is not always under the global view-change lock.
    float waitForLastFrame();
    bool lastWaitFoundDone { true };   // the frame was finished already when asked: no wait was made
    float lastStatusMs { 0.0f };       // the status read
    float lastWaitMs { 0.0f };         // the wait, made only when the status said "not finished" (0 otherwise)
    // a frame was found or waited finished by the last waitForLastFrame: milliseconds from its submit to that
    // moment (a measure when the wait was made, an upper bound when it was found done); cleared by the reader
    bool finishFresh { false };
    float finishMs { 0.0f };
    bool finishWasNew { false };       // that frame executed a NEW gpu frame (a held frame's present only composites)

    // Present thread: takes the lock, the swapchain's next image and begins both command buffers; false when
    // there is nothing to draw to now (no surface, no size, the image not ready, a begin refused), with the lock
    // let go again.
    bool beginFrame(const glm::uvec2& wantedPixels);
    VkCommandBuffer commands() const { return _commands; }
    // set-up work met while the frame is recorded (VKLive.h): handed over before the frame's own, same submit
    VkCommandBuffer setupCommands() const { return _setup; }
    // Present thread, after a beginFrame that returned true: the picture (null: black, counted) copied to the
    // window's image, the frame handed to the GPU and the image to the display; lets the lock go. frameNumber is
    // gpu::vk::frameNumber() of the frame just recorded. Returns the microseconds of the WHOLE hand-over (the
    // submit and the present call); the two are also kept apart below.
    // executedNewFrame: this present executed a new gpu frame (false: a held frame, composited again);
    // traceFrame: the frame trace's record of the frame shown (0: none). Both are kept for the frame's GPU time.
    uint32_t endFrame(gpu::vk::VKTexture* picture, uint64_t frameNumber, bool executedNewFrame, uint64_t traceFrame);
    // present thread, before endFrame: this frame's picture is also copied to memory the CPU reads (a snapshot)
    void wantReadback() { _readbackWanted = true; }
    // present thread, after that endFrame: waits for the frame and gives the picture, top row first, at the
    // composite's own size at that frame; null when the picture could not be read
    QImage takeReadback();

    // this frame's three calls that could hold a wait, each clocked (microseconds)
    uint32_t lastAcquireUs { 0 }, lastSubmitUs { 0 }, lastPresentCallUs { 0 };
    // present thread: the last endFrame was answered "device lost" (at the submit or at the present call), so the
    // present that called it reads the loss from here and not from the flag
    bool lastHandOverLost { false };

    // The whole frame's GPU time: one timestamp at the head of the set-up buffer, one at the tail of the frame's
    // own, both inside the ONE submit (no gap for the CPU's feed, no swapchain wait inside), read at the next
    // beginFrame, when that frame's fence has signalled: the read never waits. A trend figure, not an absolute:
    // it rises when the card clocks down at a low rate, and MoltenVK's timestamps read low.
    // NEW FRAMES ONLY: the pair of a present that only composited a held frame again is not read (counted). The
    // OpenGL path's timer sits inside executeFrame, which a held present never calls; a figure that took repeats
    // would read the GPU lighter exactly when frames are held.
    bool frameTimerOn() const { return _frameTimer != VK_NULL_HANDLE; }
    bool frameGpuFresh { false };       // a new reading since the reader last looked
    float lastFrameGpuMs { 0.0f };
    uint64_t frameGpuTraceFrame { 0 };  // the frame trace's record of the frame that reading is of (0: none)

    // plain counts since the start
    uint32_t swapchainsMade { 0 }, swapchainsRefused { 0 };
    uint64_t imagesNotReady { 0 }, blackFrames { 0 }, blackFramesNotWritten { 0 }, framesNotFinishedInTime { 0 };
    uint64_t beginFailures { 0 }, submitFailures { 0 }, presentFailures { 0 };
    uint64_t frameGpuNotReady { 0 }, frameGpuZero { 0 }, frameGpuOfHeldFrames { 0 };
    uint64_t deviceWaits { 0 };             // vkDeviceWaitIdle before a swapchain change (unbounded by Vulkan's own rule)
    float longestDeviceWaitMs { 0.0f };
    uint64_t acquireSemaphoresNotMade { 0 };

private:
    // a call answered "device lost", or a wait for the whole device or a fence's reset failed. In a run: the loss
    // (pictureLost). Inside start(): the start's own outcome, which sets no flag of the run and tells no listener.
    // Either way the caller RETURNS at once and asks the device nothing more.
    void lost(const char* place, VkResult result, const char* cause = CAUSE_DEVICE);
    float waitForLastFrameLocked();
    void windowGoing();
    void windowCame(QWindow* window);
    bool makeSurface(QWindow* window, std::string& error);
    bool ensureSwapchain(const glm::uvec2& wantedPixels);
    void dropSwapchain();
    bool makeAcquireSemaphore();
    // everything a failed start made is destroyed (swapchain, the frame's objects, surface, device, instance), so
    // the launch can go on with OpenGL; the library stays loaded. A failed start has named no device to the
    // backend, so nothing was ever retired to the backend's trash: nothing can outlive the device's destroy.
    void takeDownFailedStart();
    void makeFrameTimer();
    void readFrameTimer();

    std::mutex _mutex;
    vkutil::Context _context;
    bool _started { false };
    bool _inStart { false };   // true while start() runs, its take-down included (main thread, before any other thread)
    bool _startDeviceFailed { false };
    bool _firstFrameSaid { false };
    VkSurfaceKHR _surface { VK_NULL_HANDLE };
    vkutil::Swapchain _swapchain;
    // a view of each window image, made the first time a frame with no picture must show black through a pass
    // (endFrame); they go before their swapchain does
    std::vector<VkImageView> _blackViews;
    void dropBlackViews() {
        for (VkImageView view : _blackViews) {
            if (view != VK_NULL_HANDLE) {
                vkDestroyImageView(_context.device, view, nullptr);
            }
        }
        _blackViews.clear();
    }
    bool _swapchainStale { true };
    glm::uvec2 _wantedAtCreate { 0 };
    int64_t _retryAfterNs { 0 };
    VkCommandBuffer _commands { VK_NULL_HANDLE };
    VkCommandBuffer _setup { VK_NULL_HANDLE };
    VkSemaphore _acquired { VK_NULL_HANDLE };
    // An image was taken with _acquired and its frame was never handed over (a begin or the submit failed): the
    // semaphore may hold a signal nothing will take. It is made anew at the next swapchain change, after the
    // device wait, before it is used for another image.
    bool _acquiredSpent { false };
    std::vector<VkSemaphore> _rendered;   // one per swapchain image
    VkFence _done { VK_NULL_HANDLE };
    bool _frameInFlight { false };
    uint64_t _inFlightFrame { 0 };        // the backend's number of the frame in flight
    bool _inFlightWasNew { false };       // the frame handed over last executed a new gpu frame
    uint64_t _inFlightTraceFrame { 0 };   // and its record in the frame trace
    uint64_t _lastHandedOverFrame { 0 };  // the newest frame ever handed to the GPU (0: none yet)
    int64_t _submittedAtNs { 0 };
    uint32_t _imageIndex { 0 };
    bool _readbackWanted { false };
    bool _readbackTaken { false };
    vkutil::Buffer _readback;
    VkExtent2D _readbackExtent { 0, 0 };
    VkQueryPool _frameTimer { VK_NULL_HANDLE };
    bool _frameTimerWritten { false };
    uint64_t _frameTimerMask { 0 };
    double _frameTimerPeriodNs { 0.0 };
};

bool VulkanView::makeSurface(QWindow* window, std::string& error) {
    if (!window) {
        error = "the view has no window";
        return false;
    }
#if defined(Q_OS_MACOS)
    _surface = vkutil::createMetalSurface(_context.instance, reinterpret_cast<void*>(window->winId()), window->width(),
                                          window->height(), window->devicePixelRatio(), error);
    return _surface != VK_NULL_HANDLE;
#elif defined(Q_OS_WIN)
    // the view's own window handle; the swapchain takes its size from the surface
    _surface = vkutil::createWin32Surface(_context.instance, reinterpret_cast<void*>(window->winId()), error);
    return _surface != VK_NULL_HANDLE;
#else
    error = "the Vulkan view exists on the Mac and on Windows only so far";
    return false;
#endif
}

bool VulkanView::makeAcquireSemaphore() {
    if (_acquired != VK_NULL_HANDLE) {
        vkDestroySemaphore(_context.device, _acquired, nullptr);
        _acquired = VK_NULL_HANDLE;
    }
    VkSemaphoreCreateInfo semaphoreInfo { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    if (vkCreateSemaphore(_context.device, &semaphoreInfo, nullptr, &_acquired) != VK_SUCCESS) {
        // none now: "spent" stays as it was, and the next swapchain change asks again (dropSwapchain, reached every
        // half second through ensureSwapchain while there is none)
        _acquired = VK_NULL_HANDLE;
        return false;
    }
    _acquiredSpent = false;
    return true;
}

void VulkanView::lost(const char* place, VkResult result, const char* cause) {
    if (_inStart) {
        // ITEM 7: the view never started, so this is not a loss of the run: no flag, no listener. Said once, with
        // its own fixed first words; start() fails, destroys nothing more and waits for nothing again.
        if (!_startDeviceFailed) {
            _startDeviceFailed = true;
            qCCritical(displayPlugins).nospace() << FAILED_START_LINE_PREFIX << " " << place << " (result " << (int)result
                << "): what the start made is left as it is, not destroyed and not waited for again. Send this log.";
            fprintf(stderr, "%s %s (result %d): what the start made is left as it is.\n", FAILED_START_LINE_PREFIX, place, (int)result);
            fflush(stderr);
        }
        return;
    }
    pictureLost(gpu::ViewLoss::Kind::GpuLost, place, cause, (int)result);
}

bool VulkanView::start(QWindow* window, gpu::ViewWindowHooks& hooks, std::string& error) {
#if defined(Q_OS_MACOS)
    const auto surfaceExtensions = vkutil::metalSurfaceExtensions();
#elif defined(Q_OS_WIN)
    const auto surfaceExtensions = vkutil::win32SurfaceExtensions();
#else
    const std::vector<const char*> surfaceExtensions;
#endif
    // The order: library and instance; the window's surface (the caller has made the window ready for a view
    // without OpenGL and puts it back when this returns false); device; the frame's objects; a first swapchain. A
    // failure at any of them takes down what was made and returns false with the stage named in the error.
    const char* stage = "instance";
    const auto failed = [&](std::string& why) {
        const int64_t failedAtNs = steadyNs();
        takeDownFailedStart();   // still inside the start: a device wait that fails in it is the start's (lost())
        _inStart = false;
        if (_startDeviceFailed) {
            qCWarning(displayPlugins).nospace() << "Vulkan view: the start failed at " << stage
                << " and its device stopped answering: nothing it made was taken down";
            why = std::string("at ") + stage + ": the device stopped answering";
            return false;
        }
        qCWarning(displayPlugins).nospace() << "Vulkan view: the start failed at " << stage << "; everything it made was taken down in "
            << (double)(steadyNs() - failedAtNs) / 1.0e6 << " ms";
        why = std::string("at ") + stage + ": " + why;
        return false;
    };
    if (_started) {
        error = "at instance: the view was started already";
        return false;
    }
    _inStart = true;
    if (!_context.createInstance("Darkride", surfaceExtensions, error)) {
        if (error.compare(0, 17, "no Vulkan library") == 0) {
            stage = "library";
        }
        return failed(error);
    }
    stage = "surface";
    if (!makeSurface(window, error)) {
        return failed(error);
    }
    stage = "device";
    if (!_context.createDevice(_surface, error)) {
        return failed(error);
    }
    // said as soon as the device exists: a start that fails at the swapchain has made a device, and its log shows
    // this line once before the take-down line
    qCDebug(displayPlugins).nospace() << "Vulkan view: device \"" << _context.properties.deviceName << "\", Vulkan "
        << VK_API_VERSION_MAJOR(_context.properties.apiVersion) << "." << VK_API_VERSION_MINOR(_context.properties.apiVersion)
        << "." << VK_API_VERSION_PATCH(_context.properties.apiVersion) << "; validation layer "
        << (_context.messenger != VK_NULL_HANDLE ? "on" : "off");
    VkCommandBufferAllocateInfo allocInfo { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    allocInfo.commandPool = _context.pool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    VkFenceCreateInfo fenceInfo { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (vkAllocateCommandBuffers(_context.device, &allocInfo, &_commands) != VK_SUCCESS
        || vkAllocateCommandBuffers(_context.device, &allocInfo, &_setup) != VK_SUCCESS
        || !makeAcquireSemaphore()
        || vkCreateFence(_context.device, &fenceInfo, nullptr, &_done) != VK_SUCCESS) {
        error = "the frame's command buffers, semaphore or fence could not be made";
        return failed(error);
    }
    makeFrameTimer();
    // The first swapchain, made here by the SAME function the present thread calls every frame, at the pixel size
    // the same expression gives now. It is the start's proof that this window takes a swapchain: a refusal is a
    // refused start, and the launch goes on with OpenGL. Where the view's size has not changed by its first frame
    // that frame finds this one and makes nothing; where it has (a window laid out again after the start), the
    // first frame makes another, and its line says so. A view with no size now (a start minimized, a window not
    // yet shown) is not a refusal: none is made here and the present thread makes the first one.
    stage = "swapchain";
    const glm::uvec2 startPixels = viewPixels(window->size(), window->devicePixelRatio());
    if (startPixels.x == 0 || startPixels.y == 0) {
        qCDebug(displayPlugins) << "Vulkan view: the view has no size yet: the first swapchain is left to the present thread";
    } else if (!ensureSwapchain(startPixels)) {
        error = "the swapchain was refused";
        return failed(error);
    }
    _inStart = false;
    hooks.windowGoing = [this] { windowGoing(); };
    hooks.windowCame = [this](QWindow* newWindow) { windowCame(newWindow); };
    // THE LAST TWO STEPS, in this order, and the only place either is done. Nothing after them can fail: the gpu
    // library's backend type is set once in a process. Nothing in this library names another device or null
    // afterwards (setStartedDevice(nullptr) has no caller here: the device outlives every backend made on it).
    gpu::vk::VKBackend::setStartedDevice(&_context);
    gpu::Context::init<gpu::vk::VKBackend>();
    _started = true;
    return true;
}

void VulkanView::takeDownFailedStart() {
    dropSwapchain();   // nothing when there is no device, or when the start's device wait failed before
    if (_startDeviceFailed) {
        // ITEM 7: the device did not answer its wait (here, or at the first swapchain). Nothing is destroyed and the
        // wait is not made again (Context::destroy would make it): the swapchain, the frame's objects, the surface,
        // the device and the instance are left as they are and go with the process, which ends this launch
        // (vkdisplay::startDeviceStoppedAnswering; the app's startVulkanView). The device was never named to the
        // backend (setStartedDevice is start()'s last step but one), so nothing made on it is reachable.
        return;
    }
    if (_context.device != VK_NULL_HANDLE) {
        if (_frameTimer != VK_NULL_HANDLE) {
            vkDestroyQueryPool(_context.device, _frameTimer, nullptr);
            _frameTimer = VK_NULL_HANDLE;
        }
        if (_acquired != VK_NULL_HANDLE) {
            vkDestroySemaphore(_context.device, _acquired, nullptr);
            _acquired = VK_NULL_HANDLE;
        }
        if (_done != VK_NULL_HANDLE) {
            vkDestroyFence(_context.device, _done, nullptr);
            _done = VK_NULL_HANDLE;
        }
        // the two command buffers go with the context's pool
        _commands = VK_NULL_HANDLE;
        _setup = VK_NULL_HANDLE;
    }
    if (_surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(_context.instance, _surface, nullptr);
        _surface = VK_NULL_HANDLE;
    }
    _context.destroy();   // waits for the device, then allocator, pool, device, messenger, instance
    _swapchainStale = true;
    _wantedAtCreate = glm::uvec2(0);
    _retryAfterNs = 0;
}

void VulkanView::dropSwapchain() {
    if (_context.device == VK_NULL_HANDLE) {
        return;
    }
    if (_startDeviceFailed || gpu::vk::deviceIsLost()) {
        return;   // a failed device wait is never made again, and a lost device is asked nothing
    }
    // Unbounded by Vulkan's own rule: a GPU that never answers holds this thread here (the main thread at a window
    // change, the present thread at a resize), under the view's mutex. Counted, with the longest, for the end line.
    const int64_t waitStart = steadyNs();
    const VkResult idle = vkDeviceWaitIdle(_context.device);
    ++deviceWaits;
    longestDeviceWaitMs = std::max(longestDeviceWaitMs, (float)(steadyNs() - waitStart) / 1.0e6f);
    if (idle != VK_SUCCESS) {
        // lost, or the device could not answer: either way no frame is known finished and nothing may be destroyed
        lost("the wait before a swapchain change", idle);
        return;   // nothing destroyed, no frame noted finished, the swapchain's flags as they were
    }
    // The whole device has finished everything handed to it: EVERY frame handed over before this wait is finished
    // (gpu::vk::noteFrameFinished, site 2 of 2). A frame that was begun and never handed over ran nothing on the
    // GPU, so it is not counted here; what died in it is destroyed once a later handed-over frame is finished
    // (the queue runs frames in order, so by then nothing on the GPU can still name it).
    if (_lastHandedOverFrame != 0) {
        gpu::vk::noteFrameFinished(_lastHandedOverFrame);
    }
    if (_frameInFlight) {
        const VkResult reset = vkResetFences(_context.device, 1, &_done);
        if (reset != VK_SUCCESS) {
            // a fence left signalled would pass the next frame as finished before it ran: as a failed device wait
            lost("the fence's reset before a swapchain change", reset);
            return;   // the frame stays "in flight"; nothing destroyed
        }
        _frameInFlight = false;
    }
    for (VkSemaphore semaphore : _rendered) {
        if (semaphore != VK_NULL_HANDLE) {
            vkDestroySemaphore(_context.device, semaphore, nullptr);
        }
    }
    _rendered.clear();
    dropBlackViews();
    _swapchain.destroy(_context);
    _swapchainStale = true;
    // AFTER the swapchain whose acquire may have signalled it is gone: the semaphore for the next image is made
    // anew when it may hold a signal nothing will take, and made when there is none (an earlier try failed).
    if ((_acquiredSpent || _acquired == VK_NULL_HANDLE) && !makeAcquireSemaphore()) {
        if (acquireSemaphoresNotMade++ == 0) {
            qCWarning(displayPlugins) << "Vulkan view: the semaphore for the next image could not be made; said once,"
                                         " asked again every half second and counted. Nothing is drawn until it is.";
        }
    }
}

void VulkanView::windowGoing() {
    std::lock_guard<std::mutex> lock(_mutex);
    dropSwapchain();
    if (gpu::vk::deviceIsLost()) {
        return;   // lost before, or in the wait just made: a surface with its swapchain still on it is not destroyed
    }
    if (_surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(_context.instance, _surface, nullptr);
        _surface = VK_NULL_HANDLE;
    }
}

void VulkanView::windowCame(QWindow* window) {
    std::lock_guard<std::mutex> lock(_mutex);
    dropSwapchain();
    if (gpu::vk::deviceIsLost()) {
        return;   // as in windowGoing: nothing destroyed, no surface made
    }
    if (_surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(_context.instance, _surface, nullptr);
        _surface = VK_NULL_HANDLE;
    }
    std::string error;
    if (!makeSurface(window, error)) {
        // The view could never draw again (ensureSwapchain answers false for ever) with nobody told: a loss of
        // the picture, of its own kind (the GPU still answers; the app's words differ). The reason is a driver's
        // or the system's text: to the log here, never into the loss's details.
        qCWarning(displayPlugins) << "Vulkan view: the view's new window has no surface:" << error.c_str();
        pictureLost(gpu::ViewLoss::Kind::PictureLost, "the view's new window", "no surface could be made on it", 0);
    }
    _retryAfterNs = 0;
}

bool VulkanView::ensureSwapchain(const glm::uvec2& wantedPixels) {
    // (no semaphore for the next image is NOT an answer here: dropSwapchain below makes it again, every half second)
    if (_surface == VK_NULL_HANDLE || wantedPixels.x == 0 || wantedPixels.y == 0) {
        return false;
    }
    if (_swapchain.swapchain != VK_NULL_HANDLE && !_swapchainStale && wantedPixels == _wantedAtCreate) {
        return true;
    }
    const int64_t now = steadyNs();
    if (now < _retryAfterNs) {
        return _swapchain.swapchain != VK_NULL_HANDLE && !_acquiredSpent;   // keep drawing to the one there is, when there is one
    }
    dropSwapchain();
    if (_startDeviceFailed || gpu::vk::deviceIsLost()) {
        return false;   // the wait inside dropSwapchain failed (or the device was lost before): no swapchain is made
    }
    if (_acquired == VK_NULL_HANDLE) {
        _retryAfterNs = now + 500 * 1000000LL;
        return false;
    }
    std::string error;
    // FIXED at this step, on both platforms: not synced to the display (the pacer paces the presents, the
    // contract's item 6, as the OpenGL swap does not wait), 2 images. The Vsync setting does nothing on this path.
    _swapchain.preferSrgb = true;
    _swapchain.wantedImages = 2;
#if defined(Q_OS_WIN)
    // Windows: whole pictures first (MAILBOX, with the third image it wants); IMMEDIATE, which can tear, only
    // where MAILBOX is not offered; FIFO last. The line below names the mode got and the image count.
    _swapchain.unsyncedOrder = vkutil::UnsyncedOrder::MailboxFirst;
    _swapchain.wantedImagesWithMailbox = 3;
#endif
    if (!_swapchain.create(_context, _surface, { wantedPixels.x, wantedPixels.y }, true, error)) {
        if (swapchainsRefused++ == 0) {
            qCWarning(displayPlugins) << "Vulkan view: no swapchain (said once; asked again every half second and counted):" << error.c_str();
        }
        _retryAfterNs = now + 500 * 1000000LL;
        return false;
    }
    VkSemaphoreCreateInfo semaphoreInfo { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    _rendered.assign(_swapchain.images.size(), VK_NULL_HANDLE);
    for (VkSemaphore& semaphore : _rendered) {
        if (vkCreateSemaphore(_context.device, &semaphoreInfo, nullptr, &semaphore) != VK_SUCCESS) {
            // nothing was handed to the GPU on this swapchain: it and the semaphores made so far go at once
            for (VkSemaphore made : _rendered) {
                if (made != VK_NULL_HANDLE) {
                    vkDestroySemaphore(_context.device, made, nullptr);
                }
            }
            _rendered.clear();
            dropBlackViews();
            _swapchain.destroy(_context);
            _swapchainStale = true;
            if (swapchainsRefused++ == 0) {
                qCWarning(displayPlugins) << "Vulkan view: no swapchain (said once; asked again every half second and counted): a semaphore could not be made";
            }
            _retryAfterNs = now + 500 * 1000000LL;
            return false;
        }
    }
    _swapchainStale = false;
    _wantedAtCreate = wantedPixels;
    // a size the surface does not follow at once is not asked for again on every frame
    _retryAfterNs = now + 250 * 1000000LL;
    ++swapchainsMade;
    const bool mailboxMayWait = _swapchain.presentMode == VK_PRESENT_MODE_MAILBOX_KHR && _swapchain.images.size() < 3;
    qCDebug(displayPlugins).nospace() << "Vulkan view: swapchain " << swapchainsMade << ": " << _swapchain.extent.width << " x "
        << _swapchain.extent.height << " (wanted " << wantedPixels.x << " x " << wantedPixels.y << "), format "
        << (int)_swapchain.format << ", " << _swapchain.images.size() << " images, present mode "
        << presentModeWords(_swapchain.presentMode)
        << (mailboxMayWait ? "; with fewer than 3 images the next image may be waited for, as under FIFO" : "")
        << "; made by the " << (_inStart ? "start" : "present thread") << " in "
        << (double)(steadyNs() - now) / 1.0e6 << " ms, the device wait before it included";
    return true;
}

void VulkanView::makeFrameTimer() {
    uint32_t families = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(_context.physical, &families, nullptr);
    std::vector<VkQueueFamilyProperties> properties(families);
    vkGetPhysicalDeviceQueueFamilyProperties(_context.physical, &families, properties.data());
    const uint32_t bits = _context.family < families ? properties[_context.family].timestampValidBits : 0;
    VkQueryPoolCreateInfo info { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = 2;
    if (bits == 0 || vkCreateQueryPool(_context.device, &info, nullptr, &_frameTimer) != VK_SUCCESS) {
        _frameTimer = VK_NULL_HANDLE;
        // (this branch has run on no device so far: the Mac and both of the laptop's cards have timestamps)
        qCWarning(displayPlugins) << "Vulkan view: no GPU timer on this device (no timestamps on the queue, or no query pool):"
            " the governor's GPU test is off except for 30 s after a frame was really waited for";
        return;
    }
    _frameTimerMask = bits >= 64 ? ~0ULL : ((1ULL << bits) - 1);
    _frameTimerPeriodNs = (double)_context.properties.limits.timestampPeriod;
    qCDebug(displayPlugins).nospace() << "Vulkan view: frame GPU time measured (timestamp bits " << bits << ", "
        << _frameTimerPeriodNs << " ns a tick): the refresh governor is handed its average over 8 frames";
}

// the pair written in the frame handed over last; that frame is done (its fence signalled), so nothing is waited for
void VulkanView::readFrameTimer() {
    if (!_frameTimerWritten) {
        return;
    }
    _frameTimerWritten = false;
    if (!_inFlightWasNew) {
        ++frameGpuOfHeldFrames;   // a held frame composited again: not the frame's GPU time, not read
        return;
    }
    uint64_t results[4] {};   // a value and its availability, twice
    const VkResult got = vkGetQueryPoolResults(_context.device, _frameTimer, 0, 2, sizeof(results), results, 2 * sizeof(uint64_t),
                                               VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if (got != VK_SUCCESS || results[1] == 0 || results[3] == 0) {
        ++frameGpuNotReady;
        return;
    }
    const uint64_t ticks = (results[2] - results[0]) & _frameTimerMask;
    if (ticks == 0) {
        ++frameGpuZero;
    }
    lastFrameGpuMs = (float)((double)ticks * _frameTimerPeriodNs / 1.0e6);
    frameGpuTraceFrame = _inFlightTraceFrame;
    frameGpuFresh = true;
}

float VulkanView::waitForLastFrame() {
    std::lock_guard<std::mutex> lock(_mutex);
    return waitForLastFrameLocked();
}

float VulkanView::waitForLastFrameLocked() {
    lastStatusMs = 0.0f;
    lastWaitMs = 0.0f;
    if (gpu::vk::deviceIsLost()) {
        // nothing is asked of a lost device: no status, no wait. Whatever frame was in flight stays so and is
        // never noted finished; "found done" only says that no wait was made.
        lastWaitFoundDone = true;
        return 0.0f;
    }
    if (!_frameInFlight) {
        lastWaitFoundDone = true;
        return 0.0f;
    }
    // The clock starts BEFORE the first call into the driver, the two calls are timed apart, and the wait is made
    // only when the status says the frame is not finished.
    const int64_t start = steadyNs();
    const VkResult status = vkGetFenceStatus(_context.device, _done);
    if (status == VK_ERROR_DEVICE_LOST) {
        lost("the last frame's status", status);
        return lastStatusMs;   // the frame stays in flight and is NOT noted finished
    }
    lastWaitFoundDone = status == VK_SUCCESS;
    const int64_t afterStatus = steadyNs();
    lastStatusMs = (float)(afterStatus - start) / 1.0e6f;
    if (!lastWaitFoundDone) {
        const uint64_t TWO_SECONDS_NS = 2000000000ULL;
        const VkResult waited = vkWaitForFences(_context.device, 1, &_done, VK_TRUE, TWO_SECONDS_NS);
        lastWaitMs = (float)(steadyNs() - afterStatus) / 1.0e6f;
        if (waited == VK_ERROR_DEVICE_LOST) {
            lost("the wait for the last frame", waited);
            return lastStatusMs + lastWaitMs;   // as above
        }
        if (waited != VK_SUCCESS) {
            // not finished (or the wait failed): the frame stays in flight, is NOT noted finished, and is asked
            // for again at the next present
            if (framesNotFinishedInTime++ == 0) {
                qCWarning(displayPlugins) << "Vulkan view: the last frame was not finished after 2 s (wait =" << (int)waited
                                          << "); said once, asked again at every present and counted";
            }
            return lastStatusMs + lastWaitMs;
        }
    }
    // SITE 1 OF 2: this frame's own fence came back with success
    gpu::vk::noteFrameFinished(_inFlightFrame);
    finishMs = (float)(steadyNs() - _submittedAtNs) / 1.0e6f;
    finishWasNew = _inFlightWasNew;
    finishFresh = true;
    const VkResult reset = vkResetFences(_context.device, 1, &_done);
    if (reset != VK_SUCCESS) {
        lost("the last frame's fence's reset", reset);   // as in dropSwapchain
        return lastStatusMs + lastWaitMs;   // BEFORE the flag below: a fence left signalled never passes a later frame
    }
    _frameInFlight = false;
    return lastStatusMs + lastWaitMs;
}

bool VulkanView::beginFrame(const glm::uvec2& wantedPixels) {
    _mutex.lock();
    lastAcquireUs = 0;   // this present's, or none asked
    if (gpu::vk::deviceIsLost()) {
        // seen lost by the MAIN thread (a window change's wait) since this present's first test: under the lock the
        // flag cannot change again before this frame's end, so no image is asked for and nothing is recorded
        _mutex.unlock();
        return false;
    }
    // once: the size the present thread's first frame asks for beside the swapchain it finds, BEFORE
    // ensureSwapchain looks: equal = the start's swapchain is the one the first frame draws to
    if (!_firstFrameSaid && wantedPixels.x != 0 && wantedPixels.y != 0) {
        _firstFrameSaid = true;
        qCDebug(displayPlugins).nospace() << "Vulkan view: the first frame asks " << wantedPixels.x << " x " << wantedPixels.y
            << "; it finds swapchain " << swapchainsMade << " wanted " << _wantedAtCreate.x << " x " << _wantedAtCreate.y
            << (_swapchain.swapchain != VK_NULL_HANDLE && !_swapchainStale && wantedPixels == _wantedAtCreate
                ? " (the same size: none is made)" : " (not the same: one is made now)");
    }
    if (_frameInFlight || !ensureSwapchain(wantedPixels)) {
        _mutex.unlock();
        return false;
    }
    const uint64_t ACQUIRE_WAIT_NS = 100 * 1000000ULL;
    const int64_t acquireStart = steadyNs();
    const VkResult got = vkAcquireNextImageKHR(_context.device, _swapchain.swapchain, ACQUIRE_WAIT_NS, _acquired, VK_NULL_HANDLE, &_imageIndex);
    lastAcquireUs = (uint32_t)((steadyNs() - acquireStart) / 1000);
    if (got == VK_ERROR_DEVICE_LOST) {
        lost("the swapchain's next image", got);
        _mutex.unlock();   // locked by hand above: the main thread's window change must never find it held
        return false;
    }
    if (got == VK_ERROR_OUT_OF_DATE_KHR) {
        _swapchainStale = true;
        _retryAfterNs = 0;
        _mutex.unlock();
        return false;
    }
    if (got != VK_SUCCESS && got != VK_SUBOPTIMAL_KHR) {
        ++imagesNotReady;   // not ready in time, or refused: this present shows nothing new (counted; no line)
        _mutex.unlock();
        return false;
    }
    if (got == VK_SUBOPTIMAL_KHR) {
        _swapchainStale = true;   // this frame is still shown; the next makes the swapchain again
        _retryAfterNs = 0;
    }
    VkCommandBufferBeginInfo begin { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(_commands, &begin) != VK_SUCCESS || vkBeginCommandBuffer(_setup, &begin) != VK_SUCCESS) {
        // An image was taken and its frame cannot be recorded. The image is not given back: the swapchain is made
        // again (the device waited for first), and the semaphore the image was taken with is made anew there.
        // Both command buffers are begun afresh by the next frame (the pool lets a buffer be begun again).
        if (beginFailures++ == 0) {
            qCWarning(displayPlugins) << "Vulkan view: a frame's command buffers could not be begun; said once and counted";
        }
        _acquiredSpent = true;
        _swapchainStale = true;
        _retryAfterNs = 0;
        _mutex.unlock();
        return false;
    }
    if (_frameTimer != VK_NULL_HANDLE) {
        readFrameTimer();   // the last frame's pair, before this frame resets it
        vkCmdResetQueryPool(_setup, _frameTimer, 0, 2);
        vkCmdWriteTimestamp(_setup, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, _frameTimer, 0);
    }
    return true;
}

uint32_t VulkanView::endFrame(gpu::vk::VKTexture* picture, uint64_t frameNumber, bool executedNewFrame, uint64_t traceFrame) {
    const VkImage windowImage = _swapchain.images[_imageIndex];
    vkutil::changeLayout(_commands, windowImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    _readbackTaken = false;
    lastHandOverLost = false;
    if (picture && picture->samples == VK_SAMPLE_COUNT_1_BIT && picture->layout != VK_IMAGE_LAYOUT_UNDEFINED && picture->written.written(0)) {
        // the composite to the window, turned over (rows are kept as OpenGL keeps them). The composite is sRGB and
        // an sRGB window format is taken where the surface offers one, so the texels arrive as they are stored.
        picture->toLayout(_commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit blit {};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.srcOffsets[0] = { 0, (int32_t)picture->extent.height, 0 };
        blit.srcOffsets[1] = { (int32_t)picture->extent.width, 0, 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.dstOffsets[1] = { (int32_t)_swapchain.extent.width, (int32_t)_swapchain.extent.height, 1 };
        vkCmdBlitImage(_commands, picture->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, windowImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &blit, VK_FILTER_LINEAR);
        if (_readbackWanted && (picture->format == VK_FORMAT_R8G8B8A8_SRGB || picture->format == VK_FORMAT_R8G8B8A8_UNORM)) {
            // a snapshot: the composite's texels as they are stored, into memory the CPU reads once the frame is done
            const VkDeviceSize bytes = (VkDeviceSize)picture->extent.width * picture->extent.height * 4;
            if (_readback.size < bytes) {
                vkutil::destroyBuffer(_context, _readback);   // not in flight: a read-back's frame is waited for when taken
                vkutil::createBuffer(_context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vkutil::BufferAccess::CPU_READS, _readback);
            }
            if (_readback.mapped && _readback.size >= bytes) {
                VkBufferImageCopy copy {};
                copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                copy.imageExtent = { picture->extent.width, picture->extent.height, 1 };
                vkCmdCopyImageToBuffer(_commands, picture->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, _readback.buffer, 1, &copy);
                _readbackExtent = picture->extent;
                _readbackTaken = true;
            }
        }
    } else {
        // No picture to show (no composite yet): black, never a raw colour. Counted; one line at the first.
        if (blackFrames++ == 0) {
            qCWarning(displayPlugins) << "Vulkan view: a frame had no picture to show and was shown black; said once and counted";
        }
        // By a pass's clear on load over the whole image, never a clear command (VKWritten.h's rule): the image goes to
        // the attachment layout for the pass and back, so the lines after this branch are the same for both.
        if (_blackViews.size() != _swapchain.images.size()) {
            dropBlackViews();
            _blackViews.assign(_swapchain.images.size(), VK_NULL_HANDLE);
        }
        VkImageView& view = _blackViews[_imageIndex];
        if (view == VK_NULL_HANDLE) {
            VkImageViewCreateInfo viewInfo { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            viewInfo.image = windowImage;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = _swapchain.format;
            viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            if (vkCreateImageView(_context.device, &viewInfo, nullptr, &view) != VK_SUCCESS) {
                view = VK_NULL_HANDLE;
            }
        }
        if (view != VK_NULL_HANDLE) {
            vkutil::changeLayout(_commands, windowImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo attachment { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
            attachment.imageView = view;
            attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.clearValue.color = { { 0.0f, 0.0f, 0.0f, 1.0f } };
            VkRenderingInfo pass { VK_STRUCTURE_TYPE_RENDERING_INFO };
            pass.renderArea = { { 0, 0 }, _swapchain.extent };
            pass.layerCount = 1;
            pass.colorAttachmentCount = 1;
            pass.pColorAttachments = &attachment;
            _context.beginRendering(_commands, &pass);
            _context.endRendering(_commands);
            vkutil::changeLayout(_commands, windowImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        } else {
            // never expected: no view of the window's image could be made, so this frame's image was not written
            ++blackFramesNotWritten;
        }
    }
    vkutil::changeLayout(_commands, windowImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    if (_frameTimer != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp(_commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, _frameTimer, 1);
    }
    const bool ended = vkEndCommandBuffer(_commands) == VK_SUCCESS;
    const bool setupEnded = vkEndCommandBuffer(_setup) == VK_SUCCESS;
    const VkCommandBuffer inOrder[2] { _setup, _commands };
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo submit { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &_acquired;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 2;
    submit.pCommandBuffers = inOrder;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &_rendered[_imageIndex];
    const int64_t submitStart = steadyNs();
    const VkResult submitted = (ended && setupEnded) ? vkQueueSubmit(_context.queue, 1, &submit, _done) : VK_ERROR_UNKNOWN;
    const int64_t afterSubmit = steadyNs();
    lastSubmitUs = (uint32_t)((afterSubmit - submitStart) / 1000);
    lastPresentCallUs = 0;
    if (submitted != VK_SUCCESS) {
        // THE FAILED-SUBMIT RULE (security's MUST, 11-22): a frame that was not handed over ends the Vulkan run the
        // way a lost device does, whatever the result (a lost device, no memory, a recording that did not end). Its
        // recording already marked layers written, gave images their first contents and moved layouts in this
        // process's own records, and NONE of those commands ran: a later frame would read images that were never
        // written. So nothing is tried again and no swapchain is made again: the loss is said by lost() (one line,
        // one call to the app, which unticks the setting and closes with its dialog), nothing more is asked of the
        // GPU, the lock is let go. Counted too when the device still answers ("frames not handed over").
        if (submitted != VK_ERROR_DEVICE_LOST) {
            ++submitFailures;
        }
        lost("the frame's hand-over to the GPU", submitted, submitted == VK_ERROR_DEVICE_LOST ? CAUSE_DEVICE : CAUSE_REFUSED);
        lastHandOverLost = true;
        _readbackTaken = false;
        _readbackWanted = false;
        _mutex.unlock();
        return lastSubmitUs;
    }
    {
        _frameInFlight = true;
        _inFlightFrame = frameNumber;
        _lastHandedOverFrame = frameNumber;
        _inFlightWasNew = executedNewFrame;
        _inFlightTraceFrame = traceFrame;
        _submittedAtNs = afterSubmit;
        _frameTimerWritten = _frameTimer != VK_NULL_HANDLE;
        VkPresentInfoKHR present { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &_rendered[_imageIndex];
        present.swapchainCount = 1;
        present.pSwapchains = &_swapchain.swapchain;
        present.pImageIndices = &_imageIndex;
        const VkResult presented = vkQueuePresentKHR(_context.queue, &present);
        lastPresentCallUs = (uint32_t)((steadyNs() - afterSubmit) / 1000);
        if (presented == VK_ERROR_DEVICE_LOST) {
            // the frame WAS handed to the GPU (in flight, above): said by lost(); neither the stale branch nor the
            // "hand-over to the display failed" count below is for a lost device
            lost("the picture's hand-over to the display", presented);
            lastHandOverLost = true;
        } else if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
            _swapchainStale = true;
            _retryAfterNs = 0;
        } else if (presented != VK_SUCCESS) {
            if (presentFailures++ == 0) {
                qCWarning(displayPlugins) << "Vulkan view: the picture's hand-over to the display failed (present ="
                                          << (int)presented << "); said once and counted; the swapchain is made again";
            }
            _swapchainStale = true;
            _retryAfterNs = 0;
        }
    }
    _readbackWanted = false;
    _mutex.unlock();
    return lastSubmitUs + lastPresentCallUs;
}

QImage VulkanView::takeReadback() {
    std::lock_guard<std::mutex> lock(_mutex);   // as waitForLastFrame: the flag and the fence are the main thread's too
    if (!_readbackTaken || gpu::vk::deviceIsLost()) {
        return QImage();   // nothing copied, or the device was lost with the copy on it: no picture, no wait
    }
    _readbackTaken = false;
    waitForLastFrameLocked();
    if (_frameInFlight || !_readback.mapped || _readbackExtent.width == 0 || _readbackExtent.height == 0) {
        return QImage();
    }
    // rows are kept as OpenGL keeps them (the first is the bottom one): turned over for a picture; the copy made
    // by the conversion owns its bytes, so the buffer can be written again by a later snapshot
    QImage stored(reinterpret_cast<const uchar*>(_readback.mapped), (int)_readbackExtent.width, (int)_readbackExtent.height,
                  (int)_readbackExtent.width * 4, QImage::Format_RGBA8888);
    return stored.flipped(Qt::Vertical).convertToFormat(QImage::Format_ARGB32);
}

// A fixed set of samples for the diagnostics' 10 s lines: no allocation after it is made; what does not fit is
// counted and left out. Sorted in place when a line is written (a diagnostics leg only).
struct SampleSet {
    static const size_t SIZE = 4096;   // 10 s at 240 presents a second, and room
    float values[SIZE];
    size_t count { 0 };
    uint64_t leftOut { 0 };
    void add(float value) {
        if (count < SIZE) {
            values[count++] = value;
        } else {
            ++leftOut;
        }
    }
    float percentile(float p) {
        if (count == 0) {
            return 0.0f;
        }
        std::sort(values, values + count);
        return values[std::min(count - 1, (size_t)(p * (float)count))];
    }
    float max() const { return count == 0 ? 0.0f : *std::max_element(values, values + count); }
    void clear() { count = 0; leftOut = 0; }
};

}   // namespace

bool vkdisplay::startView(QWindow* viewWindow, gpu::ViewWindowHooks& hooks, std::string& error) {
    return VulkanView::instance().start(viewWindow, hooks, error);
}

bool vkdisplay::startDeviceStoppedAnswering() {
    return VulkanView::instance().startDeviceFailed();
}

void vkdisplay::noteWorldPresented(bool presented) {
    worldPresented.store(presented, std::memory_order_relaxed);
}

gpu::PresentProgress vkdisplay::presentProgress() {
    gpu::PresentProgress progress;
    progress.presentsDone = presentsDone.load(std::memory_order_relaxed);
    progress.loopIdle = loopIdle.load(std::memory_order_relaxed);
    return progress;
}

// What the diagnostics' reader keeps (TIVOLI_VULKAN_DIAG). Present thread only.
struct VulkanDisplayPlugin::Diag {
    SampleSet waitMs, recordMs, acquireMs, submitMs, presentCallMs, frameGpuMs;
    uint64_t presents { 0 }, newFrames { 0 }, notDrawn { 0 };
    uint64_t waitsFoundDone { 0 }, waitsMade { 0 };
    int64_t lineAtNs { 0 };
    int64_t firstPresentNs { 0 };
    int secondsSaid { 0 };
    uint64_t unhandledSaid[gpu::Batch::NUM_COMMANDS] {};
    size_t noImageNamesSaid { 0 };
    gpu::vk::VKTexture::StoredStats storedBefore;
};

// The present thread: the OpenGL plugin's loop without a context. The global lock a change of the view takes
// (gl::ViewChangeGuard) is honoured the same way, so nothing is drawn to the view while the main thread moves or
// resizes it. Test.holdPresents and Test.setPresentLoad are not honoured on this path (said once at activate).
class VulkanPresentThread : public QThread {
public:
    static VulkanPresentThread& instance() {
        static VulkanPresentThread* thread = new VulkanPresentThread();
        return *thread;
    }

    RefreshRateController* pacer() const { return _pacer.get(); }

    // main thread: does not return until the present thread has taken the plugin (or let the last one go)
    void setPlugin(VulkanDisplayPlugin* plugin) {
        std::unique_lock<std::mutex> lock(_mutex);
        if (!isRunning()) {
            return;
        }
        _pending = plugin;
        _hasPending = true;
        _condition.wait(lock, [this] { return !_hasPending; });
    }

    void shutdown() {
        if (isRunning()) {
            setPlugin(nullptr);
            _quit = true;
            wait();
        }
    }

protected:
    static const unsigned long LOST_ROUND_MS = 25;

    void run() override {
        setPriority(QThread::HighPriority);
        VulkanDisplayPlugin* current = nullptr;
        while (!_quit) {
#if defined(Q_OS_MACOS)
            gl::AutoreleasePool autoreleasePool;   // Metal's drawables are autoreleased; this thread has no event loop
#endif
            {
                std::unique_lock<std::mutex> lock(_mutex);
                if (_hasPending) {
                    if (_pending != current) {
                        if (current) {
                            current->uncustomize();
                        }
                        current = _pending;
                        if (current) {
                            current->customize();
                        }
                    }
                    _hasPending = false;
                    _condition.notify_all();
                }
            }
            if (!current) {
                loopIdle.store(true, std::memory_order_relaxed);
                QThread::msleep(1);
                continue;
            }
            if (gl::isPresentationPaused()) {
                QThread::msleep(2);
                continue;
            }
            gl::globalLock();
            if (gl::isPresentationPaused()) {
                gl::globalRelease(false);
                QThread::msleep(2);
                continue;
            }
            loopIdle.store(false, std::memory_order_relaxed);
            const bool paced = current->present(_pacer.get());
            presentsDone.fetch_add(1, std::memory_order_relaxed);   // a round after a loss counts too: the loop is alive
            gl::globalRelease(false);
            {
                // the lock is not fair: a waiter gets a moment to take it (the OpenGL loop's hand-off)
                const int HANDOFF_WAIT_US = 100;
                const int HANDOFF_TRIES = 30;
                for (int i = 0; i < HANDOFF_TRIES && gl::globalLockWanted(); ++i) {
                    QThread::usleep(HANDOFF_WAIT_US);
                }
            }
            // the frame's one pacing wait, every lock let go (the contract's item 5). The Vsync setting is not
            // read on this path: the third argument is false on both platforms at this step.
            if (paced) {
                _pacer->sleepThreadIfNeeded(this, false, false);
            } else {
                // AFTER A LOSS (present() said so): the pacer is not called again in this run (its sleep counts a
                // present for the governor's cadence). A fixed sleep of this loop's own: about 40 rounds a second,
                // never a spin. Each round's presented() signal is what posts the game loop's next update, so the
                // simulation and the render thread run at this rate until the app closes.
                QThread::msleep(LOST_ROUND_MS);
            }
        }
        loopIdle.store(true, std::memory_order_relaxed);
        // THE LAST ACT of this thread, and the backend's emptyTrash's ONE call: the frame handed over last is
        // waited for (bounded); only if it is then known finished is the trash emptied, up to the last finished
        // frame. After a wait that timed out the GPU is asked nothing more (a lost device has ended the process
        // already): what is left goes with the device at the process's end.
        auto& view = VulkanView::instance();
        if (view.started() && !gpu::vk::deviceIsLost()) {
            view.waitForLastFrame();
            if (!view.frameInFlight()) {
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
                // the panels' ONE end call (master plan entry 61, M7 and M8), BEFORE the trash is emptied: the holds
                // whose frames are finished go back to their sources (tried, never waited for), and the surfaces
                // taken in are retired through the trash, which the next line empties. The context is the device
                // the backend was made on (start(): setStartedDevice(&_context)).
                // (security, 11-24) A panel texture that ends on another thread AFTER this touches no Vulkan object:
                // that reading holds only while the emptying below is the one emptying, no caller names a null
                // device to the backend, and the device is not destroyed at a normal quit. A change to any of the
                // three goes back to security first.
                gpu::vk::VKTexture::endPanels(view.context());
#endif
                gpu::vk::emptyTrash(gpu::vk::lastFinishedFrame());
            }
        }
    }

private:
    VulkanPresentThread() {
        setObjectName("Present (Vulkan)");
        _pacer = PresentPacing::controller();
        PresentPacing::attach();
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, [this] { shutdown(); });
    }

    std::mutex _mutex;
    std::condition_variable _condition;
    VulkanDisplayPlugin* _pending { nullptr };
    bool _hasPending { false };
    std::atomic<bool> _quit { false };
    std::shared_ptr<RefreshRateController> _pacer;
};

const QString VulkanDisplayPlugin::NAME("Desktop");

VulkanDisplayPlugin::VulkanDisplayPlugin() = default;

VulkanDisplayPlugin::~VulkanDisplayPlugin() = default;

bool VulkanDisplayPlugin::activate() {
    if (!_container || !VulkanView::instance().started()) {
        return false;
    }
    if (_cursorsData.empty()) {
        auto& cursorManager = Cursor::Manager::instance();
        for (const auto iconId : cursorManager.registeredIcons()) {
            auto& cursorData = _cursorsData[iconId];
            QImage image = QImage(cursorManager.getIconImage(iconId)).flipped(Qt::Vertical).convertToFormat(QImage::Format_RGBA8888);
            cursorData.image = image;
            cursorData.size = toGlm(image.size());
        }
    }
    // THE ONE ENVIRONMENT READ: the diagnostics' reader. Set = a diagnostics leg (its 10 s lines cost a sort and
    // strings on the present thread: such a leg is not read for time). Counters and lines only.
    if (!_diag && qEnvironmentVariableIsSet("TIVOLI_VULKAN_DIAG") && qgetenv("TIVOLI_VULKAN_DIAG") != "0") {
        _diag = std::make_unique<Diag>();
        gpu::vk::VKTexture::setStoredNames(true);
        qCDebug(displayPlugins) << "Vulkan view: TIVOLI_VULKAN_DIAG is set: this is a diagnostics leg (10 s lines; not read for time)";
    }
    auto& thread = VulkanPresentThread::instance();
    if (!thread.isRunning()) {
        thread.start();
    }
    if (!RENDER_THREAD) {
        RENDER_THREAD = &thread;
    }
    followDisplay();
    if (!_linkTimer) {
        // every 2 s on the main thread: the link follows the window to another display, stops while the window
        // cannot be seen and starts again when it went quiet (the OpenGL plugin's watch, in one piece)
        _linkTimer = new QTimer(this);
        _linkTimer->setInterval(2000);
        _linkTimer->setTimerType(Qt::VeryCoarseTimer);
        connect(_linkTimer, &QTimer::timeout, this, [this] { followDisplay(); });
    }
    _linkTimer->start();
    thread.setPlugin(this);   // waits for the present thread's customize()
    _pacing = true;
    // ONE line, its 2D-layer sentence by platform (the same test as getHUDOperator's: gpu/Texture.h). Text only.
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    qCDebug(displayPlugins) << "Vulkan view: active: the 3D view is drawn by the Vulkan backend. The 2D layer (the"
        " overlays) is drawn too, from the panels' shared pictures. The Vsync setting does nothing here (the presents"
        " are paced, never synced by the swap). Test.holdPresents and Test.setPresentLoad do nothing here";
#else
    qCDebug(displayPlugins) << "Vulkan view: active: the 3D view is drawn by the Vulkan backend. Not drawn at this step: the 2D"
        " layer (panels and menus). The Vsync setting does nothing here (the presents are paced, never synced by the"
        " swap). Test.holdPresents and Test.setPresentLoad do nothing here";
#endif
    return Parent::activate();
}

void VulkanDisplayPlugin::deactivate() {
    _pacing = false;
    if (_linkTimer) {
        _linkTimer->stop();
    }
    DisplayLink::instance().stop();
    VulkanPresentThread::instance().setPlugin(nullptr);   // waits for the present thread's uncustomize()
    Parent::deactivate();
}

void VulkanDisplayPlugin::followDisplay() {
    auto widget = _container ? _container->getPrimaryWidget() : nullptr;
    QWindow* window = (widget && widget->window()) ? widget->window()->windowHandle() : nullptr;
    if (!window) {
        return;
    }
    auto& link = DisplayLink::instance();
    const QWindow::Visibility visibility = window->visibility();
    if (visibility == QWindow::Minimized || visibility == QWindow::Hidden) {
        link.stop();
        return;
    }
    const QRect frame = window->frameGeometry();
    QPoint centre = frame.isValid() && !frame.isEmpty() ? frame.center()
        : (window->screen() ? window->screen()->geometry().center() : QPoint(0, 0));
    uint32_t wanted = DisplayLink::displayAt(centre.x(), centre.y());
    if (!wanted && window->screen()) {
        const QPoint screenCentre = window->screen()->geometry().center();
        wanted = DisplayLink::displayAt(screenCentre.x(), screenCentre.y());
    }
    if (!link.isRunning() || link.isQuiet(steadyNs()) || (wanted && wanted != link.displayId())) {
        link.stop();
        link.start(wanted);
    }
}

void VulkanDisplayPlugin::setPresentTracing(bool on) {
    std::lock_guard<std::mutex> lock(_presentTraceMutex);
    _presentTrace.clear();
    _presentTracing = on;
}

std::vector<DisplayPlugin::PresentSample> VulkanDisplayPlugin::takePresentTrace() {
    std::lock_guard<std::mutex> lock(_presentTraceMutex);
    std::vector<PresentSample> samples;
    samples.swap(_presentTrace);
    return samples;
}

float VulkanDisplayPlugin::getPresentPeriod() const {
    return _pacing ? VulkanPresentThread::instance().pacer()->getPacedPeriodSeconds() : 0.0f;
}

bool VulkanDisplayPlugin::eventFilter(QObject* receiver, QEvent* event) {
    // the OpenGL display plugin's sixteen (OpenGLDisplayPlugin::eventFilter)
    switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:
        case QEvent::Wheel:
        case QEvent::TouchBegin:
        case QEvent::TouchEnd:
        case QEvent::TouchUpdate:
        case QEvent::FocusIn:
        case QEvent::FocusOut:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        case QEvent::ShortcutOverride:
        case QEvent::DragEnter:
        case QEvent::Drop:
        case QEvent::Resize:
            if (QCoreApplication::sendEvent(QCoreApplication::instance(), event)) {
                return true;
            }
            break;
        default:
            break;
    }
    return false;
}

void VulkanDisplayPlugin::submitFrame(const gpu::FramePointer& newFrame) {
    newFrame->submitTime = usecTimestampNow();
    Lock lock(_presentMutex);
    _newFrameQueue.push(newFrame);
}

glm::uvec2 VulkanDisplayPlugin::getSurfacePixels() const {
    glm::uvec2 result(0);
    if (auto widget = _container->getPrimaryWidget()) {
        result = viewPixels(widget->geometry().size(), widget->devicePixelRatioF());
    }
    return result;
}

glm::uvec2 VulkanDisplayPlugin::getSurfaceSize() const {
    glm::uvec2 result(0);
    if (auto widget = _container->getPrimaryWidget()) {
        result = toGlm(widget->geometry().size());
    }
    return result;
}

std::function<void(gpu::Batch&, const gpu::TexturePointer&)> VulkanDisplayPlugin::getHUDOperator() {
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    // THE MAC WITH QT 6 (master plan entry 61, M8): OpenGLDisplayPlugin::getHUDOperator's draw. The render thread
    // asks once a frame and records the four commands into the frame's own batch; the texture is the overlay's own
    // framebuffer colour (the panels' pictures were read one step earlier, where the overlay drew them). The
    // pipeline's pointer is copied under its own mutex, which holds nothing else: no wait behind the present
    // thread's work. After the plugin let go (uncustomize) the copy is null and nothing is recorded.
    gpu::PipelinePointer hudPipeline;
    {
        std::lock_guard<std::mutex> lock(_hudPipelineMutex);
        hudPipeline = _hudPipeline;
    }
    const glm::uvec2 size = getRecommendedRenderSize();
    return [hudPipeline, size](gpu::Batch& batch, const gpu::TexturePointer& hudTexture) {
        if (hudPipeline && hudTexture) {
            batch.setPipeline(hudPipeline);
            batch.setResourceTexture(0, hudTexture);
            batch.setViewportTransform(glm::ivec4(glm::uvec2(0), size));
            batch.draw(gpu::TRIANGLE_STRIP, 4);
        }
    };
#else
    // The 2D layer's picture is Qt Quick's shared surface, which this backend cannot read until the panels step;
    // a stand-in drawn over the whole view would hide the world. Nothing is drawn.
    return [](gpu::Batch&, const gpu::TexturePointer&) {};
#endif
}

void VulkanDisplayPlugin::render(std::function<void(gpu::Batch& batch)> f) {
    gpu::Batch batch;
    f(batch);
    _gpuContext->executeBatch(batch);
}

void VulkanDisplayPlugin::customize() {
    // ONCE, where the plugin first meets its backend: it must be this run's Vulkan backend, made on the started
    // device. startView is the only path to the gpu library's backend type and names the device first, so anything
    // else here is a start that went wrong unseen: said through the critical category, and nothing is drawn
    // (every present is counted "not drawn"). The cast below is made only after the name has been compared.
    _backendReady = false;
    if (_gpuContext && _gpuContext->getBackend() && _gpuContext->getBackend()->getVersion() == gpu::vk::compiledInName()) {
        _backendReady = static_cast<gpu::vk::VKBackend*>(_gpuContext->getBackend().get())->hasDevice();
    }
    if (!_backendReady) {
        // nothing can be drawn in this run: a loss of the picture like a lost device's (the same words for the
        // person), said and sent through the one place. The present loop goes to its lost rounds.
        pictureLost(gpu::ViewLoss::Kind::GpuLost, "the display plugin's first meeting with its backend",
                    "the graphics context's backend is not the Vulkan backend on the started device", 0);
        return;
    }
    for (auto& cursorValue : _cursorsData) {
        auto& cursorData = cursorValue.second;
        if (!cursorData.texture && cursorData.image.width() > 0 && cursorData.image.height() > 0) {
            const QImage& image = cursorData.image;
            cursorData.texture = gpu::Texture::createStrict(gpu::Element(gpu::VEC4, gpu::NUINT8, gpu::RGBA), image.width(), image.height(),
                                                            gpu::Texture::MAX_NUM_MIPS, gpu::Sampler(gpu::Sampler::FILTER_MIN_MAG_MIP_LINEAR));
            cursorData.texture->setSource("cursor texture");
            cursorData.texture->setUsage(gpu::Texture::Usage::Builder().withColor().withAlpha().build());
            cursorData.texture->setStoredMipFormat(gpu::Element(gpu::VEC4, gpu::NUINT8, gpu::RGBA));
            cursorData.texture->assignStoredMip(0, image.sizeInBytes(), image.constBits());
            cursorData.texture->setAutoGenerateMips(true);
        }
    }
    if (!_drawTexturePipeline) {
        // made on the present thread before the first frame: they count as made before loading ended
        gpu::StatePointer blendState = gpu::StatePointer(new gpu::State());
        blendState->setDepthTest(gpu::State::DepthTest(false));
        blendState->setBlendFunction(true, gpu::State::SRC_ALPHA, gpu::State::BLEND_OP_ADD, gpu::State::INV_SRC_ALPHA,
                                     gpu::State::FACTOR_ALPHA, gpu::State::BLEND_OP_ADD, gpu::State::ONE);
        gpu::StatePointer scissorState = gpu::StatePointer(new gpu::State());
        scissorState->setDepthTest(gpu::State::DepthTest(false));
        scissorState->setScissorEnable(true);
        _drawTexturePipeline = gpu::Pipeline::create(gpu::Shader::createProgram(DrawTexture), scissorState);
        _cursorPipeline = gpu::Pipeline::create(gpu::Shader::createProgram(DrawTransformedTexture), blendState);
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
        // the 2D layer's: OpenGL's program and blend for it. Made outside the pointer's mutex, assigned under it.
        gpu::PipelinePointer hudPipeline = gpu::Pipeline::create(gpu::Shader::createProgram(DrawTextureSRGBToLinear), blendState);
        {
            std::lock_guard<std::mutex> lock(_hudPipelineMutex);
            _hudPipeline.swap(hudPipeline);
        }
#endif
    }
    updateCompositeFramebuffer();
}

void VulkanDisplayPlugin::uncustomize() {
    // the frame handed over last is finished before anything it used is let go
    VulkanView::instance().waitForLastFrame();
    sayNeverExpected();
    _drawTexturePipeline.reset();
    _cursorPipeline.reset();
#if GPU_TEXTURE_SHARED_SURFACE_SOURCE
    {
        // swapped out under the pointer's mutex; this thread's pointer is let go after the unlock (a copy the
        // render thread took a moment ago keeps the object until its frame's batch is done)
        gpu::PipelinePointer hudPipeline;
        {
            std::lock_guard<std::mutex> lock(_hudPipelineMutex);
            _hudPipeline.swap(hudPipeline);
        }
    }
#endif
    _compositeFramebuffer.reset();
    Lock lock(_presentMutex);
    _currentFrame.reset();
    _lastFrame = nullptr;
    while (!_newFrameQueue.empty()) {
        _gpuContext->consumeFrameUpdates(_newFrameQueue.front());
        _newFrameQueue.pop();
    }
}

// THE ONE LINE EVERY RUN WRITES when the plugin lets go (diagnostics on or off): the counts that are never
// expected. Every leg's "pass line 0" is read from it. Present thread (uncustomize): the thread that records every
// frame (executeFrame, in present), so the backend's plain counters and its list of names are read with no writer.
void VulkanDisplayPlugin::sayNeverExpected() {
    if (!_backendReady) {
        return;
    }
    const auto& view = VulkanView::instance();
    const auto backend = static_cast<gpu::vk::VKBackend*>(_gpuContext->getBackend().get());
    gpu::vk::VKPipelineCache::Counts pipelines;
    if (backend->getPipelineCache()) {
        pipelines = backend->getPipelineCache()->counts();
    }
    const gpu::vk::TextShaderCounts textShaders = gpu::vk::textShaderCounts();
    const gpu::vk::VKBackend::FirstContents first = backend->getFirstContents();
    const gpu::vk::FirstContentsCounts firstWhole = gpu::vk::firstContentsCounts();
    QString firstNames = first.standInNames.empty() ? QStringLiteral("none") : QString();
    for (const std::string& name : first.standInNames) {
        firstNames += (firstNames.isEmpty() ? "\"" : ", \"") + QString::fromStdString(name) + "\"";
    }
    // for a ride's report: its pass line "none made after the warm-up lap" = the newest is older than the measured
    // lap's start (the same steady clock as the cache's stamp)
    const QString newestMade = pipelines.newestAfterLoadingNs == 0 ? QStringLiteral("none")
        : QStringLiteral("the newest %1 s before this line, the slowest %2 ms")
              .arg((double)(steadyNs() - pipelines.newestAfterLoadingNs) / 1.0e9, 0, 'f', 1)
              .arg(pipelines.slowestAfterLoadingMs, 0, 'f', 1);
    qCDebug(displayPlugins).nospace() << "Vulkan view at its end: presents " << _counts.presents << " (new frames " << _counts.newFrames
        << "). NEVER EXPECTED, each 0 in a good run: frame memory full " << _counts.frameMemoryFull
        << ", constants not written " << _counts.constantsNotWritten
        << ", instance lists not written " << _counts.instanceListsNotWritten
        << ", pipelines refused by vertex format " << pipelines.refusedByVertexFormat
        << ", formats past the table " << pipelines.formatsPastTable
        << ", draws with a key not known " << pipelines.keysNotKnown
        << ", render states past the table " << pipelines.statesPastTable
        << ", render states changed in place after their number " << pipelines.statesFoundAgain
        << ", pipelines made after loading " << pipelines.madeAfterLoading << " (" << newestMade << ")"
        << ", pipelines built ahead after loading " << pipelines.builtAheadAfterLoading
        << ", build-ahead asks with a key not known " << pipelines.buildAheadRefused
        << ", validation errors " << vkutil::validationErrors()
        << ", presents not drawn " << _counts.notDrawn
        << ", black frames " << view.blackFrames
        << ", frames not finished in 2 s " << view.framesNotFinishedInTime
        << ", frames not begun " << view.beginFailures
        << ", frames not handed over " << view.submitFailures
        << ", pictures not handed to the display " << view.presentFailures
        << ", the semaphore for the next image not made " << view.acquireSemaphoresNotMade
        << ". ALSO: swapchains made " << view.swapchainsMade << " (refused " << view.swapchainsRefused
        << "), images not ready " << view.imagesNotReady
        << ", waits for the last frame over 1 ms " << _counts.waitsOverOneMs << " (longest " << _counts.longestWaitMs
        << " ms), next image over 1 ms " << _counts.acquiresOverOneMs << " (longest " << _counts.longestAcquireMs
        << " ms), submits over 3 ms " << _counts.submitsOverThreeMs << " (longest " << _counts.longestSubmitMs
        << " ms), device waits before a swapchain change " << view.deviceWaits << " (longest " << view.longestDeviceWaitMs
        << " ms), frame GPU time: no result yet " << view.frameGpuNotReady << ", both timestamps the same " << view.frameGpuZero
        << ", pairs of held frames not read " << view.frameGpuOfHeldFrames
        << "; second-camera snapshots answered with no picture " << _counts.secondCameraSnapshots
        << ", snapshots of a present that drew nothing " << _counts.snapshotsOfNothing
        << ", build-ahead asks " << pipelines.buildAheadAsks << " (made a pipeline " << pipelines.builtAhead << " in "
        << pipelines.builtAheadMs << " ms, the slowest " << pipelines.slowestBuiltAheadMs << " ms; not put to the cache " << backend->getBuildAheadNotAsked()
        << "; found kept " << pipelines.buildAheadFound << ", held for the budget " << pipelines.buildAheadHeld << ")"
        << ", the build-ahead list: " << buildAheadListText().c_str()
        << ", state contents known " << pipelines.stateContentsKnown << " (the table was asked " << pipelines.stateTableAsks
        << " times, " << pipelines.stateTableAsksMostAFrame << " at most in one frame)"
        << ", shader materials drawn plain " << textShaders.builderText << ", other text shaders drawn plain " << textShaders.otherText
        << ". FIRST CONTENTS: targets given their first clear by the backend " << first.firstClears << " (by a pass of their own "
        << first.firstClearsByOwnPass << "), load-clear passes before a partial copy " << first.clearsBeforeCopy
        << ", clears inside a pass " << first.clearsInsidePass << " (scissored " << first.clearsInsidePassScissored
        << "), stand-ins for never-drawn samples: by layout " << first.standInsByLayout << ", by layer bit " << first.standInsByLayer
        << " (" << firstNames << "), copies not done for an unwritten source " << first.readsRefused
        << ", begins with attachments of several sizes " << first.areasNotOfOneSize
        << ". WRITES OUTSIDE A PASS: blits " << first.blits << ", resolves " << first.resolves << ", depth copies "
        << first.depthCopies << " (" << first.depthCopyTexels << " texels), mip generations "
        << first.mipGenerations << " (" << first.mipLevels << " levels), uploads " << gpu::vk::VKTexture::storedStats().made
        << ", clear commands 0 (none in the code: tests/gpu-vk reads the sources); first contents of whole new images: by a pass "
        << firstWhole.byPass << ", by a copy " << firstWhole.byCopy << " (" << firstWhole.copyBytes << " bytes from the shared zero source or a stand-in's own texel"
        << ", the longest single recording " << (double)firstWhole.copyNsMax / 1.0e6 << " ms, waited for a later frame " << firstWhole.deferred
        << "), array or cube layers given their pass clear at their first sample " << first.firstClearsAtSample
        << ", layers cleared for mips " << first.firstClearsForMips
        << ", passes ended and begun again so a texture could be read " << first.passesRestartedForTextures
        << " (the first 8 each have a 'pass split' line), passes begun on the lights' shadow atlases: working " << first.shadowAtlasPasses
        << ", static " << first.shadowStaticAtlasPasses << ", layered tiles redrawn (depth copies into the working atlas) "
        << first.layeredTilesRedrawn.total << " (" << first.layeredTilesRedrawn.mostAFrame << " at most in one frame)"
        << ", framebuffer notes made " << first.framebufferNotesMade << " (not kept, never expected: " << first.framebufferNotesNotKept << ")"
        << ", same-layout barriers added before a blit or resolve " << first.sameLayoutBarriersAdded << " (never more than blits + resolves)"
        << "; never expected: layers not marked written because their view could not be made " << first.marksWithheldNoView
        << ", layer views not made " << firstWhole.viewsNotMade << ", whole new images over the byte cap " << firstWhole.overCap
        << ", blits refused "
        << first.blitsRefused << ", blits into an image of several samples " << first.blitsIntoSeveralSamples
        << ", stand-ins not filled " << first.standInsNotMade << ", whole new images left unwritten " << firstWhole.refused
        << ", black frames not written " << view.blackFramesNotWritten
        << ". (\"pipelines made after loading\" counts those made while a world is presented: from the arrival gate"
           " opening to the next loading screen.) Rounds after a loss of the picture: "
        << _counts.roundsAfterLoss << (gpu::vk::deviceIsLost() ? " (THE PICTURE WAS LOST IN THIS RUN)" : "");
    if (_diag && backend->getPipelineCache()) {
        backend->getPipelineCache()->sayKept();
    }
}

void VulkanDisplayPlugin::updateFrameData() {
    Lock lock(_presentMutex);
    if (_newFrameQueue.size() > 1) {
        _droppedFrameRate.increment(_newFrameQueue.size() - 1);
    }
    _gpuContext->processProgramsToSync();
    while (!_newFrameQueue.empty()) {
        _currentFrame = _newFrameQueue.front();
        _newFrameQueue.pop();
        _gpuContext->consumeFrameUpdates(_currentFrame);
    }
}

void VulkanDisplayPlugin::updateCompositeFramebuffer() {
    auto renderSize = getRecommendedRenderSize();
    if (renderSize.x == 0 || renderSize.y == 0) {
        return;
    }
    if (!_compositeFramebuffer || _compositeFramebuffer->getSize() != renderSize) {
        _compositeFramebuffer = gpu::FramebufferPointer(
            gpu::Framebuffer::create("VulkanDisplayPlugin::composite", gpu::Element::COLOR_SRGBA_32, renderSize.x, renderSize.y));
    }
}

void VulkanDisplayPlugin::compositeScene() {
    // OpenGLDisplayPlugin::compositeScene, line for line
    render([&](gpu::Batch& batch) {
        batch.enableStereo(false);
        batch.setFramebuffer(_compositeFramebuffer);
        glm::ivec2 size = _compositeFramebuffer->getSize();
        glm::ivec4 viewport(glm::ivec2(0), size);
        const float ASPECT_TOLERANCE = 0.02f;
        auto sceneTexture = _currentFrame->framebuffer->getRenderBuffer(0);
        if (sceneTexture && sceneTexture->getHeight() > 0 && size.x > 0 && size.y > 0) {
            float sceneAspect = (float)sceneTexture->getWidth() / (float)sceneTexture->getHeight();
            float viewAspect = (float)size.x / (float)size.y;
            if (std::abs(sceneAspect / viewAspect - 1.0f) > ASPECT_TOLERANCE) {
                batch.setStateScissorRect(viewport);
                batch.clearColorFramebuffer(gpu::Framebuffer::BUFFER_COLOR0, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
                if (sceneAspect > viewAspect) {
                    int height = (int)std::round((float)size.x / sceneAspect);
                    viewport = glm::ivec4(0, (size.y - height) / 2, size.x, height);
                } else {
                    int width = (int)std::round((float)size.y * sceneAspect);
                    viewport = glm::ivec4((size.x - width) / 2, 0, width, size.y);
                }
            }
        }
        batch.setViewportTransform(viewport);
        batch.setStateScissorRect(viewport);
        batch.resetViewTransform();
        batch.setProjectionTransform(glm::mat4());
        batch.setResourceTexture(0, sceneTexture);
        batch.setPipeline(_drawTexturePipeline);
        batch.draw(gpu::TRIANGLE_STRIP, 4);
    });
}

void VulkanDisplayPlugin::compositePointer() {
    auto& cursorManager = Cursor::Manager::instance();
    const auto& cursorData = _cursorsData[cursorManager.getCursor()->getIcon()];
    auto cursorTransform = DependencyManager::get<CompositorHelper>()->getReticleTransform(glm::mat4());
    render([&](gpu::Batch& batch) {
        batch.setProjectionTransform(glm::mat4());
        batch.setFramebuffer(_compositeFramebuffer);
        batch.setPipeline(_cursorPipeline);
        batch.setResourceTexture(0, cursorData.texture);
        batch.resetViewTransform();
        batch.setModelTransform(cursorTransform);
        batch.setViewportTransform(glm::ivec4(glm::uvec2(0), _compositeFramebuffer->getSize()));
        batch.draw(gpu::TRIANGLE_STRIP, 4);
    });
}

void VulkanDisplayPlugin::compositeLayers() {
    // the OpenGL desktop plugin's order: the scene, then the pointer when it is the reticle and shown. No extra
    // layer on a desktop; no 2D layer at this step.
    updateCompositeFramebuffer();
    if (!_compositeFramebuffer || !_currentFrame->framebuffer) {
        return;
    }
    compositeScene();
    auto& cursorManager = Cursor::Manager::instance();
    if (cursorManager.getCursor()->getIcon() == Cursor::RETICLE && DependencyManager::get<CompositorHelper>()->getReticleVisible()) {
        compositePointer();
    }
}

void VulkanDisplayPlugin::answerSnapshots(const QImage& composite) {
    // Every snapshot asked for is answered, so nobody waits for one. The main camera's: the composite read back
    // from the GPU, cut to the shape asked for as OpenGLDisplayPlugin::getScreenshot cuts it. The second camera's
    // picture cannot be read back at this step, and a present that drew nothing has no picture: both are answered
    // with a NULL picture (never a made-up one), counted, and said once a run. The receivers take a null picture
    // as "no snapshot" (their owners' part).
    while (!_currentFrame->snapshotOperators.empty()) {
        auto& snapshotOperator = _currentFrame->snapshotOperators.front();
        const float aspectRatio = std::get<1>(snapshotOperator);
        const bool primary = std::get<2>(snapshotOperator);
        QImage picture;
        if (primary && !composite.isNull()) {
            const int width = composite.width(), height = composite.height();
            int bestWidth = width, bestHeight = height;
            // an aspect that is not a finite number above 0 = the whole picture
            if (std::isfinite(aspectRatio) && aspectRatio > 0.0f) {
                if (std::ceil((float)height * aspectRatio) < (float)width) {
                    bestWidth = (int)std::round((float)height * aspectRatio);
                } else {
                    bestHeight = (int)std::round((float)width / aspectRatio);
                }
            }
            // the rectangle stays inside the picture and is never empty
            bestWidth = std::max(1, std::min(bestWidth, width));
            bestHeight = std::max(1, std::min(bestHeight, height));
            const int left = std::max(0, std::min((width - bestWidth) / 2, width - bestWidth));
            const int top = std::max(0, std::min((height - bestHeight) / 2, height - bestHeight));
            picture = composite.copy(left, top, bestWidth, bestHeight);
        } else if (!primary) {
            if (_counts.secondCameraSnapshots++ == 0) {
                qCWarning(displayPlugins) << "Vulkan view: a second-camera snapshot was asked for; its picture cannot be read back"
                                             " with Vulkan yet, so it is answered with no picture (said once a run, counted)";
            }
        } else {
            if (_counts.snapshotsOfNothing++ == 0) {
                qCWarning(displayPlugins) << "Vulkan view: a snapshot was asked for at a present that drew nothing; it is answered"
                                             " with no picture (said once a run, counted)";
            }
        }
        std::get<0>(snapshotOperator)(picture);
        _currentFrame->snapshotOperators.pop();
    }
}

// THE GOVERNOR'S GPU FIGURE (see the header). Called once a present, after the wait for the last frame and after
// this present's beginFrame (which reads the timestamp pair of the frame handed over last).
float VulkanDisplayPlugin::governorGpuMs(int64_t nowNs) {
    auto& view = VulkanView::instance();
    if (view.frameTimerOn()) {
        if (view.frameGpuFresh) {
            _gpuAverage.addSample(view.lastFrameGpuMs);
            _gpuAverageHasSample = true;
        }
        view.finishFresh = false;
        return _gpuAverageHasSample ? (float)_gpuAverage.average : 0.0f;   // 0 only before the first finished frame's reading
    }
    // NO TIMESTAMPS ON THIS DEVICE (run on no device so far). The time from a frame's hand-over to finding it
    // finished is a measure only when the wait was really made; found finished already, it is a bound of about one
    // present period, always over the governor's GPU line, and a device handed that could never return to the full
    // rate. So (ruled by physics and performance, 11-21): the last measure from a wait really made for a NEW
    // frame is handed while it is under 30 s old; otherwise 0, which here means "no reading": the governor's GPU
    // test is then off, and its slack test still catches a slow GPU. The start line says so.
    static const int64_t MEASURE_KEPT_NS = 30LL * 1000000000LL;
    if (view.finishFresh) {
        view.finishFresh = false;
        if (!view.lastWaitFoundDone && view.finishWasNew) {
            _lastMadeWaitFigureMs = view.finishMs;
            _lastMadeWaitAtNs = nowNs;
        }
    }
    if (_lastMadeWaitAtNs != 0 && nowNs - _lastMadeWaitAtNs > MEASURE_KEPT_NS) {
        _lastMadeWaitAtNs = 0;
    }
    return _lastMadeWaitAtNs != 0 ? _lastMadeWaitFigureMs : 0.0f;
}

// The pacer's contract (PresentPacing.h), item by item, in the OpenGL present's order.
// A ROUND AFTER THE LOSS (the present thread, every LOST_ROUND_MS). No Vulkan call, no pacer call, nothing for the
// governor, the frame trace or the present trace. What it still does, so the app stays alive behind its dialog:
//  - the new frames are taken from the queue and LET GO here, on the thread that lets frames go in every run (a
//    frame's end frees memory and retires gpu objects into the backend's trash, which is never emptied again:
//    VKLive.h). Each gets its CPU-side buffer updates applied first, in order, as every dropped frame does
//    (gpu::Context::consumeFrameUpdates is gpu::Frame::preRender: no backend call). Nothing piles up: the queue is
//    emptied every round;
//  - every snapshot waiting on the newest frame is answered with a null picture, so nobody waits for one;
//  - the present is counted and presented() is sent, which posts the game loop's next update (Application::
//    onPresent): the simulation, the network and the app's own closing dialog keep running, at this loop's rate.
// The paced clock is reported unpaced from here on (getPresentPeriod 0), so the simulation steps by its own clock.
void VulkanDisplayPlugin::presentAfterLoss() {
    if (_pacing) {
        _pacing = false;
    }
    {
        Lock lock(_presentMutex);
        while (!_newFrameQueue.empty()) {
            _currentFrame = _newFrameQueue.front();
            _newFrameQueue.pop();
            _gpuContext->consumeFrameUpdates(_currentFrame);
        }
    }
    if (_currentFrame) {
        answerSnapshots(QImage());
    }
    incrementPresentCount();
    ++_counts.presents;
    ++_counts.roundsAfterLoss;
}

bool VulkanDisplayPlugin::present(RefreshRateController* pacer) {
    // ONE relaxed load a present: the picture was lost (VKLive.h). Before the wait, the pacer and everything else.
    if (gpu::vk::deviceIsLost()) {
        presentAfterLoss();
        return false;
    }
    auto& view = VulkanView::instance();
    // BEFORE THE CLOCK, the one wait: the frame handed over at the last present is finished first (its command
    // buffers and the backend's per-frame memory are used again below). The order is: the pacing sleep to the
    // slot (the loop, before this call), THEN this wait. So a long wait makes this present late by the wait and is
    // seen by the slack below (taken from the slot's deadline); it is never added to the pacing sleep. It is
    // outside the pacer's clocked work and outside the present's cost, as OpenGL's wait inside its swap is.
    // Bounded (2 s) and counted.
    const float waitedMs = view.waitForLastFrame();
    if (waitedMs > 1.0f) {
        ++_counts.waitsOverOneMs;
    }
    _counts.longestWaitMs = std::max(_counts.longestWaitMs, waitedMs);

    const uint64_t startPresent = usecTimestampNow();
    pacer->clockStartTime();                                   // 1
    updateFrameData();
    _presentSlot = pacer->getSlotIndex();
    incrementPresentCount();
    ++_counts.presents;

    uint32_t handOverUs = 0;
    int64_t handedOverNs = 0;   // when the hand-over returned: the slack's time (below)
    bool drawn = false;
    bool lostInThisPresent = false;
    float recordedMs = 0.0f;    // the diagnostics' only
    if (_currentFrame) {
        {
            Lock lock(_presentMutex);
            _renderRate.increment();
            _presentedNewFrame = _currentFrame.get() != _lastFrame;
            if (_presentedNewFrame) {
                _newFrameRate.increment();
                ++_counts.newFrames;
            }
            _lastFrame = _currentFrame.get();
        }
        pacer->notePresentedFrame(_presentedNewFrame);          // 2
        if (_presentedNewFrame) {
            pacer->noteNewFrame((int)_currentFrame->mainTime, (int)_currentFrame->buildTime);
        }
        if (FrameTrace::enabled()) {
            // the frame trace's present columns, in the record of the game-loop frame this gpu frame came from, with
            // OpenGLDisplayPlugin's meanings and from the same pacer calls (its present(), after noteNewFrame)
            const uint64_t traceFrame = _currentFrame->traceFrame;
            const int refreshes = pacer->getPresentRefreshes();
            _tracePresentRefreshes = _presentedNewFrame ? refreshes : _tracePresentRefreshes + refreshes;
            FrameTrace::set(traceFrame, "render.frame", (double)_currentFrame->frameIndex);
            FrameTrace::set(traceFrame, "present.refreshes", (double)_tracePresentRefreshes);
            FrameTrace::set(traceFrame, "present.repeat", _presentedNewFrame ? 0.0 : 1.0);
            FrameTrace::set(traceFrame, "present.late_us", (double)pacer->getPresentLateUs());
        }
        const bool begun = _backendReady && view.beginFrame(getSurfacePixels());
        if (_backendReady) {
            // the wait for the swapchain's next image (up to 100 ms) is inside the clocked work and the cost: a
            // leg with such waits reads its slow executes and drops beside this count (0 when none was asked)
            if (view.lastAcquireUs > 1000) {
                ++_counts.acquiresOverOneMs;
            }
            _counts.longestAcquireMs = std::max(_counts.longestAcquireMs, (float)view.lastAcquireUs / 1.0e3f);
        }
        if (begun) {
            const int64_t recordStart = _diag ? steadyNs() : 0;
            auto backend = static_cast<gpu::vk::VKBackend*>(_gpuContext->getBackend().get());   // checked once, at customize
            gpu::vk::setSetupCommands(view.setupCommands());
            backend->beginFrame(view.commands(), _presentedNewFrame);
            const uint64_t frameNumber = gpu::vk::frameNumber();   // this frame's (beginFrame counted it)
            if (_presentedNewFrame) {
                // a held frame keeps its target as it was drawn and is only composited again
                _gpuContext->executeFrame(_currentFrame);
            }
            compositeLayers();
            backend->endFrame();
            gpu::vk::setSetupCommands(VK_NULL_HANDLE);
            const bool snapshot = !_currentFrame->snapshotOperators.empty();
            if (snapshot) {
                view.wantReadback();
            }
            if (_diag) {
                recordedMs = (float)(steadyNs() - recordStart) / 1.0e6f;
            }
            gpu::vk::VKTexture* picture = nullptr;
            if (_compositeFramebuffer && _compositeFramebuffer->getRenderBuffer(0)) {
                picture = gpu::Backend::getGPUObject<gpu::vk::VKTexture>(*_compositeFramebuffer->getRenderBuffer(0));
            }
            {
                // the never-expected counts of this frame's draws, summed for the line at the end (three adds)
                const auto& draws = backend->getDrawStats();
                _counts.frameMemoryFull += draws.frameMemoryFull;
                _counts.constantsNotWritten += draws.constantsNotWritten;
                _counts.instanceListsNotWritten += draws.instanceListsNotWritten;
            }
            pacer->clockEndTime();                              // 3
            // THE HAND-OVER: the frame to the GPU (the submit) and the picture to the display (the present call).
            // Outside the clocked work, as OpenGL's last copy and swap are.
            handOverUs = view.endFrame(picture, frameNumber, _presentedNewFrame, _currentFrame->traceFrame);
            handedOverNs = steadyNs();
            drawn = true;
            lostInThisPresent = view.lastHandOverLost;   // a plain bool of this thread's: no load of the flag here
            if (view.lastSubmitUs > 3000) {
                ++_counts.submitsOverThreeMs;
            }
            _counts.longestSubmitMs = std::max(_counts.longestSubmitMs, (float)view.lastSubmitUs / 1.0e3f);
            _presentRate.increment();
            if (snapshot) {
                // waits for THIS frame inside the present: a snapshot's present is a slow one (a snapshot inside a
                // ride leg voids that frame's figures)
                answerSnapshots(view.takeReadback());
            }
        } else {
            ++_counts.notDrawn;
            handedOverNs = steadyNs();
            answerSnapshots(QImage());
            pacer->clockEndTime();
            // nothing was begun: because the loss was seen in THIS present (its wait for the last frame, a
            // swapchain change, the next image)? Asked here only, on the path that drew nothing.
            lostInThisPresent = gpu::vk::deviceIsLost();
        }
    } else {
        pacer->clockEndTime();
    }
    if (lostInThisPresent) {
        // THE LOSS WAS SEEN IN THIS PRESENT: it ends here. The governor is handed no cost, no GPU figure and no
        // slack from it (a present that waited on a dying device would read as a miss), nothing is recycled, no
        // trace cell is written; the loop is told, and every later round is presentAfterLoss.
        return false;
    }
    if (handedOverNs == 0) {
        handedOverNs = steadyNs();
    }
    // AFTER the hand-over, never between the slot's wake and the present: what died in a frame known finished is
    // destroyed (it waits for nothing; with nothing ready it takes one lock and returns). Every round. Its time,
    // and a snapshot's, stay in the present's cost and are NOT in the slack: the picture was handed over before.
    if (_backendReady) {
        // The loading screen has gone, or is back (the app's arrival gate, vkdisplay::noteWorldPresented): the
        // pipeline cache is told on this thread, the one that makes pipelines, at the first present after the
        // change. One relaxed load and one compare a present.
        const bool presentedNow = worldPresented.load(std::memory_order_relaxed);
        if (presentedNow != _worldPresentedTold) {
            _worldPresentedTold = presentedNow;
            static_cast<gpu::vk::VKBackend*>(_gpuContext->getBackend().get())->setAfterLoading(presentedNow);
            // one line an arrival where the process has a build-ahead list (none: one pointer read)
            if (presentedNow && gpu::buildahead::list()) {
                qCDebug(displayPlugins).nospace() << "Vulkan view: the world is presented; the build-ahead list: "
                    << buildAheadListText().c_str();
            }
        }
        _gpuContext->recycle();
    }
    const uint64_t presentUsecs = usecTimestampNow() - startPresent;
    _movingAveragePresent.addSample((float)presentUsecs);
    const int64_t nowNs = steadyNs();
    const float gpuMs = governorGpuMs(nowNs);
    // 4: the present's own work: the present less its WHOLE hand-over (the submit and the present call), as
    // OpenGL's cost is its present less its swap; and the GPU figure (above)
    pacer->notePresentCost(presentUsecs > handOverUs ? (int)(presentUsecs - handOverUs) : 0, gpuMs);
    const int64_t deadlineNs = pacer->getPresentDeadlineNs();
    if (deadlineNs > 0) {
        // read when the hand-over returned (OpenGL reads it right after its swap): a long destroy round after it
        // is not a missed present
        const int64_t slackNs = deadlineNs - handedOverNs;
        pacer->notePresentSlack((int)(slackNs / 1000));
        if (FrameTrace::enabled() && _currentFrame) {
            FrameTrace::set(_currentFrame->traceFrame, "present.slack_us", (double)slackNs / 1000.0);
        }
    }
    if (FrameTrace::enabled() && _currentFrame && drawn) {
        // this path's own columns: the three calls that could hold a wait, and the frame GPU time. gpu_ms is
        // written only at a present that read a new pair of a NEW frame, INTO THAT FRAME'S OWN RECORD (the frame
        // handed over one present earlier, not the one shown now), and never on a device with no GPU timer: an
        // empty cell is "no reading", a 0 is never written to mean it.
        FrameTrace::set(_currentFrame->traceFrame, "present.acquire_us", (double)view.lastAcquireUs);
        FrameTrace::set(_currentFrame->traceFrame, "present.submit_us", (double)view.lastSubmitUs);
        FrameTrace::set(_currentFrame->traceFrame, "present.call_us", (double)view.lastPresentCallUs);
        if (view.frameTimerOn() && view.frameGpuFresh && view.frameGpuTraceFrame != 0) {
            FrameTrace::set(view.frameGpuTraceFrame, "present.gpu_ms", (double)view.lastFrameGpuMs);
        }
    }
    if (_presentTracing) {
        // one sample a present, taken once the hand-over has returned (the header says which two fields differ in
        // meaning from OpenGL's)
        std::lock_guard<std::mutex> lock(_presentTraceMutex);
        if (_presentTrace.size() < 200000) {
            _presentTrace.push_back({ startPresent + presentUsecs, _currentFrame ? _currentFrame->frameIndex : 0u, _presentedNewFrame,
                                      (uint32_t)presentUsecs, handOverUs, view.frameTimerOn() ? gpuMs : 0.0f });
        }
    }
    if (_backendReady && !_refusalSaid) {
        // a refused program is a part not drawn: always said, once, diagnostics or not (one empty-string test a present)
        const auto backend = static_cast<gpu::vk::VKBackend*>(_gpuContext->getBackend().get());
        if (!backend->getRefusal().empty()) {
            _refusalSaid = true;
            qCWarning(displayPlugins) << "Vulkan view: the backend refused a program (said once):" << backend->getRefusal().c_str();
        }
    }
    if (_diag) {
        Diag& diag = *_diag;
        ++diag.presents;
        diag.waitMs.add(waitedMs);
        ++(view.lastWaitFoundDone ? diag.waitsFoundDone : diag.waitsMade);
        if (drawn) {
            diag.recordMs.add(recordedMs);
            diag.acquireMs.add((float)view.lastAcquireUs / 1.0e3f);
            diag.submitMs.add((float)view.lastSubmitUs / 1.0e3f);
            diag.presentCallMs.add((float)view.lastPresentCallUs / 1.0e3f);
            if (_presentedNewFrame) {
                ++diag.newFrames;
            }
        } else if (_currentFrame) {
            ++diag.notDrawn;
        }
        if (view.frameTimerOn() && view.frameGpuFresh) {
            diag.frameGpuMs.add(view.lastFrameGpuMs);
        }
        readerLines(nowNs);
    }
    view.frameGpuFresh = false;
    return true;
}

// The diagnostics' lines (TIVOLI_VULKAN_DIAG only): once a second for the first 10 s the commands handled of
// seen, then every 10 s what was presented, the waits, and what the backend did not do. The 10 s are counted from
// a time the present already has. Textures' names here are a world's addresses: to the log only, never to a script.
void VulkanDisplayPlugin::readerLines(int64_t nowNs) {
    Diag& diag = *_diag;
    if (!_backendReady) {
        return;
    }
    auto& view = VulkanView::instance();
    const auto backend = static_cast<gpu::vk::VKBackend*>(_gpuContext->getBackend().get());
    if (diag.firstPresentNs == 0) {
        diag.firstPresentNs = nowNs;
        diag.lineAtNs = nowNs;
    }
    const auto& coverage = backend->getCoverage();
    if (diag.secondsSaid < 10 && nowNs - diag.firstPresentNs >= (int64_t)(diag.secondsSaid + 1) * 1000000000LL) {
        ++diag.secondsSaid;
        uint64_t seen = 0, handled = 0;
        for (size_t command = 0; command < gpu::Batch::NUM_COMMANDS; ++command) {
            seen += coverage.seen[command];
            handled += coverage.handled[command];
        }
        qCDebug(displayPlugins).nospace() << "Vulkan diag, first seconds: second " << diag.secondsSaid << ": commands handled "
            << handled << " of " << seen << " since the start (" << (seen - handled) << " not carried out)";
    }
    if (nowNs - diag.lineAtNs < 10 * 1000000000LL) {
        return;
    }
    uint64_t seen = 0, handled = 0;
    QString newlyUnhandled;
    for (size_t command = 0; command < gpu::Batch::NUM_COMMANDS; ++command) {
        seen += coverage.seen[command];
        handled += coverage.handled[command];
        const uint64_t unhandled = coverage.seen[command] - coverage.handled[command];
        if (unhandled > 0 && diag.unhandledSaid[command] == 0) {
            newlyUnhandled += QString(" %1").arg(gpu::keys::COMMAND_NAMES[command]);
        }
        diag.unhandledSaid[command] = unhandled;
    }
    const auto& draws = backend->getDrawStats();
    // first contents in these 10 s (the backend counts since the start; this function is the present thread's alone,
    // and so is the recording: executeFrame runs on it, in present; nothing else writes these counters)
    static gpu::vk::VKBackend::FirstContents firstBefore;
    const gpu::vk::VKBackend::FirstContents& firstNow = backend->getFirstContents();
    const uint64_t firstClears10 = firstNow.firstClears - firstBefore.firstClears;
    const uint64_t standIns10 = (firstNow.standInsByLayout + firstNow.standInsByLayer) - (firstBefore.standInsByLayout + firstBefore.standInsByLayer);
    const uint64_t clearsBeforeCopy10 = firstNow.clearsBeforeCopy - firstBefore.clearsBeforeCopy;
    const uint64_t clearsInsidePass10 = firstNow.clearsInsidePass - firstBefore.clearsInsidePass;
    firstBefore.firstClears = firstNow.firstClears;
    firstBefore.standInsByLayout = firstNow.standInsByLayout;
    firstBefore.standInsByLayer = firstNow.standInsByLayer;
    firstBefore.clearsBeforeCopy = firstNow.clearsBeforeCopy;
    firstBefore.clearsInsidePass = firstNow.clearsInsidePass;
    const uint64_t blits10 = firstNow.blits - firstBefore.blits, resolves10 = firstNow.resolves - firstBefore.resolves;
    const uint64_t mips10 = firstNow.mipGenerations - firstBefore.mipGenerations, mipLevels10 = firstNow.mipLevels - firstBefore.mipLevels;
    static uint64_t uploadsBefore = 0;
    const uint64_t uploadsNow = gpu::vk::VKTexture::storedStats().made;
    const uint64_t uploads10 = uploadsNow - uploadsBefore;
    uploadsBefore = uploadsNow;
    const uint64_t depthCopies10 = firstNow.depthCopies - firstBefore.depthCopies;
    const uint64_t depthCopyTexels10 = firstNow.depthCopyTexels - firstBefore.depthCopyTexels;
    firstBefore.depthCopies = firstNow.depthCopies;
    firstBefore.depthCopyTexels = firstNow.depthCopyTexels;
    firstBefore.blits = firstNow.blits;
    firstBefore.resolves = firstNow.resolves;
    firstBefore.mipGenerations = firstNow.mipGenerations;
    firstBefore.mipLevels = firstNow.mipLevels;
    const uint64_t clearsAtSample10 = firstNow.firstClearsAtSample - firstBefore.firstClearsAtSample;
    firstBefore.firstClearsAtSample = firstNow.firstClearsAtSample;
    const uint64_t clearsForMips10 = firstNow.firstClearsForMips - firstBefore.firstClearsForMips;
    firstBefore.firstClearsForMips = firstNow.firstClearsForMips;
    const uint64_t passRestarts10 = firstNow.passesRestartedForTextures - firstBefore.passesRestartedForTextures;
    firstBefore.passesRestartedForTextures = firstNow.passesRestartedForTextures;
    const uint64_t atlasPasses10 = firstNow.shadowAtlasPasses - firstBefore.shadowAtlasPasses;
    const uint64_t staticAtlasPasses10 = firstNow.shadowStaticAtlasPasses - firstBefore.shadowStaticAtlasPasses;
    const uint64_t layeredTiles10 = firstNow.layeredTilesRedrawn.total - firstBefore.layeredTilesRedrawn.total;
    firstBefore.shadowAtlasPasses = firstNow.shadowAtlasPasses;
    firstBefore.shadowStaticAtlasPasses = firstNow.shadowStaticAtlasPasses;
    firstBefore.layeredTilesRedrawn.total = firstNow.layeredTilesRedrawn.total;
    const uint64_t framebufferNotes10 = firstNow.framebufferNotesMade - firstBefore.framebufferNotesMade;
    firstBefore.framebufferNotesMade = firstNow.framebufferNotesMade;
    const uint64_t sameLayout10 = firstNow.sameLayoutBarriersAdded - firstBefore.sameLayoutBarriersAdded;
    firstBefore.sameLayoutBarriersAdded = firstNow.sameLayoutBarriersAdded;
    static uint64_t firstCopyBytesBefore = 0;
    const gpu::vk::FirstContentsCounts firstWholeNow = gpu::vk::firstContentsCounts();
    const uint64_t firstCopyBytes10 = firstWholeNow.copyBytes - firstCopyBytesBefore;
    firstCopyBytesBefore = firstWholeNow.copyBytes;
    qCDebug(displayPlugins).nospace() << "Vulkan diag 10s: presents " << diag.presents << " (new frames " << diag.newFrames
        << ", not drawn " << diag.notDrawn << "), wait for the last frame p99 " << diag.waitMs.percentile(0.99f) << " max "
        << diag.waitMs.max() << " ms (found finished already " << diag.waitsFoundDone << ", waited for " << diag.waitsMade
        << "; over 1 ms since the start " << _counts.waitsOverOneMs << ", longest " << _counts.longestWaitMs
        << " ms), record median " << diag.recordMs.percentile(0.5f) << " p99 " << diag.recordMs.percentile(0.99f) << " max "
        << diag.recordMs.max() << " ms, swapchains made " << view.swapchainsMade << ", images not ready " << view.imagesNotReady
        << ", commands handled " << handled << " of " << seen << " since the start"
        << ", last frame: draws issued " << draws.issued << " not issued " << draws.notIssued
        << ", stand-in textures " << draws.standInTextures << " (unset " << draws.standInUnset << ", no image " << draws.standInNoImage
        << ", never drawn " << draws.standInNeverDrawn << ", wrong kind " << draws.standInMismatch << "), stand-in buffers "
        << draws.standInBuffers << ", constants written " << draws.constantsWritten << " read again " << draws.constantsReused
        << ", validation errors " << vkutil::validationErrors()
        << ", in these 10 s: targets given their first clear by the backend " << firstClears10 << ", stand-ins for never-drawn samples "
        << standIns10 << ", load-clear passes before a partial copy " << clearsBeforeCopy10 << ", clears inside a pass " << clearsInsidePass10
        << ", writes outside a pass: blits " << blits10 << ", resolves " << resolves10 << ", depth copies " << depthCopies10
        << " (" << depthCopyTexels10 << " texels), same-layout barriers added "
        << sameLayout10 << ", mip generations " << mips10 << " ("
        << mipLevels10 << " levels), uploads " << uploads10 << ", clear commands 0"
        << ", first contents by a copy: " << firstCopyBytes10 << " bytes (the longest single recording since the start "
        << (double)firstWholeNow.copyNsMax / 1.0e6 << " ms, waited for a later frame since the start " << firstWholeNow.deferred
        << "), layers cleared at their first sample " << clearsAtSample10 << ", layers cleared for mips " << clearsForMips10
        << ", passes ended and begun again so a texture could be read " << passRestarts10
        << ", passes begun on the lights' shadow atlases: working " << atlasPasses10 << ", static " << staticAtlasPasses10
        << ", layered tiles redrawn " << layeredTiles10 << " (" << firstNow.layeredTilesRedrawn.mostAFrame
        << " at most in one frame since the start), framebuffer notes made " << framebufferNotes10
        << ", samples left out of this line " << diag.waitMs.leftOut
        << ", the build-ahead list: " << buildAheadListText().c_str();
    {
        const gpu::vk::LiveCounts live = gpu::vk::takeLiveCounts();
        qCDebug(displayPlugins).nospace() << "Vulkan diag 10s calls (median / p99 / max ms): next image " << diag.acquireMs.percentile(0.5f)
            << " / " << diag.acquireMs.percentile(0.99f) << " / " << diag.acquireMs.max() << ", the frame's submit "
            << diag.submitMs.percentile(0.5f) << " / " << diag.submitMs.percentile(0.99f) << " / " << diag.submitMs.max()
            << " (over 3 ms since the start " << _counts.submitsOverThreeMs << "), present "
            << diag.presentCallMs.percentile(0.5f) << " / " << diag.presentCallMs.percentile(0.99f) << " / " << diag.presentCallMs.max()
            << "; trash: most objects at once " << live.trashObjectsMax << ", longest " << live.trashNsMax / 1.0e6
            << " ms; kept sets all dropped " << backend->getKeptSetDrops() << " times since the start";
    }
    if (view.frameTimerOn()) {
        qCDebug(displayPlugins).nospace() << "Vulkan diag 10s frame GPU time: median / p99 / max " << diag.frameGpuMs.percentile(0.5f)
            << " / " << diag.frameGpuMs.percentile(0.99f) << " / " << diag.frameGpuMs.max() << " ms, frames read "
            << diag.frameGpuMs.count << " (no result yet " << view.frameGpuNotReady << ", both timestamps the same "
            << view.frameGpuZero << ", both since the start); a trend figure";
    }
    {
        // set-up command buffers submitted and waited for on this thread, inside a frame (after start-up: 0)
        const gpu::vk::WaitedSubmits waited = gpu::vk::takeWaitedSubmits();
        qCDebug(displayPlugins).nospace() << "Vulkan diag 10s waited submits: " << waited.count << " in " << waited.framesWithOne
            << " frames (most in a frame " << waited.maxInAFrame << "), wait sum " << waited.nsSum / 1.0e6 << " ms, max "
            << waited.nsMax / 1.0e6 << " ms, most in a frame " << waited.frameNsMax / 1.0e6 << " ms; by what: stored textures "
            << waited.byKind[(uint32_t)gpu::vk::WaitedFor::StoredTexture] << ", cleared textures "
            << waited.byKind[(uint32_t)gpu::vk::WaitedFor::ClearedTexture] << ", stand-ins "
            << waited.byKind[(uint32_t)gpu::vk::WaitedFor::StandIn]
            << "; set-up work recorded into frames with no wait " << gpu::vk::takeSetupRecorded();
    }
    {
        // the stored textures made, and made again from a larger mip, with the newest one's name (a copy: this
        // thread is the one that writes it)
        const gpu::vk::VKTexture::StoredStats stored = gpu::vk::VKTexture::storedStats();
        qCDebug(displayPlugins).nospace() << "Vulkan diag 10s stored textures: made " << stored.made << " so far ("
            << stored.made - diag.storedBefore.made << " since the last line), made again from a larger mip " << stored.madeAgain
            << " (" << stored.madeAgain - diag.storedBefore.madeAgain << " since the last line), given zeros " << stored.zeroed
            << ", not made " << stored.refused << "; the newest: " << (stored.newest.empty() ? "none" : stored.newest.c_str());
        diag.storedBefore = stored;
    }
    if (backend->getPipelineCache()) {
        const gpu::vk::VKPipelineCache::Counts pipelines = backend->getPipelineCache()->counts();
        qCDebug(displayPlugins).nospace() << "Vulkan diag 10s pipelines: made " << pipelines.made << " (failed " << pipelines.failed
            << "), making " << pipelines.makingMs << " ms in all, the slowest " << pipelines.slowestMs << " ms; kept "
            << pipelines.keptPipelines << ", retired and waiting " << pipelines.retiredWaiting;
    }
    {
        // the textures a binding named that have no image, each said once, 40 at most
        const auto& names = backend->getNoImageTextures();
        for (; diag.noImageNamesSaid < names.size() && diag.noImageNamesSaid < 40; ++diag.noImageNamesSaid) {
            qCDebug(displayPlugins) << "Vulkan diag: a texture with no image:" << names[diag.noImageNamesSaid].c_str();
        }
    }
    if (!newlyUnhandled.isEmpty()) {
        qCDebug(displayPlugins).noquote() << "Vulkan diag: commands met and not handled (first time):" << newlyUnhandled;
    }
    diag.presents = diag.newFrames = diag.notDrawn = 0;
    diag.waitsFoundDone = diag.waitsMade = 0;
    diag.waitMs.clear();
    diag.recordMs.clear();
    diag.acquireMs.clear();
    diag.submitMs.clear();
    diag.presentCallMs.clear();
    diag.frameGpuMs.clear();
    diag.lineAtNs = nowNs;
}
