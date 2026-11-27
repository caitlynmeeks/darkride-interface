//
//  VulkanStartDecision.h
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  THE DECISION OF A START: does this launch try Vulkan, who asked for it (the Vulkan checkbox or the start option),
//  what is stored and said when it does not, and when the start mark (VulkanStartMark.h) may be cleared.
//
//  This file is the RULES ONLY, as plain functions and one small state machine. Nothing here opens a Vulkan
//  library, reads or writes a setting, makes a timer, shows a dialog or ends the app: every outside step is handed
//  in (a function pointer or a plain value), so each rule is tested without a window or a GPU. Its callers are in
//  graphics/GraphicsBackendChoice.cpp.
//
//  Plain C++ for the app's own code on the main thread. Nothing is invokable: no slot, no property, no object of
//  this file is ever handed to a script engine or a QML context. No object with a constructor lives at file scope.
//
#ifndef hifi_VulkanStartDecision_h
#define hifi_VulkanStartDecision_h

#include <cstdint>

#include <QtCore/QString>

#include "VulkanSetting.h"
#include "VulkanSilentEnd.h"
#include "VulkanStartMark.h"

namespace graphics {
namespace startdecision {

// ---- 1. WHAT WAS ASKED, AND THE DECISION -------------------------------------------------------------------------

// The start option's text (--graphics-backend, or the DARKRIDE_GRAPHICS_BACKEND variable: its only two sources).
enum class Asked {
    Nothing,   // no option: the Vulkan checkbox and the start mark decide
    OpenGL,    // "opengl", any case
    Vulkan,    // "vulkan", any case
    Unknown    // anything else that is not empty
};
Asked readAsked(const QString& option);

enum class Who {
    Nobody,
    Tick,     // the Vulkan checkbox, ticked by a person in this version
    Option    // the start option: a kit, a ride, support. No setting is read or stored for it, and no dialog shown
};

enum class Path {
    OpenGL,
    TryVulkan   // by the ordered steps below
};

// What the decision stores, in ONE saved write, before anything else happens.
enum class Store {
    Nothing,
    UntickAndClearMark
};

// Facts of this launch and this build, and the four readers. The readers are handed in so a test can count the
// calls: a start that must not read a key calls none of them. Every pointer must be set.
struct Inputs {
    Asked asked { Asked::Nothing };
    bool launchMakesAView { true };       // false: the launch ends before a view (--protocolVersion <file>)
    bool buildCanRunVulkan { false };     // DARKRIDE_VULKAN_BACKEND
    bool panelsDrawnInVulkan { false };   // this platform's panels and menus are drawn in Vulkan (a constant)
    bool (*tickedForThisVersion)() { nullptr };
    StartMark (*readMark)() { nullptr };
    bool (*markWriterStillRuns)(const StartMark&) { nullptr };
    // The marker of a silent end, READ AND REMOVED in the one call (silentend::take): asked once at most in a
    // decision. Where no such marker is ever left (every system but Windows) it answers "none" and touches nothing.
    silentend::Found (*takeSilentEnd)() { nullptr };
};

struct Decision {
    Path path { Path::OpenGL };
    Who who { Who::Nobody };
    Store store { Store::Nothing };
    BackendStartNotice::Kind notice { BackendStartNotice::Kind::None };
    StartMark mark;                    // the mark that was found, for the notice's details (HungLastTime only)
    silentend::Found silentEnd;        // the marker that was found and counted, for the three SilentEnd notices
    int silentEndCountForThisRun { 1 };   // what a silent end of THIS run writes: 2 only in the run right after one
    bool optionNotKnown { false };     // one log line: the backend asked for is not one this client knows
    bool notPartOfThisBuild { false }; // one log line: Vulkan asked by the option of a build that cannot run it
};

// THE TABLE. In this order:
//  - a launch that makes no view: OpenGL; no key read, nothing stored, whatever the checkbox says.
//  - the option says opengl, or something unknown: OpenGL; no key read, nothing stored.
//  - the option says vulkan: try it (a build that can), for the Option; no key read, nothing stored.
//  - no option, and this platform's panels are not drawn in Vulkan, or the build cannot run it: OpenGL; no key read.
//  - no option, a mark found:
//      its writer still runs (a second launch on the same settings): OpenGL for this launch, nothing stored or said;
//      else: OpenGL, the checkbox unticked and the mark cleared in one saved write, the notice HungLastTime. The
//      marker of a silent end is taken too (so it is removed) and NOT counted: one failure, the start's own words.
//  - no option, no mark: the marker of a silent end is taken, then the checkbox read.
//      no marker: the checkbox off: OpenGL, nothing stored. On: try Vulkan, for the Tick.
//      a marker, the checkbox off (the run that ended had saved its untick): OpenGL, nothing stored, the notice
//        SilentEndLastTimeNowOff.
//      a marker with count 1, the checkbox on: try Vulkan, for the Tick, the notice SilentEndLastTime, and
//        silentEndCountForThisRun = 2: this is the run "right after".
//      a marker with count 2, the checkbox on: OpenGL, the checkbox unticked in one saved write (the same store as
//        for a found mark: clearing a mark that is empty changes nothing), the notice SilentEndAgain.
//    The count lives in the file and in this run's memory only. Any run that ends another way (an ordinary close,
//    a crash, a closing dialog) leaves no marker, so the run after it starts from 1 again: "twice in a row" means
//    two runs one right after the other, and nothing else. It is counted in RUNS, not in time: the run after a
//    silent end writes 2 whenever it ends so, minutes or hours into it.
// No input gives the notice StartedAgainAfterFailure.
Decision decideStart(const Inputs& inputs);

// ---- 2. THE ORDERED STEPS BEFORE THE VIEW (the probe) -----------------------------------------------------------

struct ProbeAnswer {
    bool usable { false };            // a Vulkan library, an instance and a GPU the one rule picks
    bool panelsCanBeDrawn { true };   // the Mac: the picked GPU offers what the panels need. Elsewhere true.
};

// The outside steps. A test stands in for each and SEES what is on disk when the probe is called.
struct EarlySteps {
    bool (*writeMark)(StartStage) { nullptr };      // writeStartMark
    ProbeAnswer (*probe)() { nullptr };             // the first call into a Vulkan library of the process
    void (*untickAndClearMarkSaved)() { nullptr };  // both in one saved write
};

struct EarlyResult {
    bool vulkanChosen { false };
    BackendStartNotice::Kind notice { BackendStartNotice::Kind::None };
};

// For a decision whose path is TryVulkan.
//  The Tick: the mark is written FIRST ("probe"). Not on disk = OpenGL, the probe is never called, the checkbox is
//  NOT unticked (nothing of Vulkan's failed), the notice SettingsNotSaved. Then the probe: not usable, or the panels
//  cannot be drawn = OpenGL in this launch, untick + clear in one saved write, the notice NoVulkanHere.
//  The Option: no mark, no untick, no notice; the probe's refusals give OpenGL in this launch all the same.
EarlyResult runEarlySteps(Who who, const EarlySteps& steps);

// ---- 3. THE VIEW'S START FAILED ---------------------------------------------------------------------------------

enum class ViewFailure {
    Clean,                  // nothing left behind
    DeviceStoppedAnswering  // the start has taken nothing down: the launch cannot go on
};

// What to do, in this order: untick + save; the alert; clear the mark; then go on with OpenGL or end the launch.
struct ViewFailurePlan {
    bool untickAndSave { false };
    bool clearMarkInThatSave { false };   // with the untick, one saved write (the launch goes on, on OpenGL)
    bool showSystemAlert { false };       // the Mac's own alert; the mark is cleared (saved) ONLY if it returns shown
    bool endLaunch { false };             // exit code EXIT_CODE_AFTER_LOSS; otherwise this launch goes on with OpenGL
    BackendStartNotice::Kind notice { BackendStartNotice::Kind::None };
};

// panelsAlreadyOnMetal: this launch's panels were switched away from OpenGL before the view's start (the Mac), so
// there is no OpenGL to go back to. personThere: false for a start with --testScript. An Option start never gets an
// alert, an untick or a notice, and on the Mac it ends the launch instead of an OpenGL view over Metal panels.
ViewFailurePlan planAfterViewFailure(Who who, ViewFailure failure, bool panelsAlreadyOnMetal, bool personThere);

// ---- 4. THE 2D LAYER'S OWN PANEL COULD NOT START (found later, by the watch below) -------------------------------

struct PanelFailurePlan {
    bool untickAndSave { false };
    bool askClosingDialog { false };   // noteStartCannotGoOn; the mark is cleared after the dialog's button
    bool closeAtOnce { false };        // one line, exit code EXIT_CODE_AFTER_LOSS, the mark left
};

// The closing dialog is asked ONLY for a Tick start with a person there, before any world was asked for and before
// the microphone started, and with something connected to show it. Everything else closes at once.
PanelFailurePlan planAfterPanelFailure(Who who, bool personThere, bool worldAskedFor, bool microphoneStarted,
                                       bool dialogHasReceiver);

// ---- 5. THE WATCH: when the mark may be cleared ------------------------------------------------------------------

// A platform or a start that has no such state to ask (its panels are not drawn in the view) passes Good: NotKnown
// would keep rule (a) from ever being met.
enum class PanelState {
    NotKnown,
    Good,
    Failed
};

// A started view is watched by ONE main-thread timer, four ticks a second. This class is that timer's memory and
// rules; the timer, the loads and the clears are the caller's. "finished" is gpu::vk::lastFinishedFrame() as the
// caller just loaded it: it only rises, and only for a frame that was drawn, handed over and finished on the GPU.
//
// RULE (a): the mark is cleared after TICKS_TO_CLEAR ticks that each read a rise (five seconds), with the 2D
// layer's panel state known good. The count starts again only after ZERO_TICKS_TO_RESTART ticks in a row with no
// rise (a minimised window presents twice a second and still passes).
class StartWatch {
public:
    static constexpr int TICKS_A_SECOND = 4;
    static constexpr int TICKS_TO_CLEAR = 20;
    static constexpr int ZERO_TICKS_TO_RESTART = 4;
    static constexpr int LIMIT_TICKS = 120 * TICKS_A_SECOND;
    static constexpr uint64_t FRAMES_FOR_A_QUIT = 20;

