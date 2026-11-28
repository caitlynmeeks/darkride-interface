//
//  VulkanStartDecisionTests.cpp
//  tests/vulkan-start-decision/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "VulkanStartDecisionTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>

#include <cstring>

#include <BuildInfo.h>

#include <graphics/VulkanLossReport.h>
#include <graphics/VulkanSilentEnd.h>
#include <graphics/VulkanStartDecision.h>

QTEST_GUILESS_MAIN(VulkanStartDecisionTests)

using namespace graphics;
using namespace graphics::startdecision;
using Kind = graphics::BackendStartNotice::Kind;

namespace {

// ---- the stand-ins: plain values of this file, set by each row ----

bool standInTicked = false;
bool standInMarkFound = false;
bool standInWriterRuns = false;
int tickReads = 0;
int markReads = 0;
int writerAsks = 0;

bool readTick() {
    ++tickReads;
    return standInTicked;
}

StartMark readMark() {
    ++markReads;
    StartMark mark;
    mark.found = standInMarkFound;
    if (mark.found) {
        mark.stage = QStringLiteral("frame");
        mark.processId = 4242;
    }
    return mark;
}

bool writerRuns(const StartMark&) {
    ++writerAsks;
    return standInWriterRuns;
}

// The marker of a silent end, as a stand-in "disk": 0 = no file, 1 or 2 = a marker with that count. Taking it
// removes it, as silentend::take does.
int standInSilentEndOnDisk = 0;
int silentEndTakes = 0;

silentend::Found takeSilentEnd() {
    ++silentEndTakes;
    silentend::Found found;
    if (standInSilentEndOnDisk != 0) {
        found.found = true;
        found.count = standInSilentEndOnDisk;
        found.time = 1795000000;
        standInSilentEndOnDisk = 0;
    }
    return found;
}

// One run by the checkbox, as the rules see it: the start's decision, then how the run ended. A silent end writes
// the count the decision gave this run, and only a run that tried Vulkan can end so; every other end writes nothing.
// What the decision stores (the untick) is applied to the stand-in tick.
Decision oneRun(bool endsSilently) {
    Inputs inputs;
    inputs.asked = Asked::Nothing;
    inputs.launchMakesAView = true;
    inputs.buildCanRunVulkan = true;
    inputs.panelsDrawnInVulkan = true;
    inputs.tickedForThisVersion = &readTick;
    inputs.readMark = &readMark;
    inputs.markWriterStillRuns = &writerRuns;
    inputs.takeSilentEnd = &takeSilentEnd;
    const Decision decision = decideStart(inputs);
    if (decision.store == Store::UntickAndClearMark) {
        standInTicked = false;
        standInMarkFound = false;
    }
    if (endsSilently && decision.path == Path::TryVulkan) {
        standInSilentEndOnDisk = decision.silentEndCountForThisRun;
    }
    return decision;
}

Inputs inputsFor(Asked asked) {
    Inputs inputs;
    inputs.asked = asked;
    inputs.launchMakesAView = true;
    inputs.buildCanRunVulkan = true;
    inputs.panelsDrawnInVulkan = true;
    inputs.tickedForThisVersion = &readTick;
    inputs.readMark = &readMark;
    inputs.markWriterStillRuns = &writerRuns;
    inputs.takeSilentEnd = &takeSilentEnd;
    return inputs;
}

// the ordered steps' stand-ins
bool standInWriteWorks = true;
bool markOnDisk = false;            // what the stand-in writer has "written"
bool markOnDiskAtTheProbe = false;  // what the stand-in probe SAW when it was called
int probeCalls = 0;
int unticks = 0;
ProbeAnswer standInProbe;
QList<StartStage> stagesWritten;

bool writeMark(StartStage stage) {
    if (!standInWriteWorks) {
        return false;
    }
    stagesWritten << stage;
    markOnDisk = true;
    return true;
}

bool writeMarkThatDoesNothing(StartStage) {
    return true;   // D2's control: says yes, writes nothing
}

ProbeAnswer probe() {
    ++probeCalls;
    markOnDiskAtTheProbe = markOnDisk;
    return standInProbe;
}

void untickAndClear() {
    ++unticks;
    markOnDisk = false;
}

EarlySteps earlySteps() {
    EarlySteps steps;
    steps.writeMark = &writeMark;
    steps.probe = &probe;
    steps.untickAndClearMarkSaved = &untickAndClear;
    return steps;
}

// a watch begun for a ticked start, with the finished-frame number at 0
StartWatch tickedWatch() {
    StartWatch watch;
    watch.begin(Who::Tick, 0);
    return watch;
}

// `count` ticks, each one frame further: the answer of the last
StartWatch::TickAnswer risingTicks(StartWatch& watch, uint64_t& finished, int count, PanelState panel = PanelState::Good) {
    StartWatch::TickAnswer answer = StartWatch::TickAnswer::GoOn;
    for (int i = 0; i < count; ++i) {
        answer = watch.tick(++finished, panel);
    }
    return answer;
}

// `count` ticks with no frame finished since the one before
StartWatch::TickAnswer stillTicks(StartWatch& watch, uint64_t finished, int count, PanelState panel = PanelState::Good) {
    StartWatch::TickAnswer answer = StartWatch::TickAnswer::GoOn;
    for (int i = 0; i < count; ++i) {
        answer = watch.tick(finished, panel);
    }
    return answer;
}

}   // namespace

void VulkanStartDecisionTests::init() {
    standInTicked = false;
    standInMarkFound = false;
    standInWriterRuns = false;
    tickReads = markReads = writerAsks = 0;
    standInSilentEndOnDisk = 0;
    silentEndTakes = 0;
    standInWriteWorks = true;
    markOnDisk = false;
    markOnDiskAtTheProbe = false;
    probeCalls = 0;
    unticks = 0;
    standInProbe = ProbeAnswer();
    standInProbe.usable = true;
    stagesWritten.clear();
}

void VulkanStartDecisionTests::testTheOptionsText() {
    QCOMPARE(readAsked(QString()), Asked::Nothing);
    QCOMPARE(readAsked(QStringLiteral("opengl")), Asked::OpenGL);
    QCOMPARE(readAsked(QStringLiteral("OpenGL")), Asked::OpenGL);
    QCOMPARE(readAsked(QStringLiteral("vulkan")), Asked::Vulkan);
    QCOMPARE(readAsked(QStringLiteral("VULKAN")), Asked::Vulkan);
    QCOMPARE(readAsked(QStringLiteral("metal")), Asked::Unknown);
    QCOMPARE(readAsked(QStringLiteral(" vulkan")), Asked::Unknown);
    QCOMPARE(readAsked(QStringLiteral("vulkan2")), Asked::Unknown);
}

// D1 + D10: every option x tick x mark x writer x the three launch facts. Each answer is checked against the table
// written out again here, and none carries StartedAgainAfterFailure.
void VulkanStartDecisionTests::testTheWholeTable() {
    const Asked everyAsked[] = { Asked::Nothing, Asked::OpenGL, Asked::Vulkan, Asked::Unknown };
    int walked = 0;
    for (const Asked asked : everyAsked) {
        for (int bits = 0; bits < 256; ++bits) {
            // bits 64 and 128: the marker of a silent end on the stand-in disk: none, count 1, count 2 (both bits
            // = count 2 again, so every bit pattern is a row)
            const int silentEndBefore = (bits & 128) ? 2 : ((bits & 64) ? 1 : 0);
            standInSilentEndOnDisk = silentEndBefore;
            standInTicked = bits & 1;
            standInMarkFound = bits & 2;
            standInWriterRuns = bits & 4;
            Inputs inputs = inputsFor(asked);
            inputs.launchMakesAView = bits & 8;
            inputs.buildCanRunVulkan = bits & 16;
            inputs.panelsDrawnInVulkan = bits & 32;
            const Decision decision = decideStart(inputs);
            ++walked;

            QVERIFY(decision.notice != Kind::StartedAgainAfterFailure);
            QVERIFY(decision.notice == Kind::None || decision.notice == Kind::HungLastTime
                    || decision.notice == Kind::SilentEndLastTime || decision.notice == Kind::SilentEndAgain
                    || decision.notice == Kind::SilentEndLastTimeNowOff);

            Path path = Path::OpenGL;
            Who who = Who::Nobody;
            Store store = Store::Nothing;
            Kind notice = Kind::None;
            int countForThisRun = 1;
            bool taken = false;   // the marker is read and removed
            if (inputs.launchMakesAView) {
                if (asked == Asked::Vulkan && inputs.buildCanRunVulkan) {
                    path = Path::TryVulkan;
                    who = Who::Option;
                } else if (asked == Asked::Nothing && inputs.buildCanRunVulkan && inputs.panelsDrawnInVulkan) {
                    if (standInMarkFound) {
                        if (!standInWriterRuns) {
                            store = Store::UntickAndClearMark;
                            notice = Kind::HungLastTime;
                            taken = true;   // removed, never counted
                        }
                    } else {
                        taken = true;
                        if (silentEndBefore == 0) {
                            if (standInTicked) {
                                path = Path::TryVulkan;
                                who = Who::Tick;
                            }
                        } else if (!standInTicked) {
                            notice = Kind::SilentEndLastTimeNowOff;
                        } else if (silentEndBefore == 1) {
                            path = Path::TryVulkan;
                            who = Who::Tick;
                            notice = Kind::SilentEndLastTime;
                            countForThisRun = 2;
                        } else {
                            store = Store::UntickAndClearMark;
                            notice = Kind::SilentEndAgain;
                        }
                    }
                }
            }
            QCOMPARE(standInSilentEndOnDisk, taken ? 0 : silentEndBefore);
            QCOMPARE(decision.silentEndCountForThisRun, countForThisRun);
            QCOMPARE(decision.silentEnd.found, notice == Kind::SilentEndLastTime || notice == Kind::SilentEndAgain
                                               || notice == Kind::SilentEndLastTimeNowOff);
            QCOMPARE(decision.path, path);
            QCOMPARE(decision.who, who);
            QCOMPARE(decision.store, store);
            QCOMPARE(decision.notice, notice);
            QCOMPARE(decision.mark.found, notice == Kind::HungLastTime);
            QCOMPARE(decision.optionNotKnown, inputs.launchMakesAView && asked == Asked::Unknown);
            QCOMPARE(decision.notPartOfThisBuild, inputs.launchMakesAView && asked == Asked::Vulkan && !inputs.buildCanRunVulkan);
        }
    }
    QCOMPARE(walked, 1024);
}

// D4, D11: opengl, vulkan and nonsense by the option read neither key, whatever is stored, and store nothing.
void VulkanStartDecisionTests::testAnOptionStartReadsNoKey() {
    standInTicked = true;
    standInMarkFound = true;
    for (const Asked asked : { Asked::OpenGL, Asked::Vulkan, Asked::Unknown }) {
        const Decision decision = decideStart(inputsFor(asked));
        QCOMPARE(decision.store, Store::Nothing);
        QCOMPARE(decision.notice, Kind::None);
    }
    QCOMPARE(tickReads, 0);
    QCOMPARE(markReads, 0);
    QCOMPARE(writerAsks, 0);
    QCOMPARE(decideStart(inputsFor(Asked::Vulkan)).who, Who::Option);
    // control: with nothing asked the same stored values ARE read
    decideStart(inputsFor(Asked::Nothing));
    QCOMPARE(markReads, 1);
}

// D15
void VulkanStartDecisionTests::testALaunchWithoutAViewReadsNoKey() {
    standInTicked = true;
    Inputs inputs = inputsFor(Asked::Nothing);
    inputs.launchMakesAView = false;
    const Decision decision = decideStart(inputs);
    QCOMPARE(decision.path, Path::OpenGL);
    QCOMPARE(tickReads + markReads + writerAsks, 0);
    // control: the same launch with a view reads, and tries
    inputs.launchMakesAView = true;
    QCOMPARE(decideStart(inputs).path, Path::TryVulkan);
    QCOMPARE(tickReads, 1);
    QCOMPARE(markReads, 1);
}

void VulkanStartDecisionTests::testNoKeyIsReadWhereTheTickCouldNotStartVulkan() {
    standInTicked = true;
    standInMarkFound = true;
    Inputs inputs = inputsFor(Asked::Nothing);
    inputs.panelsDrawnInVulkan = false;
    QCOMPARE(decideStart(inputs).path, Path::OpenGL);
    QCOMPARE(decideStart(inputs).store, Store::Nothing);
    inputs.panelsDrawnInVulkan = true;
    inputs.buildCanRunVulkan = false;
    QCOMPARE(decideStart(inputs).path, Path::OpenGL);
    QCOMPARE(tickReads + markReads + writerAsks, 0);
}

// D13
void VulkanStartDecisionTests::testTheCheckboxOffReadsTwoKeysAndStoresNothing() {
    const Decision decision = decideStart(inputsFor(Asked::Nothing));
    QCOMPARE(decision.path, Path::OpenGL);
    QCOMPARE(decision.store, Store::Nothing);
    QCOMPARE(decision.notice, Kind::None);
    QCOMPARE(markReads, 1);
    QCOMPARE(tickReads, 1);
    QCOMPARE(writerAsks, 0);
}

// D3, D7 (the decision after a launch that left its mark), D8 (the start after that one)
void VulkanStartDecisionTests::testAFoundMarkStopsTheTry() {
    standInTicked = true;
    standInMarkFound = true;
    const Decision decision = decideStart(inputsFor(Asked::Nothing));
    QCOMPARE(decision.path, Path::OpenGL);
    QCOMPARE(decision.who, Who::Nobody);
    QCOMPARE(decision.store, Store::UntickAndClearMark);
    QCOMPARE(decision.notice, Kind::HungLastTime);
    QCOMPARE(decision.mark.stage, QStringLiteral("frame"));
    QCOMPARE(tickReads, 0);   // the tick is not even asked: the mark decides
    // the same with the checkbox off already (the launch that ended with the device not answering unticked it)
    standInTicked = false;
    QCOMPARE(decideStart(inputsFor(Asked::Nothing)).notice, Kind::HungLastTime);
    // D8: what that decision stored is now in the settings (unticked, no mark): the third start is silent
    standInMarkFound = false;
    const Decision third = decideStart(inputsFor(Asked::Nothing));
    QCOMPARE(third.path, Path::OpenGL);
    QCOMPARE(third.notice, Kind::None);
    QCOMPARE(third.store, Store::Nothing);
    // control: no mark and the checkbox on = the try
    standInTicked = true;
    QCOMPARE(decideStart(inputsFor(Asked::Nothing)).path, Path::TryVulkan);
}

