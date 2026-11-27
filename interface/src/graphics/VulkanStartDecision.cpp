//
//  VulkanStartDecision.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See VulkanStartDecision.h. Rules only: no setting, no file, no timer, no Vulkan, no dialog. No object with a
//  constructor lives at file scope here.
//
#include "VulkanStartDecision.h"

using namespace graphics;
using namespace graphics::startdecision;

Asked graphics::startdecision::readAsked(const QString& option) {
    if (option.isEmpty()) {
        return Asked::Nothing;
    }
    if (option.compare(QLatin1String("opengl"), Qt::CaseInsensitive) == 0) {
        return Asked::OpenGL;
    }
    if (option.compare(QLatin1String("vulkan"), Qt::CaseInsensitive) == 0) {
        return Asked::Vulkan;
    }
    return Asked::Unknown;
}

Decision graphics::startdecision::decideStart(const Inputs& inputs) {
    Decision decision;   // OpenGL, nobody, nothing stored, nothing said
    if (!inputs.launchMakesAView) {
        return decision;
    }
    switch (inputs.asked) {
        case Asked::OpenGL:
            return decision;
        case Asked::Unknown:
            decision.optionNotKnown = true;
            return decision;
        case Asked::Vulkan:
            if (!inputs.buildCanRunVulkan) {
                decision.notPartOfThisBuild = true;
                return decision;
            }
            decision.path = Path::TryVulkan;
            decision.who = Who::Option;
            return decision;
        case Asked::Nothing:
            break;
    }
    // Nothing asked. Where a tick could never start Vulkan, neither key is read.
    if (!inputs.buildCanRunVulkan || !inputs.panelsDrawnInVulkan) {
        return decision;
    }
    // THE MARK FIRST, whatever the checkbox says: a start that ended with the device not answering leaves a mark
    // beside a checkbox it has already unticked.
    const StartMark mark = inputs.readMark();
    if (mark.found) {
        if (inputs.markWriterStillRuns(mark)) {
            return decision;   // another launch of this app is in its own start: quiet OpenGL, nothing touched
        }
        // both found: the start's own dialog only. The marker is taken, so it is gone, and not counted.
        inputs.takeSilentEnd();
        decision.store = Store::UntickAndClearMark;
        decision.notice = BackendStartNotice::Kind::HungLastTime;
        decision.mark = mark;
        return decision;
    }
    // THE MARKER OF A SILENT END, read and removed in this one call, then the checkbox.
    const silentend::Found silentEnd = inputs.takeSilentEnd();
    const bool ticked = inputs.tickedForThisVersion();
    if (silentEnd.found) {
        decision.silentEnd = silentEnd;
        if (!ticked) {
            decision.notice = BackendStartNotice::Kind::SilentEndLastTimeNowOff;
            return decision;
        }
        if (silentEnd.count >= 2) {
            decision.store = Store::UntickAndClearMark;
            decision.notice = BackendStartNotice::Kind::SilentEndAgain;
            return decision;
        }
        decision.notice = BackendStartNotice::Kind::SilentEndLastTime;
        decision.silentEndCountForThisRun = 2;
    }
    if (!ticked) {
        return decision;
    }
    decision.path = Path::TryVulkan;
    decision.who = Who::Tick;
    return decision;
}

EarlyResult graphics::startdecision::runEarlySteps(Who who, const EarlySteps& steps) {
    EarlyResult result;
    if (who == Who::Nobody) {
        return result;
    }
    const bool ticked = (who == Who::Tick);
    if (ticked && !steps.writeMark(StartStage::Probe)) {
        // Vulkan is never touched without a mark on disk. The checkbox stays as the person left it.
        result.notice = BackendStartNotice::Kind::SettingsNotSaved;
        return result;
    }
    const ProbeAnswer found = steps.probe();
    if (!found.usable || !found.panelsCanBeDrawn) {
        if (ticked) {
            steps.untickAndClearMarkSaved();
            result.notice = BackendStartNotice::Kind::NoVulkanHere;
        }
        return result;
    }
    result.vulkanChosen = true;
    return result;
}

ViewFailurePlan graphics::startdecision::planAfterViewFailure(Who who, ViewFailure failure, bool panelsAlreadyOnMetal,
                                                              bool personThere) {
    ViewFailurePlan plan;
    const bool ticked = (who == Who::Tick);
    if (failure == ViewFailure::DeviceStoppedAnswering) {
        // the launch ends; THE MARK IS LEFT, so the next start says it
        plan.untickAndSave = ticked;
        plan.endLaunch = true;
        return plan;
    }
    if (!panelsAlreadyOnMetal) {
        // OpenGL in this launch, said in this launch
        if (ticked) {
            plan.untickAndSave = true;
            plan.clearMarkInThatSave = true;
            plan.notice = BackendStartNotice::Kind::CouldNotStart;
        }
        return plan;
    }
    // The panels are Metal's already: there is no OpenGL to go back to. The launch ends, for the Option too (never
    // an OpenGL view over Metal panels).
    plan.endLaunch = true;
    if (ticked) {
        plan.untickAndSave = true;
        plan.showSystemAlert = personThere;   // nobody there: one log line, the mark left, the next start says it
    }
    return plan;
}