    enum class State {
        NotBegun,
        Watching,      // the timer is alive
        Cleared,       // rule (a) was met, or the single shot cleared, for a Tick start: its mark is gone
        PanelFailed,   // the timer is gone; planAfterPanelFailure says what follows (read by a tick), or nothing
                       // does (read by the single shot or by the quit's own tick): the mark is left either way
        GaveUp,        // the limit: the timer is gone, the mark left
        ShotPending,   // the arrival gate ended the timer before rule (a); one single shot is still to fire
        ShotLeft,      // the single shot fired and left the mark
        Ended          // a loss or a closing path ended it, or an Option start's watch is over: no mark is touched
    };

    // What the caller does after a tick.
    enum class TickAnswer {
        GoOn,
        ClearMark,     // a Tick start ONLY: cleared unwaited; the timer is stopped and deleted
        EndTimer,      // an Option start at the same point: the timer is stopped and deleted and NO MARK IS TOUCHED.
                       // A mark can be on disk then (a ticked start hung, the next start asked by the option): it
                       // waits for the next plain start, so an Option start never gets the answer ClearMark.
        PanelFailed,   // the timer is stopped and deleted
        GaveUp         // the timer is stopped and deleted
    };

    // The view has started. finished: the number at this moment.
    void begin(Who who, uint64_t finished);