// D16
void VulkanStartDecisionTests::testAFoundMarkWhoseWriterStillRuns() {
    standInTicked = true;
    standInMarkFound = true;
    standInWriterRuns = true;
    const Decision decision = decideStart(inputsFor(Asked::Nothing));
    QCOMPARE(decision.path, Path::OpenGL);
    QCOMPARE(decision.store, Store::Nothing);
    QCOMPARE(decision.notice, Kind::None);
    QCOMPARE(writerAsks, 1);
    // control: the writer gone
    standInWriterRuns = false;
    QCOMPARE(decideStart(inputsFor(Asked::Nothing)).notice, Kind::HungLastTime);
}

// D2: the probe is called with the mark on disk. Control: a writer that writes nothing = the probe sees none.
void VulkanStartDecisionTests::testTheProbeFindsTheMarkWritten() {
    const EarlyResult result = runEarlySteps(Who::Tick, earlySteps());
    QVERIFY(result.vulkanChosen);
    QCOMPARE(result.notice, Kind::None);
    QCOMPARE(probeCalls, 1);
    QVERIFY(markOnDiskAtTheProbe);
    QCOMPARE(stagesWritten.size(), 1);
    QVERIFY(stagesWritten.first() == StartStage::Probe);
    QVERIFY(markOnDisk);   // left standing: only the watch or a fall-back clears it
    QCOMPARE(unticks, 0);

    init();
    EarlySteps steps = earlySteps();
    steps.writeMark = &writeMarkThatDoesNothing;
    runEarlySteps(Who::Tick, steps);
    QCOMPARE(probeCalls, 1);
    QVERIFY(!markOnDiskAtTheProbe);   // the control is red where the first half is green
}

// D20 (and D9): no mark on disk = Vulkan is never touched; the checkbox stays; its own notice.
void VulkanStartDecisionTests::testAMarkThatCannotBeWritten() {
    standInWriteWorks = false;
    const EarlyResult result = runEarlySteps(Who::Tick, earlySteps());
    QVERIFY(!result.vulkanChosen);
    QCOMPARE(result.notice, Kind::SettingsNotSaved);
    QCOMPARE(probeCalls, 0);
    QCOMPARE(unticks, 0);
    // an option start writes no mark, so a disk that cannot be written does not stop it
    const EarlyResult byOption = runEarlySteps(Who::Option, earlySteps());
    QVERIFY(byOption.vulkanChosen);
    QCOMPARE(probeCalls, 1);
    QVERIFY(stagesWritten.isEmpty());
}

// D6 (the probe's fall-backs), D17 (an option start: OpenGL before the panels are switched, nothing stored or said)
void VulkanStartDecisionTests::testTheProbesRefusals() {
    for (int which = 0; which < 2; ++which) {
        init();
        standInProbe.usable = (which == 1);
        standInProbe.panelsCanBeDrawn = (which == 0);
        const EarlyResult ticked = runEarlySteps(Who::Tick, earlySteps());
        QVERIFY(!ticked.vulkanChosen);
        QCOMPARE(ticked.notice, Kind::NoVulkanHere);
        QCOMPARE(unticks, 1);
        QVERIFY(!markOnDisk);   // cleared in the untick's own saved write

        init();
        standInProbe.usable = (which == 1);
        standInProbe.panelsCanBeDrawn = (which == 0);
        const EarlyResult byOption = runEarlySteps(Who::Option, earlySteps());
        QVERIFY(!byOption.vulkanChosen);
        QCOMPARE(byOption.notice, Kind::None);
        QCOMPARE(unticks, 0);
        QVERIFY(stagesWritten.isEmpty());
    }
    // nobody asked: nothing runs
    init();
    QVERIFY(!runEarlySteps(Who::Nobody, earlySteps()).vulkanChosen);
    QCOMPARE(probeCalls, 0);
}

// D6 (the view's fall-backs), D7 (the device stopped answering leaves the mark), D17
void VulkanStartDecisionTests::testAViewThatCannotStart() {
    // the device stopped answering: the launch ends, the mark is LEFT, on every platform
    for (const bool onMetal : { false, true }) {
        const ViewFailurePlan ticked = planAfterViewFailure(Who::Tick, ViewFailure::DeviceStoppedAnswering, onMetal, true);
        QVERIFY(ticked.untickAndSave && ticked.endLaunch);
        QVERIFY(!ticked.clearMarkInThatSave && !ticked.showSystemAlert);
        QCOMPARE(ticked.notice, Kind::None);
        const ViewFailurePlan byOption = planAfterViewFailure(Who::Option, ViewFailure::DeviceStoppedAnswering, onMetal, true);
        QVERIFY(byOption.endLaunch);
        QVERIFY(!byOption.untickAndSave && !byOption.clearMarkInThatSave && !byOption.showSystemAlert);
    }
    // a clean failure with the panels still on OpenGL (Windows): this launch goes on, on OpenGL, and says so
    const ViewFailurePlan windows = planAfterViewFailure(Who::Tick, ViewFailure::Clean, false, true);
    QVERIFY(windows.untickAndSave && windows.clearMarkInThatSave);
    QVERIFY(!windows.endLaunch && !windows.showSystemAlert);
    QCOMPARE(windows.notice, Kind::CouldNotStart);
    const ViewFailurePlan windowsOption = planAfterViewFailure(Who::Option, ViewFailure::Clean, false, true);
    QVERIFY(!windowsOption.untickAndSave && !windowsOption.clearMarkInThatSave && !windowsOption.endLaunch);
    QCOMPARE(windowsOption.notice, Kind::None);
    // a clean failure with the panels on Metal already (the Mac): the launch ENDS, never OpenGL after the switch
    const ViewFailurePlan mac = planAfterViewFailure(Who::Tick, ViewFailure::Clean, true, true);
    QVERIFY(mac.untickAndSave && mac.showSystemAlert && mac.endLaunch);
    QVERIFY(!mac.clearMarkInThatSave);   // cleared only after the alert returns shown: the caller's step
    const ViewFailurePlan macNobody = planAfterViewFailure(Who::Tick, ViewFailure::Clean, true, false);
    QVERIFY(macNobody.untickAndSave && macNobody.endLaunch);
    QVERIFY(!macNobody.showSystemAlert && !macNobody.clearMarkInThatSave);
    for (const bool personThere : { false, true }) {
        const ViewFailurePlan macOption = planAfterViewFailure(Who::Option, ViewFailure::Clean, true, personThere);
        QVERIFY(macOption.endLaunch);
        QVERIFY(!macOption.untickAndSave && !macOption.showSystemAlert && !macOption.clearMarkInThatSave);
        QCOMPARE(macOption.notice, Kind::None);
    }
}

// D14, D17: the closing dialog only before a world and the microphone, for a ticked start with a person there
void VulkanStartDecisionTests::testAPanelThatCannotStart() {
    const PanelFailurePlan asked = planAfterPanelFailure(Who::Tick, true, false, false, true);
    QVERIFY(asked.untickAndSave && asked.askClosingDialog && !asked.closeAtOnce);
    // each fact alone turns it into a close at once
    const PanelFailurePlan plans[] = {
        planAfterPanelFailure(Who::Tick, true, true, false, true),    // a world was asked for
        planAfterPanelFailure(Who::Tick, true, false, true, true),    // the microphone started
        planAfterPanelFailure(Who::Tick, true, false, false, false),  // nothing is connected to show it
        planAfterPanelFailure(Who::Tick, false, false, false, true),  // no person at this start
    };
    for (const PanelFailurePlan& plan : plans) {
        QVERIFY(plan.untickAndSave && plan.closeAtOnce && !plan.askClosingDialog);
    }
    const PanelFailurePlan byOption = planAfterPanelFailure(Who::Option, true, false, false, true);
    QVERIFY(byOption.closeAtOnce && !byOption.askClosingDialog && !byOption.untickAndSave);
}

// D18: not at 19 ticks, at 20
void VulkanStartDecisionTests::testTheWatchClearsAfterTwentyRisingTicks() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    QCOMPARE(risingTicks(watch, finished, 19), StartWatch::TickAnswer::GoOn);
    QCOMPARE(watch.state(), StartWatch::State::Watching);
    QCOMPARE(watch.ticksThatRose(), 19);
    QCOMPARE(watch.tick(++finished, PanelState::Good), StartWatch::TickAnswer::ClearMark);
    QCOMPARE(watch.state(), StartWatch::State::Cleared);
}

// D18: three still ticks keep the count, the fourth starts it again
void VulkanStartDecisionTests::testAWholeSecondWithoutAFrameStartsTheCountAgain() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    risingTicks(watch, finished, 10);
    stillTicks(watch, finished, 3);
    QCOMPARE(watch.ticksThatRose(), 10);
    stillTicks(watch, finished, 1);
    QCOMPARE(watch.ticksThatRose(), 0);
    QCOMPARE(risingTicks(watch, finished, 19), StartWatch::TickAnswer::GoOn);
    QCOMPARE(watch.tick(++finished, PanelState::Good), StartWatch::TickAnswer::ClearMark);
}

// D18b: a minimised window finishes two frames a second: every other tick reads a rise, and the mark still clears
void VulkanStartDecisionTests::testTwoFramesASecondStillPass() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    StartWatch::TickAnswer answer = StartWatch::TickAnswer::GoOn;
    int ticks = 0;
    while (answer == StartWatch::TickAnswer::GoOn && ticks < 100) {
        answer = (ticks % 2 == 0) ? watch.tick(++finished, PanelState::Good) : watch.tick(finished, PanelState::Good);
        ++ticks;
    }
    QCOMPARE(answer, StartWatch::TickAnswer::ClearMark);
    QCOMPARE(ticks, 39);   // twenty rises, nineteen still ticks between them: about ten seconds
}

// D21 (rounds turn, nothing is handed over) and D22 (handed over, never finished): to the watch both are a number
// that does not rise, and the mark stays however long it lasts
void VulkanStartDecisionTests::testNoRiseNeverClears() {
    StartWatch watch = tickedWatch();
    QCOMPARE(stillTicks(watch, 0, StartWatch::LIMIT_TICKS - 1), StartWatch::TickAnswer::GoOn);
    QCOMPARE(watch.ticksThatRose(), 0);
    QVERIFY(!watch.quitClearsMark(0, PanelState::Good));
    QCOMPARE(watch.tick(0, PanelState::Good), StartWatch::TickAnswer::GaveUp);
}

// D19: frames stop after the second: the mark stays to the limit
void VulkanStartDecisionTests::testFramesThatStopLeaveTheMark() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    risingTicks(watch, finished, 2);
    QCOMPARE(stillTicks(watch, finished, StartWatch::LIMIT_TICKS - 3), StartWatch::TickAnswer::GoOn);
    QCOMPARE(watch.tick(finished, PanelState::Good), StartWatch::TickAnswer::GaveUp);
    QCOMPARE(watch.state(), StartWatch::State::GaveUp);
}

void VulkanStartDecisionTests::testThePanelStateMustBeKnownGood() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    QCOMPARE(risingTicks(watch, finished, 40, PanelState::NotKnown), StartWatch::TickAnswer::GoOn);
    QCOMPARE(watch.state(), StartWatch::State::Watching);
    QCOMPARE(watch.tick(++finished, PanelState::Good), StartWatch::TickAnswer::ClearMark);
}

void VulkanStartDecisionTests::testAFailedPanelEndsTheWatch() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    risingTicks(watch, finished, 30, PanelState::NotKnown);
    QCOMPARE(watch.tick(++finished, PanelState::Failed), StartWatch::TickAnswer::PanelFailed);
    QCOMPARE(watch.state(), StartWatch::State::PanelFailed);
    QVERIFY(!watch.quitClearsMark(finished + 100, PanelState::Good));
}

// D18, end 5: 120 seconds of ticks, then the watch is gone and the mark left
void VulkanStartDecisionTests::testTheLimit() {
    QCOMPARE(StartWatch::LIMIT_TICKS, 480);
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    // frames all the way, the panel state never known: rule (a) is never met
    QCOMPARE(risingTicks(watch, finished, StartWatch::LIMIT_TICKS - 1, PanelState::NotKnown), StartWatch::TickAnswer::GoOn);
    QCOMPARE(watch.tick(++finished, PanelState::NotKnown), StartWatch::TickAnswer::GaveUp);
    QCOMPARE(watch.state(), StartWatch::State::GaveUp);
}

// D18, end 4, with physics' conditions: one single shot, for a ticked start only, that clears or leaves
void VulkanStartDecisionTests::testTheGateAndItsSingleShot() {
    {
        // twelve rising ticks, then the gate: the shot fires when the twentieth would have come (eight ticks on)
        StartWatch watch = tickedWatch();
        uint64_t finished = 0;
        risingTicks(watch, finished, 12);
        QCOMPARE(watch.gate(), 8 * 250);
        QCOMPARE(watch.state(), StartWatch::State::ShotPending);
        QVERIFY(watch.shotFired(finished + 100, PanelState::Good));   // the number rose, the panels are good: clear
        QCOMPARE(watch.state(), StartWatch::State::Cleared);
    }
    {
        // the number did not rise since the timer's last tick: the mark is left
        StartWatch watch = tickedWatch();
        uint64_t finished = 0;
        risingTicks(watch, finished, 12);
        watch.gate();
        QVERIFY(!watch.shotFired(finished, PanelState::Good));
        QCOMPARE(watch.state(), StartWatch::State::ShotLeft);
    }
    {
        // a panel state that is not good at the shot: the mark is left, and nothing else follows. Not known: the
        // shot left it (a clean quit may still clear). Failed: left for good, the watch ends as PanelFailed (the
        // rule since the callers were wired; testTheQuitNeverClearsForAFailedPanelTheLimitOrAnOption reads the quit).
        for (const PanelState panel : { PanelState::NotKnown, PanelState::Failed }) {
            StartWatch watch = tickedWatch();
            uint64_t finished = 0;
            risingTicks(watch, finished, 12);
            watch.gate();
            QVERIFY(!watch.shotFired(finished + 100, panel));
            QCOMPARE(watch.state(), panel == PanelState::Failed ? StartWatch::State::PanelFailed : StartWatch::State::ShotLeft);
        }
    }
    {
        // the gate right after the view's start: the whole five seconds
        StartWatch watch = tickedWatch();
        QCOMPARE(watch.gate(), 20 * 250);
    }
    {
        // rule (a) met before the gate: no single shot
        StartWatch watch = tickedWatch();
        uint64_t finished = 0;
        risingTicks(watch, finished, 20);
        QCOMPARE(watch.gate(), -1);
        QCOMPARE(watch.state(), StartWatch::State::Cleared);
    }
    {
        // twenty rises but the panel state never known: the gate still leaves one single shot, one tick on
        StartWatch watch = tickedWatch();
        uint64_t finished = 0;
        risingTicks(watch, finished, 30, PanelState::NotKnown);
        QCOMPARE(watch.gate(), 250);
    }
}

void VulkanStartDecisionTests::testAnOptionStartGetsNoSingleShot() {
    StartWatch watch;
    watch.begin(Who::Option, 0);
    uint64_t finished = 0;
    risingTicks(watch, finished, 5);
    QCOMPARE(watch.gate(), -1);
    QCOMPARE(watch.state(), StartWatch::State::Ended);
    QVERIFY(!watch.shotFired(finished + 100, PanelState::Good));
}