PanelFailurePlan graphics::startdecision::planAfterPanelFailure(Who who, bool personThere, bool worldAskedFor,
                                                                bool microphoneStarted, bool dialogHasReceiver) {
    PanelFailurePlan plan;
    plan.untickAndSave = (who == Who::Tick);
    if (who == Who::Tick && personThere && !worldAskedFor && !microphoneStarted && dialogHasReceiver) {
        plan.askClosingDialog = true;
    } else {
        plan.closeAtOnce = true;
    }
    return plan;
}

void StartWatch::begin(Who who, uint64_t finished) {
    _state = State::Watching;
    _who = who;
    _begunAt = finished;
    _last = finished;
    _rises = 0;
    _zeroRun = 0;
    _ticks = 0;
    _everRose = false;
}

StartWatch::TickAnswer StartWatch::tick(uint64_t finished, PanelState panel) {
    if (_state != State::Watching) {
        return TickAnswer::GoOn;   // a tick that was already under way when the watch ended: nothing
    }
    ++_ticks;
    if (finished > _last) {
        ++_rises;
        _zeroRun = 0;
        _everRose = true;
    } else {
        ++_zeroRun;
        if (_zeroRun >= ZERO_TICKS_TO_RESTART) {
            _rises = 0;   // a whole second with no frame finished: the count starts again
        }
    }
    _last = finished;
    if (panel == PanelState::Failed) {
        _state = State::PanelFailed;
        return TickAnswer::PanelFailed;
    }
    if (_rises >= TICKS_TO_CLEAR && panel == PanelState::Good) {
        if (_who != Who::Tick) {
            _state = State::Ended;   // an Option start: its timer is over; a mark on disk is not its to clear
            return TickAnswer::EndTimer;
        }
        _state = State::Cleared;
        return TickAnswer::ClearMark;
    }
    if (_ticks >= LIMIT_TICKS) {
        _state = State::GaveUp;   // _last is the number held from here on
        return TickAnswer::GaveUp;
    }
    return TickAnswer::GoOn;
}

int StartWatch::gate() {
    if (_state != State::Watching) {
        return -1;
    }
    if (_who != Who::Tick) {
        _state = State::Ended;   // no mark, so nothing to clear later: no single shot
        return -1;
    }
    _state = State::ShotPending;
    const int missing = TICKS_TO_CLEAR - _rises;
    return (missing > 1 ? missing : 1) * (1000 / TICKS_A_SECOND);
}

bool StartWatch::shotFired(uint64_t finished, PanelState panel) {
    if (_state != State::ShotPending) {
        return false;
    }
    if (panel == PanelState::Failed) {
        // The mark is left FOR GOOD: no clean quit later may clear it (the caller holds no panel state to ask by
        // then). Nothing else is done here: after the gate nothing of this work may close the app.
        _state = State::PanelFailed;
        return false;
    }
    if (finished > _last && panel == PanelState::Good) {
        _state = State::Cleared;
        return true;
    }
    _state = State::ShotLeft;
    _last = finished;   // held: a clean quit later clears only if frames finished after this
    return false;
}

void StartWatch::end() {
    // from every state that could still clear a mark later: a watch that gave up or whose single shot left the
    // mark would otherwise let the quit that follows a loss clear it
    if (_state == State::Watching || _state == State::ShotPending || _state == State::GaveUp || _state == State::ShotLeft) {
        _state = State::Ended;
    }
}

bool StartWatch::quitClearsMark(uint64_t finished, PanelState panel) const {
    if (_who != Who::Tick || panel == PanelState::Failed) {
        return false;
    }
    if (finished < _begunAt || finished - _begunAt < FRAMES_FOR_A_QUIT) {
        return false;
    }
    switch (_state) {
        case State::Watching:
            return _everRose && _zeroRun < ZERO_TICKS_TO_RESTART;
        case State::GaveUp:
        case State::ShotLeft:
            return finished > _last;
        case State::NotBegun:
        case State::Cleared:
        case State::PanelFailed:
        case State::ShotPending:
        case State::Ended:
            return false;
    }
    return false;
}

StartWatch::QuitAnswer StartWatch::quit(uint64_t finished, PanelState panel) {
    QuitAnswer answer = QuitAnswer::Leave;
    if (_state == State::Watching) {
        switch (tick(finished, panel)) {
            case TickAnswer::ClearMark:
                answer = QuitAnswer::Clear;   // _state is Cleared: nothing below clears a second time
                break;
            case TickAnswer::GoOn:
                answer = quitClearsMark(finished, panel) ? QuitAnswer::Clear : QuitAnswer::Leave;
                break;
            case TickAnswer::EndTimer:
            case TickAnswer::PanelFailed:
            case TickAnswer::GaveUp:
                break;   // Leave. (GaveUp at this very tick: nothing has finished since the number it holds.)
        }
    } else if (quitClearsMark(finished, panel)) {
        answer = QuitAnswer::Clear;
    }
    if (answer == QuitAnswer::Clear) {
        _state = State::Cleared;
    } else if (_state == State::Watching || _state == State::ShotPending) {
        _state = State::Ended;   // the timer and a pending single shot are gone; the other states say what they found
    }
    return answer;
}