    TickAnswer tick(uint64_t finished, PanelState panel);

    // THE ARRIVAL GATE (a world is presented): the timer is stopped and deleted by the caller whatever the answer.
    // The answer is the milliseconds after which ONE single shot fires, or -1 for none: rule (a) is met already,
    // the watch has ended, or the start was the Option's (no mark: no single shot, so no kit or ride ever has one).
    int gate();

    // The single shot fired. True = clear the mark (unwaited): the number rose since the timer's last tick AND the
    // panel state is good. False = leave it; nothing else is done (after the gate nothing here may close the app).
    // A panel state read as FAILED here ends the watch as PanelFailed: the mark stays whatever a quit reads later.
    bool shotFired(uint64_t finished, PanelState panel);

    // A loss, or the app closing by another path: the timer and a pending single shot go; THE MARK IS LEFT, also
    // by the quit that follows (a watch that gave up, or whose single shot left the mark, is ended here too, so
    // rule (b) can no longer clear for it).
    void end();

    // RULE (b): a clean quit asked by the person. True = clear the mark with the quit's own save. The caller runs
    // one tick() with the number it has just loaded BEFORE it asks (a main thread that was held up may be asking
    // on ticks older than a second). Never true for an Option start. Only when frames
    // were finishing RECENTLY, at least FRAMES_FOR_A_QUIT finished in this run, and the panel state has not failed:
    //   Watching: a rise was read within the last ZERO_TICKS_TO_RESTART ticks;
    //   GaveUp or ShotLeft: the number now is above the one held when the watch gave up or the shot left it;
    //   ShotPending: never (its ticks stopped at the gate and may be seconds old);
    //   anything else: nothing to clear.
    bool quitClearsMark(uint64_t finished, PanelState panel) const;

    // THE QUIT, WHOLE: what the app's quit calls, once, with the number and the panel state it has just loaded.
    // It runs the one tick() a still-watching quit owes and ACTS ON THAT TICK'S ANSWER, then asks rule (b):
    //   the tick answered ClearMark (the quit's tick was the last rise needed): Clear, once;
    //   the tick answered PanelFailed or GaveUp, or the Option's EndTimer: Leave (a failed panel found at the quit
    //   gets no closing dialog: the app is closing already, and the mark stays for the next start);
    //   otherwise quitClearsMark() decides.
    // Whatever the answer, the watch is ended: the caller stops and deletes its timer and a pending single shot.
    enum class QuitAnswer {
        Leave,
        Clear    // with the quit's own settings save: an unwaited clear, nothing else
    };
    QuitAnswer quit(uint64_t finished, PanelState panel);

    State state() const { return _state; }
    Who who() const { return _who; }
    int ticksThatRose() const { return _rises; }

private:
    State _state { State::NotBegun };
    Who _who { Who::Nobody };
    uint64_t _begunAt { 0 };     // the number when the view started
    uint64_t _last { 0 };        // the number at the last tick (or held at GaveUp / ShotLeft)
    int _rises { 0 };            // ticks that read a rise, since the count last started
    int _zeroRun { 0 };          // ticks in a row with no rise
    int _ticks { 0 };            // all ticks, for the limit
    bool _everRose { false };
};

}   // namespace startdecision
}   // namespace graphics

#endif // hifi_VulkanStartDecision_h