// security's MUST: a mark can be on disk during an Option start (a ticked start hung, the next start asked by the
// option). No answer of the watch tells such a start to clear it, at any length of good frames.
void VulkanStartDecisionTests::testAnOptionStartNeverClearsAMark() {
    StartWatch watch;
    watch.begin(Who::Option, 0);
    uint64_t finished = 0;
    QCOMPARE(risingTicks(watch, finished, 19), StartWatch::TickAnswer::GoOn);
    QCOMPARE(watch.tick(++finished, PanelState::Good), StartWatch::TickAnswer::EndTimer);   // its timer is over
    QCOMPARE(watch.state(), StartWatch::State::Ended);   // not Cleared
    QVERIFY(!watch.quitClearsMark(finished + 100, PanelState::Good));
    QVERIFY(!watch.shotFired(finished + 100, PanelState::Good));
    QCOMPARE(risingTicks(watch, finished, 100), StartWatch::TickAnswer::GoOn);
    // the whole life of an Option watch, every answer: none is ClearMark
    for (const PanelState panel : { PanelState::NotKnown, PanelState::Good, PanelState::Failed }) {
        StartWatch any;
        any.begin(Who::Option, 0);
        finished = 0;
        for (int i = 0; i < StartWatch::LIMIT_TICKS + 5; ++i) {
            QVERIFY(any.tick(++finished, panel) != StartWatch::TickAnswer::ClearMark);
            QVERIFY(!any.quitClearsMark(finished, PanelState::Good));
        }
        QVERIFY(any.state() != StartWatch::State::Cleared);
    }
    // control: the same frames for a Tick start DO clear
    StartWatch ticked = tickedWatch();
    finished = 0;
    QCOMPARE(risingTicks(ticked, finished, 20), StartWatch::TickAnswer::ClearMark);
}

// D18 (T1): after each end no tick, gate or shot answers anything but "nothing"
void VulkanStartDecisionTests::testEveryEndIsFinal() {
    StartWatch notBegun;
    QCOMPARE(notBegun.tick(5, PanelState::Good), StartWatch::TickAnswer::GoOn);
    QCOMPARE(notBegun.gate(), -1);
    QVERIFY(!notBegun.shotFired(9, PanelState::Good));
    QVERIFY(!notBegun.quitClearsMark(100, PanelState::Good));

    StartWatch ended = tickedWatch();
    uint64_t finished = 0;
    risingTicks(ended, finished, 12);
    ended.end();   // a loss, or a closing path
    QCOMPARE(ended.state(), StartWatch::State::Ended);
    QCOMPARE(risingTicks(ended, finished, 40), StartWatch::TickAnswer::GoOn);
    QCOMPARE(ended.state(), StartWatch::State::Ended);
    QCOMPARE(ended.gate(), -1);
    QVERIFY(!ended.shotFired(finished + 1, PanelState::Good));
    QVERIFY(!ended.quitClearsMark(finished + 100, PanelState::Good));

    StartWatch pending = tickedWatch();
    finished = 0;
    risingTicks(pending, finished, 12);
    pending.gate();
    pending.end();   // the app closes with the single shot still to fire
    QVERIFY(!pending.shotFired(finished + 100, PanelState::Good));
    QCOMPARE(pending.state(), StartWatch::State::Ended);

    StartWatch cleared = tickedWatch();
    finished = 0;
    risingTicks(cleared, finished, 20);
    cleared.end();
    QCOMPARE(cleared.state(), StartWatch::State::Cleared);   // an end does not undo a clear
    QCOMPARE(cleared.tick(finished + 1, PanelState::Failed), StartWatch::TickAnswer::GoOn);
}

// D24 (frames for a second, then none; a quit two seconds later leaves the mark) and D19's two ends
void VulkanStartDecisionTests::testACleanQuitWhileWatching() {
    {
        // twelve ticks of frames at sixty a second, still finishing at the quit: cleared
        StartWatch watch = tickedWatch();
        uint64_t finished = 0;
        for (int i = 0; i < 12; ++i) {
            finished += 15;
            watch.tick(finished, PanelState::Good);
        }
        QVERIFY(watch.quitClearsMark(finished + 3, PanelState::Good));
        QVERIFY(watch.quitClearsMark(finished + 3, PanelState::NotKnown));   // not failed is enough at a quit
    }
    {
        // D24: one second of frames, then two seconds of none
        StartWatch watch = tickedWatch();
        uint64_t finished = 0;
        for (int i = 0; i < 4; ++i) {
            finished += 15;
            watch.tick(finished, PanelState::Good);
        }
        stillTicks(watch, finished, 8);
        QVERIFY(!watch.quitClearsMark(finished, PanelState::Good));
        // three still ticks are not yet "stopped"
        StartWatch other = tickedWatch();
        finished = 0;
        for (int i = 0; i < 4; ++i) {
            finished += 15;
            other.tick(finished, PanelState::Good);
        }
        stillTicks(other, finished, 3);
        QVERIFY(other.quitClearsMark(finished, PanelState::Good));
        stillTicks(other, finished, 1);
        QVERIFY(!other.quitClearsMark(finished, PanelState::Good));
    }
    {
        // D19: frames stop after the second, then a quit: fewer than twenty finished in this run
        StartWatch watch = tickedWatch();
        uint64_t finished = 0;
        risingTicks(watch, finished, 2);
        QVERIFY(!watch.quitClearsMark(finished, PanelState::Good));
        // the twentieth frame makes the difference (still rising)
        risingTicks(watch, finished, 17);
        QVERIFY(!watch.quitClearsMark(finished, PanelState::Good));   // 19 finished
        risingTicks(watch, finished, 1);
        // (that twentieth rising tick met rule (a): the mark is gone already)
        QCOMPARE(watch.state(), StartWatch::State::Cleared);
    }
    {
        // a quit before any tick: nothing was seen to finish
        StartWatch watch = tickedWatch();
        QVERIFY(!watch.quitClearsMark(500, PanelState::Good));
    }
}

// D23: frames finished only after the limit, then a clean quit = cleared. Control: none after it = the mark stays
void VulkanStartDecisionTests::testACleanQuitAfterTheLimit() {
    StartWatch watch = tickedWatch();
    stillTicks(watch, 0, StartWatch::LIMIT_TICKS);
    QCOMPARE(watch.state(), StartWatch::State::GaveUp);
    QVERIFY(!watch.quitClearsMark(0, PanelState::Good));
    QVERIFY(!watch.quitClearsMark(19, PanelState::Good));    // fewer than twenty in this run
    QVERIFY(watch.quitClearsMark(20, PanelState::Good));
    QVERIFY(watch.quitClearsMark(5000, PanelState::Good));
    // frames before the limit and none after: the number at the quit is the one held
    StartWatch other = tickedWatch();
    uint64_t finished = 0;
    risingTicks(other, finished, 30, PanelState::NotKnown);
    stillTicks(other, finished, StartWatch::LIMIT_TICKS - 30, PanelState::NotKnown);
    QCOMPARE(other.state(), StartWatch::State::GaveUp);
    QVERIFY(!other.quitClearsMark(finished, PanelState::Good));
    QVERIFY(other.quitClearsMark(finished + 1, PanelState::Good));
}

// D24b: with the single shot pending a clean quit LEAVES the mark, whatever the number says
void VulkanStartDecisionTests::testACleanQuitWithTheSingleShotPending() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    for (int i = 0; i < 4; ++i) {
        finished += 15;
        watch.tick(finished, PanelState::Good);
    }
    watch.gate();
    QVERIFY(!watch.quitClearsMark(finished, PanelState::Good));
    QVERIFY(!watch.quitClearsMark(finished + 1000, PanelState::Good));
}

// D25: the single shot left the mark; frames finish later; a clean quit clears. Control: none later = it stays
void VulkanStartDecisionTests::testACleanQuitAfterTheSingleShotLeftTheMark() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    for (int i = 0; i < 4; ++i) {
        finished += 15;
        watch.tick(finished, PanelState::Good);
    }
    watch.gate();
    QVERIFY(!watch.shotFired(finished, PanelState::Good));   // a covered window at its one sample
    QVERIFY(!watch.quitClearsMark(finished, PanelState::Good));
    QVERIFY(watch.quitClearsMark(finished + 1, PanelState::Good));
    // the shot holds the number IT read, not the timer's last
    StartWatch other = tickedWatch();
    finished = 0;
    for (int i = 0; i < 4; ++i) {
        finished += 15;
        other.tick(finished, PanelState::Good);
    }
    other.gate();
    QVERIFY(!other.shotFired(finished + 30, PanelState::NotKnown));   // it rose, but the panel state was not good
    QVERIFY(!other.quitClearsMark(finished + 30, PanelState::Good));
    QVERIFY(other.quitClearsMark(finished + 31, PanelState::Good));
}

void VulkanStartDecisionTests::testACleanQuitWithAFailedPanelOrAnOptionStart() {
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    for (int i = 0; i < 8; ++i) {
        finished += 15;
        watch.tick(finished, PanelState::Good);
    }
    QVERIFY(watch.quitClearsMark(finished, PanelState::Good));      // control
    QVERIFY(!watch.quitClearsMark(finished, PanelState::Failed));

    StartWatch byOption;
    byOption.begin(Who::Option, 0);
    finished = 0;
    for (int i = 0; i < 8; ++i) {
        finished += 15;
        byOption.tick(finished, PanelState::Good);
    }
    QVERIFY(!byOption.quitClearsMark(finished, PanelState::Good));
}

// ---- the quit, whole (StartWatch::quit) ----

void VulkanStartDecisionTests::testTheQuitActsOnItsOwnTicksAnswer() {
    // 19 rises, then the quit: its own tick is the 20th rise = cleared, ONCE
    StartWatch watch = tickedWatch();
    uint64_t finished = 0;
    QVERIFY(risingTicks(watch, finished, StartWatch::TICKS_TO_CLEAR - 1) == StartWatch::TickAnswer::GoOn);
    finished += 15;
    QVERIFY(watch.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Clear);
    QVERIFY(watch.state() == StartWatch::State::Cleared);
    finished += 15;
    QVERIFY(watch.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Leave);   // no second clear
    QVERIFY(!watch.quitClearsMark(finished, PanelState::Good));

    // fewer rises, frames still finishing at the quit: rule (b) clears (the quit's tick answered GoOn)
    StartWatch young = tickedWatch();
    finished = 0;
    risingTicks(young, finished, 8);
    finished += 15;
    QVERIFY(young.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Clear);
    QVERIFY(young.state() == StartWatch::State::Cleared);

    // control: frames stopped a second and more before the quit = the mark stays, and the watch is ended
    StartWatch frozen = tickedWatch();
    finished = 0;
    risingTicks(frozen, finished, 8);
    for (int i = 0; i < StartWatch::ZERO_TICKS_TO_RESTART; ++i) {
        frozen.tick(finished, PanelState::Good);
    }
    QVERIFY(frozen.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Leave);
    QVERIFY(frozen.state() == StartWatch::State::Ended);
}

void VulkanStartDecisionTests::testTheQuitNeverClearsForAFailedPanelTheLimitOrAnOption() {
    // the quit's own tick reads a failed panel: the mark stays; the state says so, and nothing asks for a dialog
    StartWatch failed = tickedWatch();
    uint64_t finished = 0;
    risingTicks(failed, finished, 8);
    finished += 15;
    QVERIFY(failed.quit(finished, PanelState::Failed) == StartWatch::QuitAnswer::Leave);
    QVERIFY(failed.state() == StartWatch::State::PanelFailed);

    // the quit's own tick is the limit's: the mark stays
    StartWatch slow = tickedWatch();
    for (int i = 0; i < StartWatch::LIMIT_TICKS - 1; ++i) {
        QVERIFY(slow.tick(0, PanelState::Good) == StartWatch::TickAnswer::GoOn);
    }
    QVERIFY(slow.quit(0, PanelState::Good) == StartWatch::QuitAnswer::Leave);
    QVERIFY(slow.state() == StartWatch::State::GaveUp);

    // an Option start: never, at 19 rises (its tick answers EndTimer) or at any other count
    StartWatch byOption;
    byOption.begin(Who::Option, 0);
    finished = 0;
    risingTicks(byOption, finished, StartWatch::TICKS_TO_CLEAR - 1);
    finished += 15;
    QVERIFY(byOption.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Leave);
    StartWatch byOptionYoung;
    byOptionYoung.begin(Who::Option, 0);
    finished = 0;
    risingTicks(byOptionYoung, finished, 8);
    finished += 15;
    QVERIFY(byOptionYoung.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Leave);

    // a watch that never began (OpenGL): nothing
    StartWatch none;
    QVERIFY(none.quit(100, PanelState::Good) == StartWatch::QuitAnswer::Leave);
    QVERIFY(none.state() == StartWatch::State::NotBegun);
}

