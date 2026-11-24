//
//  BackendChoice.h
//  libraries/gpu/src/gpu
//
//  Created by rendering (Darkride) on 2026-11-20.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Which graphics backend draws the 3D view in this run, as start-up decided it. One record, made empty. With
//  OpenGL (every run unless another backend was asked for and found, interface/src/graphics/GraphicsBackendChoice)
//  it stays empty, and the start-up code that tests it runs the lines it always ran. Another backend fills it once,
//  in main(), before the Application exists and before any thread that reads it; nothing writes it afterwards except
//  the view's start, on the main thread, before the graphics engine starts: a start that fails empties it (the
//  start-up fallback), a start that succeeds sets the answers at the record's end. There is no test of it per frame
//  or per draw anywhere: the choice is which backend object and which display plugins start-up made.
//
//  The record names no backend's types, so the files that test it include no backend's headers.
//
#ifndef hifi_gpu_BackendChoice_h
#define hifi_gpu_BackendChoice_h

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

class DisplayPlugin;
class QWindow;

namespace gpu {

// What a view without an OpenGL context needs to hear from its widget (gl/GLWidget.h): Qt takes the view's native
// window away (a dock joining the main window makes Qt replace it), and the view has its next one. Main thread.
struct ViewWindowHooks {
    std::function<void()> windowGoing;
    std::function<void(QWindow*)> windowCame;
};

// For the once-a-second stall report (interface/src/DeadlockWatchdog.cpp): how far the view's presents have got.
struct PresentProgress {
    uint64_t presentsDone { 0 };
    bool loopIdle { false };
};

// The view has no picture any more and cannot get one back in this run (the record's viewLost function). Plain
// values only: the place is a fixed string of the backend's own code, never a driver's or a world's text.
struct ViewLoss {
    enum class Kind {
        GpuLost,       // the graphics device was lost or stopped answering, or the backend could not be used at all
        PictureLost    // the device still answers, but the view's window can no longer be drawn to
    };
    Kind kind { Kind::GpuLost };
    const char* place { "" };
    int result { 0 };
    // the process's exit code after such a loss, whichever way it closes (a runner stops on the code)
    static const int EXIT_CODE = 44;
};

// How many shader material programs were given the app's plain template in place of the material's own text, on a
// backend that can't build text (counted at such a program's FIRST DRAW by a material, libraries/procedural: one
// only made ahead of a draw is not counted until it is drawn; read
// with the backend's own count for the app's "shaders show plain" notice). The run's count: it never falls. Any
// thread.
std::atomic<uint32_t>& ownTextProgramsDrawnPlain();

struct BackendChoice {
    // Start the backend for this view: its device, its surface on the view's window, and the gpu::Context's backend
    // type. Called once from Application::initializeGL, before the view would get its OpenGL context. false = it
    // could not start, and has left nothing behind: the caller empties the record and the view starts on OpenGL.
    // Fills the hooks the view's widget calls from then on.
    std::function<bool(QWindow* viewWindow, ViewWindowHooks& hooks)> startBackend;

    // The display plugins for that backend, initialized, in place of the OpenGL ones (getDisplayPlugins).
    std::function<std::vector<std::shared_ptr<DisplayPlugin>>()> makeDisplayPlugins;

    // The presents' progress on that backend's display path. Reads atomics only; any thread.
    std::function<PresentProgress()> presentProgress;

    // The app's arrival gate, for a backend that counts what it makes while a world is presented: true = the
    // loading screen has gone, false = one is up again. Called on the main thread at that moment only (never per
    // frame); with OpenGL the slot is empty.
    std::function<void(bool worldPresented)> noteWorldPresented;

    // The backend's display path lost the view's picture for the rest of this run (ViewLoss). A PLAIN FUNCTION
    // POINTER, filled with the other slots, before the view starts, and never changed while a view runs. Called at
    // most ONCE in a process, from whichever thread saw the loss (the present thread, or the main thread inside a
    // window change), possibly under the display path's own lock: the function must only hand the value to the
    // main thread (a queued call) and return. With OpenGL the slot is null and nothing calls it.
    void (*viewLost)(const ViewLoss& loss) { nullptr };

    // Whether this backend builds shaders made from text at run time (a shader material's own code). OpenGL does;
    // a backend that can't sets it false once, on the main thread, after startBackend has succeeded and before the
    // graphics engine starts (a failed start that falls back to OpenGL leaves it true). Read when a material loads,
    // never per frame or per draw.
    bool buildsTextShaders { true };

    // Whether a snapshot of the second camera's picture can be read back on this backend's display path. OpenGL's
    // can; the same rule as above for a backend whose path can't (such a snapshot is then answered with a null
    // picture). Read when a snapshot is asked for, never per frame or per draw.
    bool secondCameraPictures { true };

    // Whether this backend builds its drawing pipelines ahead of their first draw (entry 57; gpu/BuildAhead.h).
    // OpenGL does not (it has none to build); a backend that does sets it true once, on the main thread, after
    // startBackend has succeeded and before the graphics engine starts. Read when the render tasks are built, when
    // content that asks ahead is made, and at an arrival; never per frame or per draw. False = no list, no drain
    // job, no timer, no ask.
    bool buildsPipelinesAhead { false };
};

// The process's one record. Empty unless another backend than OpenGL was chosen at start-up.
BackendChoice& backendChoice();

}   // namespace gpu

#endif // hifi_gpu_BackendChoice_h