void VulkanStartDecisionTests::testTheQuitAfterTheWatchEnded() {
    // the single shot pending: the mark stays, and the shot can no longer fire a clear
    StartWatch pending = tickedWatch();
    uint64_t finished = 0;
    risingTicks(pending, finished, 8);
    QVERIFY(pending.gate() > 0);
    finished += 300;
    QVERIFY(pending.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Leave);
    QVERIFY(pending.state() == StartWatch::State::Ended);
    QVERIFY(!pending.shotFired(finished + 15, PanelState::Good));

    // the single shot left the mark, frames finished later: cleared; control: none later = the mark stays
    StartWatch left = tickedWatch();
    finished = 0;
    risingTicks(left, finished, 8);
    QVERIFY(left.gate() > 0);
    QVERIFY(!left.shotFired(finished, PanelState::Good));   // no rise at its one sample
    QVERIFY(left.quit(finished, PanelState::Good) == StartWatch::QuitAnswer::Leave);
    StartWatch leftThenRan = tickedWatch();
    finished = 0;
    risingTicks(leftThenRan, finished, 8);
    QVERIFY(leftThenRan.gate() > 0);
    QVERIFY(!leftThenRan.shotFired(finished, PanelState::Good));
    QVERIFY(leftThenRan.quit(finished + 600, PanelState::Good) == StartWatch::QuitAnswer::Clear);
    QVERIFY(leftThenRan.state() == StartWatch::State::Cleared);

    // the single shot reads a FAILED panel: the mark is left for good. A clean quit later, with frames finishing
    // and a panel state the caller can no longer ask (NotKnown) or that reads good, does not clear it (qa).
    for (const PanelState atTheQuit : { PanelState::NotKnown, PanelState::Good, PanelState::Failed }) {
        StartWatch failedAtTheShot = tickedWatch();
        finished = 0;
        risingTicks(failedAtTheShot, finished, 8);
        QVERIFY(failedAtTheShot.gate() > 0);
        QVERIFY(!failedAtTheShot.shotFired(finished + 15, PanelState::Failed));
        QVERIFY(failedAtTheShot.state() == StartWatch::State::PanelFailed);
        QVERIFY(!failedAtTheShot.quitClearsMark(finished + 600, atTheQuit));
        QVERIFY(failedAtTheShot.quit(finished + 600, atTheQuit) == StartWatch::QuitAnswer::Leave);
        QVERIFY(failedAtTheShot.state() == StartWatch::State::PanelFailed);
    }
    // A LOSS ends the watch from every state that could still clear: after the single shot left the mark, and
    // after the limit, a loss and then the app's quit (frames finished since) leave the mark (security).
    StartWatch lostAfterTheShot = tickedWatch();
    finished = 0;
    risingTicks(lostAfterTheShot, finished, 8);
    QVERIFY(lostAfterTheShot.gate() > 0);
    QVERIFY(!lostAfterTheShot.shotFired(finished, PanelState::Good));
    QVERIFY(lostAfterTheShot.state() == StartWatch::State::ShotLeft);
    QVERIFY(lostAfterTheShot.quitClearsMark(finished + 600, PanelState::Good));   // control: without the loss it would clear
    lostAfterTheShot.end();
    QVERIFY(lostAfterTheShot.state() == StartWatch::State::Ended);
    QVERIFY(lostAfterTheShot.quit(finished + 600, PanelState::Good) == StartWatch::QuitAnswer::Leave);
    StartWatch lostAfterTheLimit = tickedWatch();
    for (int i = 0; i < StartWatch::LIMIT_TICKS; ++i) {
        lostAfterTheLimit.tick(0, PanelState::Good);
    }
    QVERIFY(lostAfterTheLimit.state() == StartWatch::State::GaveUp);
    QVERIFY(lostAfterTheLimit.quitClearsMark(600, PanelState::Good));            // control
    lostAfterTheLimit.end();
    QVERIFY(lostAfterTheLimit.quit(600, PanelState::Good) == StartWatch::QuitAnswer::Leave);

    // control: the same shot with the state not yet known leaves the mark too, but a later clean quit may clear
    StartWatch notKnownAtTheShot = tickedWatch();
    finished = 0;
    risingTicks(notKnownAtTheShot, finished, 8);
    QVERIFY(notKnownAtTheShot.gate() > 0);
    QVERIFY(!notKnownAtTheShot.shotFired(finished + 15, PanelState::NotKnown));
    QVERIFY(notKnownAtTheShot.state() == StartWatch::State::ShotLeft);
    QVERIFY(notKnownAtTheShot.quit(finished + 600, PanelState::NotKnown) == StartWatch::QuitAnswer::Clear);
}

// ---- the callers, read from the source ----

namespace {

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/vulkan-start-decision/src/VulkanStartDecisionTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    QByteArray text = (there && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
    // the rows below search for text with "\n" in it: a Windows checkout may hold these files with CRLF line ends
    // (*.cpp and *.h are 'text' in .gitattributes), so the ends are made LF here, on every system
    text.replace("\r\n", "\n");
    return text;
}

// from `opening` to the first line that is a lone closing brace: a function's whole text
QByteArray bodyOf(const QByteArray& text, const char* opening) {
    const int from = text.indexOf(opening);
    if (from < 0) {
        return QByteArray();
    }
    const int to = text.indexOf("\n}\n", from);
    return to < 0 ? QByteArray() : text.mid(from, to - from);
}

const char* const CHOICE = "interface/src/graphics/GraphicsBackendChoice.cpp";

// every source file under interface/src, interface/resources (the app's QML), libraries, plugins and scripts (C++,
// Objective-C++, QML, JavaScript: a QML Settings item or a script would be a second writer just the same) that holds
// `text`, as paths from the tree's top, sorted; empty when the tree is not above the test's folder
QStringList sourceFilesNaming(const QByteArray& text) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists("interface/src") && root.exists("tests/vulkan-start-decision/src/VulkanStartDecisionTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QStringList found;
    if (!there) {
        return found;
    }
    for (const char* top : { "interface/src", "interface/resources", "libraries", "plugins", "scripts" }) {
        QDirIterator files(root.filePath(top), { "*.cpp", "*.h", "*.mm", "*.qml", "*.js" }, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            QFile file(files.next());
            if (file.open(QIODevice::ReadOnly) && file.readAll().contains(text)) {
                found << root.relativeFilePath(file.fileName());
            }
        }
    }
    found.sort();
    return found;
}

}

void VulkanStartDecisionTests::testTheCallersReadFinishedFramesOnly() {
    const QByteArray choice = sourceText(CHOICE);
    if (choice.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // every number the watch is handed is gpu::vk::lastFinishedFrame(), loaded at the call: the view's start, the
    // tick, the single shot, the quit. Control of the pattern: the tick's own line is found by its whole text.
    QCOMPARE(choice.count("gpu::vk::lastFinishedFrame()"), 4);
    QCOMPARE(choice.count("startWatch.begin(startWho, gpu::vk::lastFinishedFrame());"), 1);
    QCOMPARE(choice.count("startWatch.tick(gpu::vk::lastFinishedFrame(), panelStateNow(true));"), 1);
    QCOMPARE(choice.count("startWatch.shotFired(gpu::vk::lastFinishedFrame(), panelStateNow(false));"), 1);
    QCOMPARE(choice.count("startWatch.quit(gpu::vk::lastFinishedFrame(), panelStateNow(false));"), 1);
    QCOMPARE(choice.count("startWatch.tick("), 1);
    QCOMPARE(choice.count("startWatch.begin("), 1);
    // never the present loop's round count, which rises with no frame drawn: the record's slot is filled for the
    // display path as before and nothing in this file CALLS it or reads its fields
    QCOMPARE(choice.count("presentsDone"), 0);
    QCOMPARE(choice.count("presentProgress"), 2);   // both in the one line that fills the slot:
    QCOMPARE(choice.count("choice.presentProgress = &vkdisplay::presentProgress;"), 1);
    QCOMPARE(choice.count("presentRate"), 0);
    // a run whose panels are not shared with the view (OpenGL panels, on either system) hands the watch Good, first
    const QByteArray panel = bodyOf(choice, "sd::PanelState panelStateNow(bool mayLookUp) {");
    QVERIFY(!panel.isEmpty());
    const int notOnMetal = panel.indexOf("if (!hifi::qml::panelsSharedWithView()) {\n        return sd::PanelState::Good;\n    }");
    QVERIFY(notOnMetal > 0);
    QVERIFY(panel.indexOf("startWatchSource()") > notOnMetal);
    // and only a timer tick may look the producer up
    QCOMPARE(choice.count("panelStateNow(true)"), 1);
}

// WINDOWS' SWITCH (master plan entry 63, N5c), read from the source. The run's one value for "panels on Direct3D 11"
// is set in ONE place, main's Windows start block, and only after the view's card was named for the panels; a start
// that cannot name it gives Vulkan up there, through the one start-only function; and that function is the "goes
// on with OpenGL" path's own, with no settings handle of its own.
void VulkanStartDecisionTests::testTheSwitchIsSetOnlyAfterTheCardIsNamed() {
    const QByteArray mainText = sourceText("interface/src/main.cpp");
    const QByteArray choice = sourceText(CHOICE);
    if (mainText.isEmpty() || choice.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // ONE setter call in the whole tree, in main.cpp (its definition and declaration are not calls: both end in
    // "()" followed by " {" or ";" at the line's start, counted apart below)
    // the value itself is an extern (PanelPictures.h): a direct write would set the switch past the setter's count
    // below, so its name is in its own two files and nowhere else (security's SHOULD, 11-26)
    QCOMPARE(sourceFilesNaming("panelsOnDirect3DValue"), QStringList({ "libraries/qml/src/qml/PanelPictures.cpp",
                                                                        "libraries/qml/src/qml/PanelPictures.h" }));
    const QStringList setterFiles = sourceFilesNaming("setPanelsOnDirect3D();");
    QVERIFY(setterFiles.contains("interface/src/main.cpp"));
    QCOMPARE(mainText.count("hifi::qml::setPanelsOnDirect3D();"), 1);
    for (const QString& file : setterFiles) {
        if (file == "interface/src/main.cpp") {
            continue;
        }
        // the only other file that may hold the text is the header that declares it
        QCOMPARE(file, QString("libraries/qml/src/qml/PanelPictures.h"));
    }
    // THE ORDER in main's block, by place in the text: the card read, the place given to Qt, the id given to the
    // panels, the value, and Qt Quick's API only under the value's own test
    const int block = mainText.indexOf("    // THE SWITCH (N5c): the panels themselves.");
    QVERIFY(block > 0);
    const int cardRead = mainText.indexOf("if (graphics::panelsCard(place, luidLow, luidHigh) && graphics::qtcard::pin(place)) {", block);
    const int idGiven = mainText.indexOf("hifi::qml::impl::setPanelsAdapter(luidLow, luidHigh);", block);
    const int valueSet = mainText.indexOf("hifi::qml::setPanelsOnDirect3D();", block);
    const int valueRead = mainText.indexOf("if (hifi::qml::panelsOnDirect3D()) {", block);
    const int apiNamed = mainText.indexOf("QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);", block);
    QVERIFY(cardRead > block && idGiven > cardRead && valueSet > idGiven && valueRead > valueSet && apiNamed > valueRead);
    QCOMPARE(mainText.count("QSGRendererInterface::Direct3D11"), 1);
    QCOMPARE(mainText.count("setPanelsAdapter("), 1);
    // ... and the whole block stands before the application object is made
    const int appMade = mainText.indexOf("Application app(argcExtended");
    QVERIFY(appMade > apiNamed);
    // THE GIVE-UP: two calls, both in main's block (the card not named; the value not true), both before the
    // application object; no other file calls it
    const int firstGiveUp = mainText.indexOf("graphics::vulkanGivenUpBeforeTheView(", block);
    const int secondGiveUp = mainText.indexOf("graphics::vulkanGivenUpBeforeTheView(", firstGiveUp + 1);
    QVERIFY(firstGiveUp > valueRead && secondGiveUp > firstGiveUp && appMade > secondGiveUp);
    QCOMPARE(mainText.count("vulkanGivenUpBeforeTheView("), 2);
    const QStringList giveUpFiles = sourceFilesNaming("vulkanGivenUpBeforeTheView(");
    QCOMPARE(giveUpFiles, QStringList({ "interface/src/graphics/GraphicsBackendChoice.cpp",
                                        "interface/src/graphics/GraphicsBackendChoice.h",
                                        "interface/src/main.cpp" }));
    QCOMPARE(choice.count("vulkanGivenUpBeforeTheView("), 1);   // its definition; nothing in the file calls it
    // ITS BODY: it refuses once an application object exists or the panels are switched; then the go-on path's own
    // function, the record emptied, the one line. No settings handle, no untick and no mark write of its own.
    const QByteArray giveUp = bodyOf(choice, "void graphics::vulkanGivenUpBeforeTheView(const char* why) {");
    QVERIFY(!giveUp.isEmpty());
    const int refuses = giveUp.indexOf("if (QCoreApplication::instance() || hifi::qml::panelsOnDirect3D()) {");
    const int goesOn = giveUp.indexOf("afterViewCouldNotStart(false);");
    const int emptied = giveUp.indexOf("gpu::backendChoice() = gpu::BackendChoice();");
    const int said = giveUp.indexOf("graphics::backendCouldNotStart();");
    QVERIFY(refuses > 0 && goesOn > refuses && emptied > goesOn && said > emptied);
    QVERIFY(!giveUp.contains("Setting::Handle"));
    QVERIFY(!giveUp.contains("untickVulkanSettingAndSave") && !giveUp.contains("clearStartMark") && !giveUp.contains("writeStartMark"));
    // BOTH PLANS OF A VIEW THAT CANNOT START are handed the one question of either system, so a Windows run whose
    // panels are Direct3D 11's ends the launch as the Mac's does (the rules' own rows: testAViewThatCannotStart)
    QCOMPARE(choice.count("hifi::qml::panelsSharedWithView(), !unattendedStart);"), 2);
    QCOMPARE(choice.count("hifi::qml::panelsOnMetal()"), 0);
    // THE SAVE CAN LAND: the settings and their writer are made (Setting::init) before the block, as before the
    // decision's own early untick (graphics::chooseBackend), which also runs with no application object
    const int settingsMade = mainText.indexOf("    Setting::init();");
    const int decided = mainText.indexOf("    graphics::chooseBackend(");
    QVERIFY(settingsMade > 0 && decided > settingsMade && block > decided);
    // WINDOWS' CLOSING BOX (ui/SystemAlertWin.h; security's MUST): ONE caller in the tree, the end branch of a view
    // that could not start, and the process's end follows it on every path: nothing returns between the box and
    // the exit, so its thread can never be left over a running app
    QCOMPARE(sourceFilesNaming("showClosingBox("), QStringList({ "interface/src/graphics/GraphicsBackendChoice.cpp",
                                                                 "interface/src/ui/SystemAlertWin.cpp",
                                                                 "interface/src/ui/SystemAlertWin.h" }));
    QCOMPARE(choice.count("showClosingBox("), 1);
    const QByteArray viewFailed = bodyOf(choice, "void afterViewCouldNotStart(bool markNotSaved) {");
    QVERIFY(!viewFailed.isEmpty());
    const int boxShown = viewFailed.indexOf("systemalert::win::showClosingBox(words.title, words.body, ALERT_SECONDS);");
    const int goOnEnds = viewFailed.lastIndexOf("        return;\n    }\n", boxShown);   // the go-on branch's own return
    const int exits = viewFailed.indexOf("std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);", boxShown);
    QVERIFY(goOnEnds > 0 && boxShown > goOnEnds && exits > boxShown);
    QVERIFY(!viewFailed.mid(boxShown, exits - boxShown).contains("return"));
    QCOMPARE(viewFailed.count("std::_Exit("), 1);
    // THE WEB VIEWS' SWITCHES follow the value in the same file set (plan: the same commit as the first setter call)
    const QByteArray startup = sourceText("interface/src/ApplicationStartup.cpp");
    QVERIFY(!startup.isEmpty());
    QCOMPARE(startup.count("setWebViewSwitches(!hifi::qml::panelsOnDirect3D());"), 1);
}

void VulkanStartDecisionTests::testTheCallersClearTheMarkOnlyWhereTheRulesSay() {
    const QByteArray choice = sourceText(CHOICE);
    if (choice.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // every clear of the mark in the app, by count, then each at its place
    QCOMPARE(choice.count("clearStartMark("), 8);
    QCOMPARE(choice.count("graphics::clearStartMark(false);"), 7);
    QCOMPARE(choice.count("graphics::clearStartMark(true);"), 1);
    // the tick: only under the rules' ClearMark, which an Option start is never answered (the rules' own row:
    // testAnOptionStartNeverClearsAMark), so a mark planted before an option start is still there after its five
    // seconds. EndTimer and GaveUp end the timers and touch no mark.
    const QByteArray tick = bodyOf(choice, "void startWatchTick() {");
    QVERIFY(!tick.isEmpty());
    QCOMPARE(tick.count("clearStartMark("), 1);
    const int clearCase = tick.indexOf("case sd::StartWatch::TickAnswer::ClearMark:");
    const int endCase = tick.indexOf("case sd::StartWatch::TickAnswer::EndTimer:");
    const int cleared = tick.indexOf("graphics::clearStartMark(false);");
    QVERIFY(clearCase > 0 && cleared > clearCase && endCase > cleared);
    QVERIFY(!tick.contains("untick"));
    // the single shot and the quit: only on the rules' own answer
    const QByteArray gate = bodyOf(choice, "void graphics::startWatchWorldPresented(bool presented) {");
    QVERIFY(gate.contains("const bool clear = startWatch.shotFired("));
    QVERIFY(gate.indexOf("if (clear) {\n            graphics::clearStartMark(false);") > 0);
    QCOMPARE(gate.count("clearStartMark("), 1);
    const QByteArray quit = bodyOf(choice, "void graphics::startWatchQuit() {");
    QVERIFY(quit.indexOf("if (answer == sd::StartWatch::QuitAnswer::Clear) {\n        graphics::clearStartMark(false);") > 0);
    QCOMPARE(quit.count("clearStartMark("), 1);
    // the saved clear: only after the system alert returned shown
    const QByteArray view = bodyOf(choice, "void afterViewCouldNotStart(bool markNotSaved) {");
    const int alert = view.indexOf("shown = systemalert::mac::showClosingAlert(");
    const int ifShown = view.indexOf("if (shown) {\n        graphics::clearStartMark(true);");
    QVERIFY(alert > 0 && ifShown > alert);
    QVERIFY(view.indexOf("bool shown = false;") > 0 && view.indexOf("bool shown = false;") < alert);
    // the view's mark could not be saved and the launch goes on with OpenGL: the earlier stage's mark is stored
    // empty (unwaited), with the notice and before the return; never an untick on that path, and the path that
    // ends the launch keeps the mark (the function's clears: this one, the plan's own, the alert's saved one)
    // (between the launch going on and that test: nothing, or Windows' one guarded block that takes back the
    // graphics card given to Qt, QtCardVariable.h; it clears no mark, unticks nothing and does not return)
    const QByteArray goesOnLine("if (!plan.endLaunch) {\n");
    const int goesOn = view.indexOf(goesOnLine);
    const int notSavedTest = view.indexOf("        if (markNotSaved) {", goesOn);
    QVERIFY(goesOn > 0 && notSavedTest > goesOn);
    const QByteArray between = view.mid(goesOn + goesOnLine.size(), notSavedTest - goesOn - goesOnLine.size());
    if (!between.isEmpty()) {
        QVERIFY(between.startsWith("#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)\n"));
        QVERIFY(between.endsWith("#endif\n"));
        QCOMPARE(between.count("#if"), 1);
        QCOMPARE(between.count("#endif"), 1);
        QCOMPARE(between.count("graphics::qtcard::putBack();"), 1);
        QVERIFY(!between.contains("clearStartMark(") && !between.contains("untick") && !between.contains("return"));
    }
    const int goesOnElse = view.indexOf("} else {", notSavedTest);
    const int goesOnReturn = view.indexOf("return;", goesOn);
    QVERIFY(goesOnElse > notSavedTest && goesOnReturn > goesOnElse && goesOnReturn < alert);
    const QByteArray notSaved = view.mid(notSavedTest, goesOnElse - notSavedTest);
    QCOMPARE(notSaved.count("graphics::clearStartMark(false);"), 1);
    QVERIFY(notSaved.indexOf("graphics::clearStartMark(false);") < notSaved.indexOf("Kind::SettingsNotSaved"));
    QVERIFY(notSaved.indexOf("Kind::SettingsNotSaved") > 0);
    QVERIFY(!notSaved.contains("untick"));
    QCOMPARE(view.count("clearStartMark("), 3);
    QCOMPARE(view.mid(goesOnReturn).count("clearStartMark("), 1);   // after the return: the alert's saved clear alone
    // and that path is reached for a ticked start alone (an Option start never clears a mark): the one call with
    // `true` sits in the body of the ticked view-mark write's failure
    QCOMPARE(choice.count("afterViewCouldNotStart(true)"), 1);
    const int tickedWrite = choice.indexOf("if (ticked && !graphics::writeStartMark(graphics::StartStage::View)) {");
    const int tickedWriteEnd = choice.indexOf("\n    }\n", tickedWrite);
    const int notSavedCall = choice.indexOf("afterViewCouldNotStart(true)");
    QVERIFY(tickedWrite > 0 && notSavedCall > tickedWrite && tickedWriteEnd > notSavedCall);
    // a start whose device stopped answering: no clear at all
    const QByteArray stopped = bodyOf(choice, "[[noreturn]] void endLaunchAfterFailedStart() {");
    QVERIFY(!stopped.isEmpty());
    QCOMPARE(stopped.count("clearStartMark("), 0);
    // the closing dialog's clear: only in the exit its button asks, only when a dialog was really sent (and, on
    // Windows, at the end of the one loss that leaves the Vulkan setting as it was: testTheLossReportsCallers)
    const QByteArray exit = bodyOf(choice, "void graphics::exitAfterLoss() {");
    QVERIFY(exit.indexOf("if (clearMarkWhenTheDialogCloses) {") > 0);
    QCOMPARE(choice.count("clearMarkWhenTheDialogCloses = true;"), 1);
    const QByteArray panel = bodyOf(choice, "void afterPanelCouldNotStart() {");
    const int asksDialog = panel.indexOf("if (plan.askClosingDialog) {");
    QVERIFY(asksDialog > 0 && panel.indexOf("clearMarkWhenTheDialogCloses = true;") > asksDialog);
    QVERIFY(panel.indexOf("clearMarkWhenTheDialogCloses = true;") < panel.indexOf("notices->noteStartCannotGoOn("));
    QCOMPARE(choice.count("clearMarkWhenTheDialogCloses = (startWho == sd::Who::Tick);"), 2);
    // the pair "untick + clear in one saved write": the mark stored empty FIRST (not saved), then the untick's one
    // waited save writes both (its file half: tests/vulkan-start-mark, testTheUntickAndTheClearAreOneSavedWrite)
    const QByteArray pair = bodyOf(choice, "void untickAndClearMarkSaved() {");
    const int markEmptied = pair.indexOf("graphics::clearStartMark(false);");
    const int unticked = pair.indexOf("graphics::untickVulkanSettingAndSave();");
    QVERIFY(markEmptied > 0 && unticked > markEmptied);
    // an untick only by a plan's or a decision's word, or the loss's own (unchanged). Seven in the text, six in any
    // one build: the loss's own is written twice in viewLostOnMain, Windows' form (skipped by the one loss that
    // keeps the setting: testTheLossReportsCallers) and every other platform's under the #else
    QCOMPARE(choice.count("graphics::untickVulkanSettingAndSave();"), 7);
    const QByteArray lostView = bodyOf(choice, "void viewLostOnMain(const gpu::ViewLoss& loss) {");
    QCOMPARE(lostView.count("graphics::untickVulkanSettingAndSave();"), 2);
    QVERIFY(lostView.contains("#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)\n"
                              "    if (!thisLossKeepsTheTick) {\n        graphics::untickVulkanSettingAndSave();\n    }\n"
                              "#else\n    graphics::untickVulkanSettingAndSave();\n#endif\n"));
}

// The tick's key and the mark's key: each named in ONE file of the app, and every settings handle on them a local
// of one function there. A handle answers from a copy of its own and saves that copy again when it ends
// (tests/vulkan-setting, testAHandleThatOutlivesTheUntickStoresTheTickAgain), so a kept one (a member, a static, one
// at file scope, one in another file) could store a tick or a mark again after the app cleared it.
void VulkanStartDecisionTests::testNoHandleOnTheTickOrTheMarkOutlivesItsCall() {
    const QByteArray setting = sourceText("interface/src/graphics/VulkanSetting.cpp");
    const QByteArray mark = sourceText("interface/src/graphics/VulkanStartMark.cpp");
    if (setting.isEmpty() || mark.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // each handle by its whole line, four spaces in: a statement of a function at the file's top level
    QCOMPARE(setting.count("Handle<"), 3);   // by the bare name: a using-declaration would not slip past
    QCOMPARE(setting.count("\n    const QString storedFor = Setting::Handle<QString>(QString::fromLatin1(TICK_KEY), QString()).get();\n"), 1);
    QCOMPARE(setting.count("\n    Setting::Handle<QString> tick(QString::fromLatin1(TICK_KEY), QString());\n"), 2);
    QCOMPARE(mark.count("Handle<"), 3);
    QCOMPARE(mark.count("\n    Setting::Handle<QString> mark(QString::fromLatin1(MARK_KEY), QString());\n"), 1);
    QCOMPARE(mark.count("\n    const QString stored = Setting::Handle<QString>(QString::fromLatin1(MARK_KEY), QString()).get();\n"), 1);
    QCOMPARE(mark.count("\n    Setting::Handle<QString>(QString::fromLatin1(MARK_KEY), QString()).set(QString());\n"), 1);
    for (const QByteArray& text : { setting, mark }) {
        QVERIFY(!text.contains("static Setting::Handle"));   // and the counts above leave none for a member
    }
    // no function that holds a handle across a save calls another function that stores the same key: the two whose
    // local lives across the settings' write hold no such call (the untick's body names itself once, in its opening
    // line, and setVulkanSettingTicked once, in a comment)
    const QByteArray write = bodyOf(mark, "bool graphics::writeStartMark(StartStage stage) {");
    QVERIFY(!write.isEmpty());
    QCOMPARE(write.count("writeStartMark("), 1);
    for (const char* other : { "clearStartMark(", "readStartMark(", "setVulkanSettingTicked(", "untickVulkanSettingAndSave(" }) {
        QCOMPARE(write.count(other), 0);
    }
    const QByteArray untick = bodyOf(setting, "void graphics::untickVulkanSettingAndSave() {");
    QVERIFY(!untick.isEmpty());
    QCOMPARE(untick.count("untickVulkanSettingAndSave("), 1);
    QCOMPARE(untick.count("setVulkanSettingTicked("), 1);
    QVERIFY(untick.contains("as setVulkanSettingTicked(false) stores"));
    for (const char* other : { "clearStartMark(", "writeStartMark(", "readStartMark(", "vulkanSettingTicked(" }) {
        QCOMPARE(untick.count(other), 0);
    }
    // each key's text in that one file and no other of the app's sources (the tests name them to plant values)
    const QStringList tickFiles = sourceFilesNaming("graphicsVulkanTickedForVersion");
    const QStringList markFiles = sourceFilesNaming("graphicsVulkanStartMark");
    QCOMPARE(tickFiles, QStringList({ QStringLiteral("interface/src/graphics/VulkanSetting.cpp") }));
    QCOMPARE(markFiles, QStringList({ QStringLiteral("interface/src/graphics/VulkanStartMark.cpp") }));
    // control: the walk does find a text that several files hold
    QVERIFY(sourceFilesNaming("clearStartMark(").size() >= 3);
}

void VulkanStartDecisionTests::testNothingAfterTheGateWaitsUnticksOrCloses() {
    const QByteArray choice = sourceText(CHOICE);
    const QByteArray startup = sourceText("interface/src/ApplicationStartup.cpp");
    if (choice.isEmpty() || startup.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    const QByteArray gate = bodyOf(choice, "void graphics::startWatchWorldPresented(bool presented) {");
    QVERIFY(!gate.isEmpty());
    for (const char* never : { "untick", "exitAfterLoss", "clearStartMark(true)", "noteStartCannotGoOn", "afterPanelCouldNotStart",
                               "panelStateNow(true)", "_Exit", "saveAll", "writeStartMark" }) {
        QVERIFY2(!gate.contains(never), never);
    }
    // the timer is stopped, deleted and its pointer null at the gate, whatever the rules answer
    const int asked = gate.indexOf("const int shotMs = startWatch.gate();");
    const int gone = gate.indexOf("delete startWatchTimer;\n        startWatchTimer = nullptr;");
    const int shot = gate.indexOf("startWatchShot = new QTimer();");
    QVERIFY(asked > 0 && gone > asked && shot > gone);
    QVERIFY(gate.contains("startWatchShot->setSingleShot(true);"));
    QCOMPARE(choice.count("startWatchShot = new QTimer();"), 1);
    QCOMPARE(choice.count("startWatchTimer = new QTimer();"), 1);
    // every end leaves both pointers null
    const QByteArray ends = bodyOf(choice, "void endStartWatchTimers() {");
    QVERIFY(ends.contains("startWatchTimer = nullptr;") && ends.contains("startWatchShot = nullptr;"));
    const QByteArray tick = bodyOf(choice, "void startWatchTick() {");
    QCOMPARE(tick.count("endStartWatchTimers();"), 4);   // ClearMark, EndTimer, GaveUp, PanelFailed
    QVERIFY(bodyOf(choice, "void endStartWatchAtALoss() {").contains("endStartWatchTimers();"));
    QVERIFY(bodyOf(choice, "void graphics::startWatchQuit() {").contains("endStartWatchTimers();"));
    // the application's one line at the gate, beside the build-ahead's
    QCOMPARE(startup.count("graphics::startWatchWorldPresented(physicsEnabled);"), 1);
    const int told = startup.indexOf("graphics::buildAheadWorldPresented(physicsEnabled);");
    const int watch = startup.indexOf("graphics::startWatchWorldPresented(physicsEnabled);");
    QVERIFY(told > 0 && watch > told && watch - told < 250);
}

void VulkanStartDecisionTests::testEveryExitOfAStartHandsItsLineToTheLogFirst() {
    const QByteArray choice = sourceText(CHOICE);
    if (choice.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // two exits of a start, each with the log handed over first, and TWO more: the loss that never reached the main
    // thread, by its first thread and by the second one behind it (testTheLossReportsCallers, testTheEndsCallers),
    // which may ask nothing of the log's writer
    QCOMPARE(choice.count("std::_Exit("), 4);
    QCOMPARE(choice.count("syncLogBeforeExit();\n    std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);"), 2);
    const QByteArray sync = bodyOf(choice, "void syncLogBeforeExit() {");
    QVERIFY(sync.contains("qApp->getLogger()->sync();"));
    QVERIFY(sync.indexOf("QCoreApplication::instance() && qApp->getLogger()") > 0);
}

void VulkanStartDecisionTests::testTheQuitIsTheRulesQuit() {
    const QByteArray choice = sourceText(CHOICE);
    const QByteArray shutdown = sourceText("interface/src/ApplicationShutdown.cpp");
    if (choice.isEmpty() || shutdown.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // right after the shutdown's first line, before any step that runs events
    const int first = shutdown.indexOf("_shutdownBegun = true;");
    const int quit = shutdown.indexOf("graphics::startWatchQuit();");
    const int notice = shutdown.indexOf("showClosingNotice(_window);", first);
    QVERIFY(first > 0 && quit > first && notice > quit);
    QCOMPARE(shutdown.count("graphics::startWatchQuit();"), 1);
    // and it asks the rules' quit(), which runs the tick and acts on its answer: no tick and no rule (b) of its own
    const QByteArray body = bodyOf(choice, "void graphics::startWatchQuit() {");
    QVERIFY(!body.isEmpty());
    QCOMPARE(body.count("startWatch.quit("), 1);
    QVERIFY(!body.contains("quitClearsMark") && !body.contains(".tick("));
    for (const char* never : { "untick", "exitAfterLoss", "clearStartMark(true)", "noteStartCannotGoOn", "panelStateNow(true)" }) {
        QVERIFY2(!body.contains(never), never);
    }
    QCOMPARE(choice.count("quitClearsMark"), 0);
}

// rendering 11-28 (pm's ruling (a)): on Windows with Qt 6 the quit ends inside ~Application (endBeforeQtTeardown's
// TerminateProcess), before main()'s _exit, so the code the event loop was asked to end with (44 after a loss) is
// handed there: main() sets it on the app right after exec(), the destructor reads it, and the end exits with it.
// Single-line patterns only, so a Windows checkout's CRLF line ends read the same.
void VulkanStartDecisionTests::testTheLossExitCodeReachesTheWindowsEnd() {
    const QByteArray shutdown = sourceText("interface/src/ApplicationShutdown.cpp");
    const QByteArray mainText = sourceText("interface/src/main.cpp");
    if (shutdown.isEmpty() || mainText.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    QCOMPARE(shutdown.count("TerminateProcess(GetCurrentProcess(), 0)"), 0);
    QCOMPARE(shutdown.count("std::_Exit(0)"), 0);
    QCOMPARE(shutdown.count("TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exitCode));"), 1);
    QCOMPARE(shutdown.count("endBeforeQtTeardown(_logger, property(EXIT_CODE_PROPERTY).toInt());"), 1);
    QCOMPARE(mainText.count("app.setProperty(EXIT_CODE_PROPERTY, exitCode);"), 1);
    const int loopEnded = mainText.indexOf("exitCode = app.exec();");
    const int handed = mainText.indexOf("app.setProperty(EXIT_CODE_PROPERTY, exitCode);");
    const int normalExit = mainText.indexOf("\"Normal exit.\"");
    QVERIFY(loopEnded > 0 && handed > loopEnded && normalExit > handed);
}

// ---- the report of a loss ----

void VulkanStartDecisionTests::testALossIsReportedOnce() {
    lossreport::Reports reports;
    QVERIFY(reports.takeReport());
    QVERIFY(!reports.takeReport());   // a second report does nothing
    QVERIFY(!reports.takeReport());
    // and not once the end is under way, nor after the quit began
    reports.noteTheEndIsUnderWay();
    QVERIFY(!reports.takeReport());
    reports.noteQuitBegun();
    QVERIFY(!reports.takeReport());
}

void VulkanStartDecisionTests::testTheNumberEndsWhatHasNotBegunToEnd() {
    // the main thread never took the call. And the SAME facts stand for a main thread that took the call but never
    // reached the cut (stuck in the untick's save, or a start asking again for its event loop): taking the call
    // tells the rules nothing, so both are ended (testTheLossReportsCallers pins where the one fact is said)
    lossreport::Reports stuck;
    QVERIFY(stuck.takeReport());
    QVERIFY(stuck.waitMayBegin());
    QVERIFY(stuck.mustEndAfterTheWait());

    // the end is under way (the exit asked, or the input cut and the dialog sent): the main thread goes on by itself
    lossreport::Reports ending;
    QVERIFY(ending.takeReport());
    QVERIFY(ending.waitMayBegin());
    ending.noteTheEndIsUnderWay();
    QVERIFY(!ending.mustEndAfterTheWait());
}

void VulkanStartDecisionTests::testNoEndByTheNumberOnceTheQuitHasBegun() {
    // a loss reported while the app closes: not taken (nothing is queued), no wait, no end; however often
    lossreport::Reports closing;
    closing.noteQuitBegun();
    QVERIFY(!closing.takeReport());
    QVERIFY(!closing.takeReport());
    QVERIFY(!closing.waitMayBegin());
    QVERIFY(!closing.mustEndAfterTheWait());

    // the quit begins between a taken report's two questions: the call is queued, no thread is made
    lossreport::Reports between;
    QVERIFY(between.takeReport());
    between.noteQuitBegun();
    QVERIFY(!between.waitMayBegin());
    QVERIFY(!between.mustEndAfterTheWait());

    // a quit that begins DURING the wait, the loss never taken (the loop had ended): no end by the number
    lossreport::Reports quitDuringTheWait;
    QVERIFY(quitDuringTheWait.takeReport());
    QVERIFY(quitDuringTheWait.waitMayBegin());
    quitDuringTheWait.noteQuitBegun();
    QVERIFY(!quitDuringTheWait.mustEndAfterTheWait());

    // and with both facts
    quitDuringTheWait.noteTheEndIsUnderWay();
    QVERIFY(!quitDuringTheWait.mustEndAfterTheWait());
}

void VulkanStartDecisionTests::testTheLossReportsCallers() {
    const QByteArray choice = sourceText(CHOICE);
    if (choice.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // the quit says so before anything else of its own
    const QByteArray quit = bodyOf(choice, "void graphics::startWatchQuit() {");
    const int said = quit.indexOf("lossReports.noteQuitBegun();");
    QVERIFY(said > 0 && said < quit.indexOf("startWatch.state()"));
    QCOMPARE(choice.count("lossReports.noteQuitBegun();"), 1);
    // the end is said to be under way in ONE place: afterTheUntick, past its ask-again return and past the quit's
    // branch, before the first step of the end. Never in the queued call itself: the save and the wait for the
    // event loop come after that
    const QByteArray onMain = bodyOf(choice, "void viewLostOnMain(const gpu::ViewLoss& loss) {");
    QVERIFY(!onMain.isEmpty() && !onMain.contains("lossReports."));
    const QByteArray after = bodyOf(choice, "void afterTheUntick(const gpu::ViewLoss& loss) {");
    const int askAgain = after.indexOf("QTimer::singleShot(ASK_AGAIN_MS");
    const int closing = after.indexOf("qApp->isShutdownBegun()");
    const int under = after.indexOf("lossReports.noteTheEndIsUnderWay();");
    QVERIFY(askAgain > 0 && closing > askAgain && under > closing);
    QVERIFY(under < after.indexOf("VehicleSimulation::localDriverLetGo();"));
    QVERIFY(under < after.indexOf("closeAtOnce("));
    // (the input cut's filter is installed through graphics/LossInputCut.h: the call here is losscut::install)
    QVERIFY(after.indexOf("losscut::install(qApp)") > 0 && under < after.indexOf("losscut::install(qApp)"));
    QCOMPARE(after.count("installEventFilter("), 0);
    QCOMPARE(choice.count("lossReports.noteTheEndIsUnderWay();"), 1);
    // one report is taken before the call is queued, and the wait is asked for after it: in ONE function, which
    // both kinds of loss go through
    const QByteArray handOn = bodyOf(choice, "void handLossOn(QCoreApplication* app, const gpu::ViewLoss& loss, bool keepsTheTick) {");
    const int taken = handOn.indexOf("lossReports.takeReport()");
    const int queued = handOn.indexOf("QMetaObject::invokeMethod(");
    const int wait = handOn.indexOf("startTheWaitForTheEnd();");
    QVERIFY(taken > 0 && queued > taken && wait > queued);
    QCOMPARE(choice.count("startTheWaitForTheEnd();"), 1);
    // A PANEL THAT STOPPED ANSWERING LEAVES THE VULKAN CHECKBOX AS IT IS, and it is the only loss that does. The
    // fact is written in one place, inside the queued call (the main thread), so a
    // report that was not taken changes nothing; the display path's loss and a removed device say false
    QCOMPARE(choice.count("thisLossKeepsTheTick = "), 2);   // its declaration (false) and the queued call's write
    QVERIFY(handOn.contains("thisLossKeepsTheTick = keepsTheTick;\n        viewLostOnMain(copy);"));
    QCOMPARE(choice.count("handLossOn(app, loss, true);"), 1);
    QCOMPARE(choice.count("handLossOn(app, loss, false);"), 1);
    const QByteArray stopped = bodyOf(choice, "void panelStoppedAnswering() {");
    QVERIFY(stopped.contains("handLossOn(app, loss, true);") && !stopped.contains("viewLost("));
    const QByteArray removed = bodyOf(choice, "void panelDeviceRemoved(long reason) {");
    QVERIFY(removed.contains("viewLost(loss);") && !removed.contains("handLossOn("));
    const QByteArray lost = bodyOf(choice, "void viewLost(const gpu::ViewLoss& loss) {");
    QVERIFY(lost.contains("handLossOn(app, loss, false);"));
    // THE TWO REPORTERS ARE HANDED TO THE PANELS' CODE ONCE EACH, in one place: at the Vulkan view's choice, right
    // after the display path's own reporter is named, inside a Windows + Qt 6 block. Each setter's name appears
    // nowhere else in the file, and neither reporter is marked as unused any more
    const char* const handRemoved = "hifi::qml::impl::setPanelDeviceRemovedHandler(&panelDeviceRemoved);";
    const char* const handStopped = "hifi::qml::impl::setPanelStoppedAnsweringHandler(&panelStoppedAnswering);";
    QCOMPARE(choice.count(handRemoved), 1);
    QCOMPARE(choice.count(handStopped), 1);
    QCOMPARE(choice.count("setPanelDeviceRemovedHandler"), 1);
    QCOMPARE(choice.count("setPanelStoppedAnsweringHandler"), 1);
    const int named = choice.indexOf("choice.viewLost = &viewLost;\n#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)\n");
    QVERIFY(named > 0);
    const int handedRemoved = choice.indexOf(handRemoved, named);
    const int handedStopped = choice.indexOf(handStopped, named);
    const int blockEnd = choice.indexOf("#endif", named);
    QVERIFY(handedRemoved > named && handedStopped > handedRemoved && blockEnd > handedStopped);
    QCOMPARE(choice.count("#include <qml/impl/D3D11Surfaces.h>"), 1);
    QVERIFY(!choice.contains("[[maybe_unused]] void panel"));

    // A WEB ENTITY'S SURFACE IS MARKED WHERE IT IS BUILT (Windows + Qt 6), and the row fails when the call is gone
    // or has moved: once as a plain call and once inside the root item's connection, both after the surface is
    // acquired, in a Windows + Qt 6 block of their own that lies inside no other conditional block
    const QByteArray web = sourceText("libraries/entities-renderer/src/RenderableWebEntityItem.cpp");
    QVERIFY(!web.isEmpty());
    const QByteArray build = bodyOf(web, "void WebEntityRenderer::buildWebSurface(const EntityItemPointer& entity, const QString& newSourceURL) {");
    const int acquired = build.indexOf("WebEntityRenderer::acquireWebSurface(");
    QVERIFY(acquired > 0);
    const int blockStart = build.indexOf("#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)\n", acquired);
    const int markBlockEnd = build.indexOf("#endif", blockStart);
    QVERIFY(blockStart > acquired && markBlockEnd > blockStart);
    const QByteArray before = build.left(blockStart);
    QCOMPARE(before.count("\n#if"), before.count("\n#endif"));   // every earlier conditional block is closed
    const QByteArray block = build.mid(blockStart, markBlockEnd - blockStart);
    QVERIFY(!block.contains("\n#if") && !block.contains("\n#else"));
    QVERIFY(block.contains("\n        markIfAWorldsPage(_webSurface, appOwned);\n"));
    QVERIFY(block.contains("&::hifi::qml::OffscreenSurface::rootItemCreated, this,"));
    QVERIFY(block.contains("[this, appOwned](QQuickItem*) { markIfAWorldsPage(_webSurface, appOwned); }"));
    QCOMPARE(block.count("markIfAWorldsPage("), 2);
    QCOMPARE(build.count("markIfAWorldsPage("), 2);
    // the helper gives nothing on for a surface the app made itself, and it is the file's one caller of the mark
    const QByteArray helper = bodyOf(web, "void markIfAWorldsPage(const QSharedPointer<OffscreenQmlSurface>& surface, bool appOwned) {");
    const int appMade = helper.indexOf("if (appOwned || !surface) {\n        return;\n    }");
    const int marked = helper.indexOf("hifi::qml::impl::markAsWorldsPage(source.get());");
    QVERIFY(appMade > 0 && marked > appMade);
    QCOMPARE(web.count("markAsWorldsPage("), 1);
    // the untick is skipped for that loss only
    QVERIFY(onMain.contains("if (!thisLossKeepsTheTick) {\n        graphics::untickVulkanSettingAndSave();\n    }"));
    // THAT LOSS HAS A CLOSING DIALOG OF ITS OWN (the two others say the setting is off). Before the input cut: only
    // its own notice's receiver counts, and with none it closes at once with its own fixed line
    QCOMPARE(after.count("if (thisLossKeepsTheTick) {"), 2);
    const int keeps = after.indexOf("if (thisLossKeepsTheTick) {");
    const int noDialog = after.indexOf("if (!dialogHasReceiver) {\n        closeAtOnce(whyNoDialog);\n        return;\n    }");
    const int cut = after.indexOf("losscut::install(qApp)");
    QVERIFY(keeps > under && noDialog > keeps && cut > noDialog);
    const QByteArray chosen = after.mid(keeps, noDialog - keeps);
    QVERIFY(chosen.contains("dialogHasReceiver = notices->panelStoppedRespondingHasReceiver();"));
    QVERIFY(chosen.contains("whyNoDialog = \"a panel stopped answering; the Vulkan setting is left as it was\";"));
    QCOMPARE(after.count("closeAtOnce(whyNoDialog);"), 1);
    // AND ITS START'S MARK GOES AT ITS END, ON BOTH WAYS OUT: asked for once, before the receiver's choice, so the
    // close at once and the dialog's button both end through it; only for a start asked by the checkbox (a start
    // asked by the option has no mark). No other close at once asks for it: the file writes the fact in five
    // places (its declaration, this one, the two "now off" losses' one line, the start that cannot go on, and the
    // exit's own reset)
    QVERIFY(chosen.contains("clearMarkWhenTheDialogCloses = (startWho == sd::Who::Tick);"));
    QCOMPARE(after.count("clearMarkWhenTheDialogCloses = (startWho == sd::Who::Tick);"), 2);
    QCOMPARE(after.count("clearMarkWhenTheDialogCloses = "), 2);
    QCOMPARE(choice.count("clearMarkWhenTheDialogCloses = "), 5);
    const QByteArray exits = bodyOf(choice, "void graphics::exitAfterLoss() {");
    QVERIFY(exits.contains("if (clearMarkWhenTheDialogCloses) {") && exits.contains("graphics::clearStartMark(false);"));
    QVERIFY(bodyOf(choice, "void closeAtOnce(const char* why) {").contains("graphics::exitAfterLoss();"));
    // after the cut, the let-go and the microphone: its own notice is sent, then nothing. The "now off" notices and
    // their own line for the start's mark come only after its return
    const int sends = after.indexOf("if (thisLossKeepsTheTick) {", keeps + 1);
    const int mic = after.indexOf("noteMicrophoneMutedForThisRun();");
    QVERIFY(mic > cut && sends > mic);
    QVERIFY(after.mid(sends, 700).contains("notices->notePanelStoppedResponding(details);\n        return;\n    }\n#endif"));
    QCOMPARE(choice.count("notePanelStoppedResponding("), 1);
    QVERIFY(after.indexOf("clearMarkWhenTheDialogCloses = ", sends) > sends);
    QVERIFY(after.indexOf("notices->noteGpuLost(") > sends && after.indexOf("notices->notePictureLost(") > sends);
    // the waiting thread: asks the rules before it is made and after its sleep; made inside a try; and asks nothing
    // of Qt, the application object or the log's writer (the main thread may be stuck holding any of them)
    const QByteArray waiting = bodyOf(choice, "void startTheWaitForTheEnd() {");
    QVERIFY(!waiting.isEmpty());
    const int may = waiting.indexOf("lossReports.waitMayBegin()");
    const int tried = waiting.indexOf("try {");
    const int made = waiting.indexOf("std::thread(");
    const int must = waiting.indexOf("lossReports.mustEndAfterTheWait()");
    const int end = waiting.indexOf("std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);");
    QVERIFY(may > 0 && tried > may && made > tried && must > made && end > must);
    QVERIFY(waiting.contains("} catch (const std::system_error&) {"));
    for (const char* never : { "qApp", "QCoreApplication", "qCritical", "qWarning", "syncLogBeforeExit", "getLogger", "QTimer",
                               "untick", "exitAfterLoss" }) {
        QVERIFY2(!waiting.contains(never), never);
    }
    QCOMPARE(choice.count("std::thread("), 2);   // the wait, and the second thread behind it (testTheEndsCallers)
    // everything of it is Windows + Qt 6 only: each use sits right under that guard's line or inside the two bodies
    // above (read by eye at review; counted here so a new use is noticed)
    QCOMPARE(choice.count("lossReports."), 7);   // the sixth: the first thread's question again after the marker;
                                                 // the seventh: the second thread's (testTheEndsCallers)
}

// ---- the marker of a silent end (graphics/VulkanSilentEnd.h) ----

namespace {

const QByteArray MARKER_VERSION = "1.1.5-test";
const qint64 MARKER_NOW = 1795900000;   // a fixed "now" for the line's rules

QByteArray lineOf(const QByteArray& version, qint64 time, const QByteArray& count) {
    return version + '|' + QByteArray::number(time) + '|' + count + '\n';
}

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(bytes), (qint64)bytes.size());
}

}   // namespace

// M1 + M2: one exact line, three fields, each inside its range, and nothing else in the file
void VulkanStartDecisionTests::testTheMarkersLine() {
    const silentend::Found once = silentend::parse(lineOf(MARKER_VERSION, MARKER_NOW - 60, "1"), MARKER_VERSION, MARKER_NOW);
    QVERIFY(once.found);
    QCOMPARE(once.count, 1);
    QCOMPARE(once.time, MARKER_NOW - 60);
    const silentend::Found twice = silentend::parse(lineOf(MARKER_VERSION, MARKER_NOW - 60, "2"), MARKER_VERSION, MARKER_NOW);
    QVERIFY(twice.found);
    QCOMPARE(twice.count, 2);
    // the clock may be a little ahead, and no more
    QVERIFY(silentend::parse(lineOf(MARKER_VERSION, MARKER_NOW + silentend::CLOCK_SKEW_SECONDS, "1"), MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(lineOf(MARKER_VERSION, MARKER_NOW + silentend::CLOCK_SKEW_SECONDS + 1, "1"), MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(lineOf(MARKER_VERSION, 1599999999, "1"), MARKER_VERSION, MARKER_NOW).found);   // before 2020
    QVERIFY(!silentend::parse(lineOf(MARKER_VERSION, 0, "1"), MARKER_VERSION, MARKER_NOW).found);
    // the count is 1 or 2
    for (const char* count : { "0", "3", "11", "", "-1", " 1", "1 ", "one" }) {
        QVERIFY2(!silentend::parse(lineOf(MARKER_VERSION, MARKER_NOW, count), MARKER_VERSION, MARKER_NOW).found, count);
    }
    // another version, older or newer, is not this version's marker
    QVERIFY(!silentend::parse(lineOf("1.1.6", MARKER_NOW, "1"), MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(lineOf("1.1.5-tes", MARKER_NOW, "1"), MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(lineOf(MARKER_VERSION, MARKER_NOW, "1"), "", MARKER_NOW).found);
    QVERIFY(!silentend::parse(lineOf("a b", MARKER_NOW, "1"), "a b", MARKER_NOW).found);   // a reader's version that is not plain
    // nothing before, between or after
    const QByteArray good = lineOf(MARKER_VERSION, MARKER_NOW, "1");
    QVERIFY(!silentend::parse(QByteArray(), MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(good.left(good.size() - 1), MARKER_VERSION, MARKER_NOW).found);        // no line end
    QVERIFY(!silentend::parse(good + good, MARKER_VERSION, MARKER_NOW).found);                       // two lines
    QVERIFY(!silentend::parse(good + "x", MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse("\n" + good, MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(MARKER_VERSION + "|" + QByteArray::number(MARKER_NOW) + "|1|https://example.invalid\n", MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(MARKER_VERSION + "|+" + QByteArray::number(MARKER_NOW) + "|1\n", MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(MARKER_VERSION + "|1795900000000000000000|1\n", MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(QByteArray(silentend::MAX_BYTES + 1, 'a'), MARKER_VERSION, MARKER_NOW).found);
    QVERIFY(!silentend::parse(QByteArray("\xff\xd8\xff\xe0\x00\x10JFIF\x00\n", 12), MARKER_VERSION, MARKER_NOW).found);   // a picture's first bytes
    // THIS BUILD's own version text is one the marker can carry (a version with a space or another character
    // outside letters, digits and . _ + - would leave no marker at all: makeReady says so once, at the view's start)
    const QByteArray thisBuild = BuildInfo::VERSION.toLatin1();
    QVERIFY2(silentend::parse(lineOf(thisBuild, MARKER_NOW, "1"), thisBuild, MARKER_NOW).found, thisBuild.constData());
    // THE LONGEST LINE THERE IS fills the writer's buffer exactly and no more (physics, on draft 2): a version of
    // 40 characters and a time of 12 digits. And the reader takes exactly what the writer makes.
    QCOMPARE(silentend::LINE_CAPACITY, 56);
    const QByteArray longest(40, 'v');
    char buffer[64];
    memset(buffer, '#', sizeof(buffer));
    QCOMPARE(silentend::makeLine(buffer, silentend::LINE_CAPACITY, longest.constData(), 999999999999LL, 2), 56);
    QCOMPARE(QByteArray(buffer, 56), longest + "|999999999999|2\n");
    QCOMPARE(buffer[56], '#');   // nothing past the line, not even an end mark
    QVERIFY(silentend::LINE_CAPACITY <= silentend::MAX_BYTES);
    QCOMPARE(silentend::makeLine(buffer, silentend::LINE_CAPACITY - 1, longest.constData(), 1, 1), 0);   // too small: nothing
    QCOMPARE(silentend::makeLine(buffer, 64, QByteArray(60, 'w').constData(), 1, 1), 40 + 5);   // a longer version is cut at 40: 40 + "|1|1" + the line end
    QCOMPARE(silentend::makeLine(buffer, 64, "v", -5, 1), 6);                                   // "v|0|1\n"
    QCOMPARE(QByteArray(buffer, 6), QByteArray("v|0|1\n"));
    QCOMPARE(silentend::makeLine(buffer, 64, "v", 1000000000000LL, 2), 6);                      // 13 digits: written as 0
    QCOMPARE(QByteArray(buffer, 6), QByteArray("v|0|2\n"));
    const int made = silentend::makeLine(buffer, 64, MARKER_VERSION.constData(), MARKER_NOW - 7, 1);
    const silentend::Found madeAndRead = silentend::parse(QByteArray(buffer, made), MARKER_VERSION, MARKER_NOW);
    QVERIFY(madeAndRead.found);
    QCOMPARE(madeAndRead.count, 1);
    QCOMPARE(madeAndRead.time, MARKER_NOW - 7);
    // the name ends in nothing a snapshot is saved as
    const QByteArray name(silentend::FILE_NAME);
    for (const char* ending : { ".jpg", ".jpeg", ".png", ".gif", ".webp", ".json", ".js", ".html" }) {
        QVERIFY2(!name.endsWith(ending), ending);
    }
    QVERIFY(!name.contains('/') && !name.contains('\\'));
}

// M2: whatever lies in the marker's place and is not this version's marker is removed and counts for nothing
void VulkanStartDecisionTests::testWhatIsNotAMarkerIsRemovedAndNotCounted() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = silentend::pathBeside(folder.filePath("Interface.json"));
    QCOMPARE(QFileInfo(path).absolutePath(), QFileInfo(folder.path()).absoluteFilePath());
    QCOMPARE(QFileInfo(path).fileName(), QString::fromLatin1(silentend::FILE_NAME));
    QVERIFY(silentend::pathBeside(QString()).isEmpty());

    // nothing there: nothing found, nothing said, nothing made
    bool notAMarker = true;
    QVERIFY(!silentend::take(path, MARKER_VERSION, MARKER_NOW, &notAMarker).found);
    QVERIFY(!notAMarker);
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!silentend::take(QString(), MARKER_VERSION, MARKER_NOW, &notAMarker).found);

    const QList<QByteArray> notMarkers = {
        QByteArray(silentend::MAX_BYTES + 1, '1'),            // one byte too many
        QByteArray(1024 * 1024, 'x'),                         // a big file: read no further than the limit
        QByteArray("\xff\xd8\xff\xe0 a picture\n"),          // other bytes
        lineOf("9.9.9", MARKER_NOW, "1"),                            // a version this build is not
        lineOf(MARKER_VERSION, MARKER_NOW + 86400, "1"),                    // a time a day ahead
        lineOf(MARKER_VERSION, MARKER_NOW, "3"),                            // a count that is not 1 or 2
        QByteArray()                                          // an empty file
    };
    for (const QByteArray& bytes : notMarkers) {
        writeFile(path, bytes);
        notAMarker = false;
        const silentend::Found found = silentend::take(path, MARKER_VERSION, MARKER_NOW, &notAMarker);
        QVERIFY(!found.found);
        QCOMPARE(found.count, 0);
        QVERIFY(notAMarker);
        QVERIFY(!QFileInfo::exists(path));   // removed
    }
    // a link in the marker's place is not followed: the link goes, what it points at stays and is not read
    const QString elsewhere = folder.filePath("elsewhere.txt");
    writeFile(elsewhere, lineOf(MARKER_VERSION, MARKER_NOW, "2"));
    if (QFile::link(elsewhere, path) && QFileInfo(path).isSymLink()) {
        notAMarker = false;
        QVERIFY(!silentend::take(path, MARKER_VERSION, MARKER_NOW, &notAMarker).found);
        QVERIFY(notAMarker);
        QVERIFY(!QFileInfo(path).isSymLink());
        QVERIFY(QFileInfo::exists(elsewhere));
    }
    // NOT SHOWN ON WINDOWS: there QFile::link writes a shortcut FILE at the path (not a symbolic link, so the block
    // above is skipped); it is an ordinary file, as the rows above already are. Whatever it left goes before the control.
    QFile::remove(path);
    // control: this version's marker IS found, once, and is gone after
    writeFile(path, lineOf(MARKER_VERSION, MARKER_NOW - 5, "2"));
    notAMarker = true;
    const silentend::Found found = silentend::take(path, MARKER_VERSION, MARKER_NOW, &notAMarker);
    QVERIFY(found.found);
    QCOMPARE(found.count, 2);
    QVERIFY(!notAMarker);
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!silentend::take(path, MARKER_VERSION, MARKER_NOW).found);   // never counted twice
}

// M7: once = said, and Vulkan stays; the run right after ends the same way = the untick and "again"
void VulkanStartDecisionTests::testASilentEndOnceThenAgain() {
    standInTicked = true;
    // run 1: a usual start with Vulkan, ended silently
    const Decision first = oneRun(true);
    QCOMPARE(first.path, Path::TryVulkan);
    QCOMPARE(first.notice, Kind::None);
    QCOMPARE(first.silentEndCountForThisRun, 1);
    QCOMPARE(standInSilentEndOnDisk, 1);
    // run 2: told once, Vulkan still tried, the checkbox untouched, nothing stored; it ends silently too
    const Decision second = oneRun(true);
    QCOMPARE(second.path, Path::TryVulkan);
    QCOMPARE(second.who, Who::Tick);
    QCOMPARE(second.store, Store::Nothing);
    QCOMPARE(second.notice, Kind::SilentEndLastTime);
    QCOMPARE(second.silentEnd.count, 1);
    QCOMPARE(second.silentEndCountForThisRun, 2);
    QVERIFY(standInTicked);
    QCOMPARE(standInSilentEndOnDisk, 2);
    // run 3: Vulkan is switched off in one saved write, and said
    const Decision third = oneRun(false);
    QCOMPARE(third.path, Path::OpenGL);
    QCOMPARE(third.who, Who::Nobody);
    QCOMPARE(third.store, Store::UntickAndClearMark);
    QCOMPARE(third.notice, Kind::SilentEndAgain);
    QCOMPARE(third.silentEnd.count, 2);
    QVERIFY(!standInTicked);
    QCOMPARE(standInSilentEndOnDisk, 0);
    // run 4: silent, on OpenGL
    const Decision fourth = oneRun(false);
    QCOMPARE(fourth.path, Path::OpenGL);
    QCOMPARE(fourth.notice, Kind::None);
    QCOMPARE(fourth.store, Store::Nothing);
    // the person ticks the checkbox again: a fresh start, counted from 1
    standInTicked = true;
    const Decision fifth = oneRun(true);
    QCOMPARE(fifth.path, Path::TryVulkan);
    QCOMPARE(fifth.notice, Kind::None);
    QCOMPARE(standInSilentEndOnDisk, 1);
}

// M5 + M7: a run that ends any other way between two silent ends starts the count again
void VulkanStartDecisionTests::testAnOrdinaryCloseBetweenStartsTheCountAgain() {
    standInTicked = true;
    oneRun(true);                               // a silent end
    const Decision told = oneRun(false);        // told once; this run closes the ordinary way and leaves nothing
    QCOMPARE(told.notice, Kind::SilentEndLastTime);
    QCOMPARE(standInSilentEndOnDisk, 0);
    const Decision quiet = oneRun(true);        // nothing to say; a silent end again
    QCOMPARE(quiet.notice, Kind::None);
    QCOMPARE(quiet.path, Path::TryVulkan);
    QCOMPARE(quiet.silentEndCountForThisRun, 1);
    QCOMPARE(standInSilentEndOnDisk, 1);        // 1, not 2
    const Decision again = oneRun(false);
    QCOMPARE(again.notice, Kind::SilentEndLastTime);   // once more "last time": the checkbox stays on
    QCOMPARE(again.store, Store::Nothing);
    QVERIFY(standInTicked);
}

// M5 + M7: the start's mark and the marker both found = the start's own dialog only, and the marker is gone
void VulkanStartDecisionTests::testBothMarksGiveTheStartsOwnDialogOnly() {
    for (const int count : { 1, 2 }) {
        standInTicked = true;
        standInMarkFound = true;
        standInSilentEndOnDisk = count;
        const Decision decision = oneRun(false);
        QCOMPARE(decision.path, Path::OpenGL);
        QCOMPARE(decision.store, Store::UntickAndClearMark);
        QCOMPARE(decision.notice, Kind::HungLastTime);
        QVERIFY(!decision.silentEnd.found);
        QCOMPARE(standInSilentEndOnDisk, 0);   // taken, so it cannot be counted by a later start
        // the start after it says nothing
        const Decision next = oneRun(false);
        QCOMPARE(next.notice, Kind::None);
        QCOMPARE(next.path, Path::OpenGL);
    }
    // a second launch while the first is still in its start: nothing touched, the marker included
    standInTicked = true;
    standInMarkFound = true;
    standInWriterRuns = true;
    standInSilentEndOnDisk = 1;
    silentEndTakes = 0;   // the runs above took it; this launch must not
    const Decision beside = decideStart(inputsFor(Asked::Nothing));
    QCOMPARE(beside.path, Path::OpenGL);
    QCOMPARE(beside.notice, Kind::None);
    QCOMPARE(standInSilentEndOnDisk, 1);
    QCOMPARE(silentEndTakes, 0);
}

// the run that ended had saved its untick before it stuck: said once, as off, and nothing stored
void VulkanStartDecisionTests::testASilentEndWithTheCheckboxOffAlready() {
    for (const int count : { 1, 2 }) {
        standInTicked = false;
        standInSilentEndOnDisk = count;
        const Decision decision = decideStart(inputsFor(Asked::Nothing));
        QCOMPARE(decision.path, Path::OpenGL);
        QCOMPARE(decision.who, Who::Nobody);
        QCOMPARE(decision.store, Store::Nothing);
        QCOMPARE(decision.notice, Kind::SilentEndLastTimeNowOff);
        QCOMPARE(standInSilentEndOnDisk, 0);
        QCOMPARE(decideStart(inputsFor(Asked::Nothing)).notice, Kind::None);
    }
}

// the marker is looked for exactly where the two keys are read, and nowhere else
void VulkanStartDecisionTests::testNoMarkerIsTakenWhereNoKeyIsRead() {
    standInTicked = true;
    for (const Asked asked : { Asked::OpenGL, Asked::Vulkan, Asked::Unknown }) {
        standInSilentEndOnDisk = 2;
        const Decision decision = decideStart(inputsFor(asked));
        QCOMPARE(decision.notice, Kind::None);
        QCOMPARE(decision.store, Store::Nothing);
        QCOMPARE(standInSilentEndOnDisk, 2);
    }
    Inputs inputs = inputsFor(Asked::Nothing);
    inputs.launchMakesAView = false;
    decideStart(inputs);
    inputs.launchMakesAView = true;
    inputs.panelsDrawnInVulkan = false;
    decideStart(inputs);
    inputs.panelsDrawnInVulkan = true;
    inputs.buildCanRunVulkan = false;
    decideStart(inputs);
    QCOMPARE(silentEndTakes, 0);
    QCOMPARE(standInSilentEndOnDisk, 2);
    // control: the usual start takes it, once
    inputs.buildCanRunVulkan = true;
    QCOMPARE(decideStart(inputs).notice, Kind::SilentEndAgain);
    QCOMPARE(silentEndTakes, 1);
}

// M4, with real files: not made ready = nothing left; made ready = the end's one call leaves exactly the line, and
// the next start's read finds it, removes it and finds nothing after. (makeReady answers once in a process, so
// this is the one row that calls it.)
void VulkanStartDecisionTests::testTheEndLeavesTheMarkerAndTheNextStartTakesIt() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = silentend::pathBeside(folder.filePath("Interface.json"));
    // before anything is made ready, the end leaves nothing (a start by the option; every system but Windows)
    QVERIFY(!silentend::leave());
    silentend::takeBack();   // nothing made ready: nothing is removed either
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(QDir(folder.path()).entryList(QDir::Files).isEmpty());
    // what is refused, with nothing kept
    QVERIFY(!silentend::makeReady(QString(), MARKER_VERSION, 1));
    QVERIFY(!silentend::makeReady(path, "not plain", 1));
    QVERIFY(!silentend::makeReady(path, MARKER_VERSION, 0));
    QVERIFY(!silentend::makeReady(path, MARKER_VERSION, 3));
    QVERIFY(!silentend::makeReady(folder.filePath(QString(2000, QLatin1Char('a'))), MARKER_VERSION, 1));
    QVERIFY(!silentend::leave());
    QVERIFY(QDir(folder.path()).entryList(QDir::Files).isEmpty());
    // made ready: no file is touched by that
    QVERIFY(silentend::makeReady(path, MARKER_VERSION, 2));
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!silentend::makeReady(folder.filePath("another"), MARKER_VERSION, 1));   // once; the first stands
    // SOMETHING ALREADY AT THE PATH (security's MUST 1): left exactly as it is, and no marker. A file first.
    const QByteArray theirs("someone else's bytes, longer than a marker's line would be: none of it may be cut or changed\n");
    writeFile(path, theirs);
    QVERIFY(!silentend::leave());
    {
        QFile untouched(path);
        QVERIFY(untouched.open(QIODevice::ReadOnly));
        QCOMPARE(untouched.readAll(), theirs);
    }
    QVERIFY(QFile::remove(path));
    // a link at the path: never followed; what it points at is not made, cut or written
    const QString target = folder.filePath("Interface.json");
    writeFile(target, theirs);
    // WHATEVER QFile::link MADE AT THE PATH IS REFUSED AND THEN REMOVED BY THIS ROW. On Windows it is a shortcut FILE
    // (QFileInfo::isSymLink() is false for a name without '.lnk'), so there these two blocks show 'a file at the path
    // is left as it is' once more, and the row's own leftover never reaches THE END'S CALL below (the laptop's first
    // run, 11-28: the leftover shortcut made leave() refuse there, rightly).
    // NOT SHOWN ON WINDOWS BY THIS ROW (the gap, security's SHOULD): a real reparse point at the path (a symbolic
    // link or a junction), which is what the end's 'never followed' open is for there; that needs its own Windows row.
    if (QFile::link(target, path)) {
        QVERIFY(!silentend::leave());
        QFile untouched(target);
        QVERIFY(untouched.open(QIODevice::ReadOnly));
        QCOMPARE(untouched.readAll(), theirs);
        untouched.close();
        QVERIFY(QFile::remove(path));
    }
    QVERIFY(!QFileInfo::exists(path) && !QFileInfo(path).isSymLink());
    const QString nowhere = folder.filePath("not-there-yet");
    if (QFile::link(nowhere, path)) {
        QVERIFY(!silentend::leave());
        QVERIFY(!QFileInfo::exists(nowhere));   // a link to nothing: its target is not made
        QVERIFY(QFile::remove(path));
    }
    QVERIFY(!QFileInfo::exists(path) && !QFileInfo(path).isSymLink());
    QVERIFY(QFile::remove(target));
    // THE END'S CALL
    const qint64 before = QDateTime::currentSecsSinceEpoch();
    QVERIFY(silentend::leave());
    const qint64 after = QDateTime::currentSecsSinceEpoch();
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    file.close();
    QVERIFY(bytes.size() <= silentend::MAX_BYTES);
    const QList<QByteArray> fields = bytes.left(bytes.size() - 1).split('|');
    QCOMPARE(fields.size(), 3);
    QCOMPARE(fields[0], MARKER_VERSION);
    QVERIFY(fields[1].toLongLong() >= before && fields[1].toLongLong() <= after);
    QCOMPARE(fields[2], QByteArray("2"));
    QVERIFY(bytes.endsWith('\n'));
    QCOMPARE(QDir(folder.path()).entryList(QDir::Files), (QStringList { QString::fromLatin1(silentend::FILE_NAME) }));
    // a second call finds the first one's file and leaves it as it is: never two lines, never a cut one
    QVERIFY(!silentend::leave());
    {
        QFile same(path);
        QVERIFY(same.open(QIODevice::ReadOnly));
        QCOMPARE(same.readAll(), bytes);
    }
    // TAKEN BACK (the end began by itself while the marker was being left): gone, and it can be left again
    silentend::takeBack();
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!silentend::take(path, MARKER_VERSION, QDateTime::currentSecsSinceEpoch()).found);
    QVERIFY(silentend::leave());
    // THE NEXT START'S READ
    bool notAMarker = true;
    const silentend::Found found = silentend::take(path, MARKER_VERSION, QDateTime::currentSecsSinceEpoch(), &notAMarker);
    QVERIFY(found.found);
    QCOMPARE(found.count, 2);
    QVERIFY(found.time >= before && found.time <= QDateTime::currentSecsSinceEpoch());
    QVERIFY(!notAMarker);
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!silentend::take(path, MARKER_VERSION, QDateTime::currentSecsSinceEpoch()).found);
}

// M4, by the source: the end's thread leaves the marker before its line and its exit and asks nothing else new; a
// second thread ends the process later with no file call at all; the marker is made ready at the view's start for
// the checkbox only; and its one reader is the decision's. THE FIRST CHECK FAILS ON THE CODE BEFORE THIS COMMIT:
// a forced end in the middle of a run left nothing for the next start.
void VulkanStartDecisionTests::testTheEndsCallers() {
    const QByteArray choice = sourceText(CHOICE);
    if (choice.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    const QByteArray waiting = bodyOf(choice, "void startTheWaitForTheEnd() {");
    QVERIFY(!waiting.isEmpty());
    const int must = waiting.indexOf("lossReports.mustEndAfterTheWait()");
    const int left = waiting.indexOf("const bool markerLeft = graphics::silentend::leave();");
    const int line = waiting.indexOf("fprintf(stderr,");
    const int end = waiting.indexOf("std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);");
    QVERIFY(left > 0);
    QVERIFY(must > 0 && left > must && line > left && end > line);
    QCOMPARE(waiting.count("graphics::silentend::leave()"), 1);
    QCOMPARE(choice.count("silentend::leave("), 1);
    // physics' MUST: the question is asked AGAIN after the marker and before the line and the exit; an end that
    // began in the meantime gets its marker taken back (only one this thread made) and no line and no exit
    const int again = waiting.indexOf("lossReports.mustEndAfterTheWait()", left);
    QVERIFY(again > left && again < line);
    const QByteArray began = waiting.mid(again, line - again);
    const int ifLeft = began.indexOf("if (markerLeft) {");
    const int back = began.indexOf("graphics::silentend::takeBack();");
    const int gone = began.indexOf("return;");
    QVERIFY(ifLeft > 0 && back > ifLeft && gone > back);
    QVERIFY(!began.contains("_Exit") && !began.contains("fprintf"));
    QCOMPARE(choice.count("silentend::takeBack("), 1);
    // the second thread: made after the first, inside the same try; a longer sleep, the same question, the exit,
    // and between them no file, no line, nothing that can wait
    QCOMPARE(waiting.count("lossReports.mustEndAfterTheWait()"), 3);
    const int second = waiting.indexOf("std::thread(", waiting.indexOf("std::thread(") + 1);
    QVERIFY(second > end);
    QVERIFY(second < waiting.indexOf("} catch (const std::system_error&) {"));
    const QByteArray secondBody = waiting.mid(second, waiting.indexOf("}).detach();", second) - second);
    QVERIFY(secondBody.contains("LOSS_END_MUST_BE_UNDER_WAY_MS + LOSS_MARKER_MAY_TAKE_MS"));
    QVERIFY(secondBody.indexOf("lossReports.mustEndAfterTheWait()") > 0);
    QVERIFY(secondBody.indexOf("std::_Exit(graphics::EXIT_CODE_AFTER_LOSS);") > secondBody.indexOf("lossReports.mustEndAfterTheWait()"));
    for (const char* never : { "silentend", "fprintf", "fflush", "fopen", "CreateFile" }) {
        QVERIFY2(!secondBody.contains(never), never);
    }
    QVERIFY(choice.contains("const int LOSS_MARKER_MAY_TAKE_MS = 250;"));
    // made ready once, at the view's start, for a start asked by the checkbox, after the view has started
    const QByteArray view = bodyOf(choice, "bool startVulkanView(QWindow* viewWindow, gpu::ViewWindowHooks& hooks) {");
    const int started = view.indexOf("viewStarted = true;");
    const int ready = view.indexOf("if (ticked && !graphics::silentend::makeReady(");
    QVERIFY(started > 0 && ready > started);
    QCOMPARE(choice.count("silentend::makeReady("), 1);
    // read and removed in one place, handed to the decision and called by nothing else
    QCOMPARE(choice.count("silentend::take("), 1);
    QVERIFY(bodyOf(choice, "graphics::silentend::Found takeSilentEndStep() {").contains("graphics::silentend::take("));
    QCOMPARE(choice.count("takeSilentEndStep"), 2);
    QVERIFY(choice.contains("inputs.takeSilentEnd = &takeSilentEndStep;"));
    // no other file of the app names the marker's functions (a second reader would count it twice; a second
    // writer could leave one for a run that did not end so). Its own header declares them inside the namespace
    // and never writes the qualified name, so it is not in the list.
    const QStringList namers = sourceFilesNaming("silentend::");
    QCOMPARE(namers, (QStringList { "interface/src/graphics/GraphicsBackendChoice.cpp",
                                    "interface/src/graphics/VulkanSilentEnd.cpp",
                                    "interface/src/graphics/VulkanStartDecision.cpp",
                                    "interface/src/graphics/VulkanStartDecision.h" }));
}
