//
//  VulkanStartDecisionTests.cpp
//  tests/vulkan-start-decision/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "VulkanStartDecisionTests.h"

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

Inputs inputsFor(Asked asked) {
    Inputs inputs;
    inputs.asked = asked;
    inputs.launchMakesAView = true;
    inputs.buildCanRunVulkan = true;
    inputs.panelsDrawnInVulkan = true;
    inputs.tickedForThisVersion = &readTick;
    inputs.readMark = &readMark;
    inputs.markWriterStillRuns = &writerRuns;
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
        for (int bits = 0; bits < 64; ++bits) {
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
            QVERIFY(decision.notice == Kind::None || decision.notice == Kind::HungLastTime);

            Path path = Path::OpenGL;
            Who who = Who::Nobody;
            Store store = Store::Nothing;
            Kind notice = Kind::None;
            if (inputs.launchMakesAView) {
                if (asked == Asked::Vulkan && inputs.buildCanRunVulkan) {
                    path = Path::TryVulkan;
                    who = Who::Option;
                } else if (asked == Asked::Nothing && inputs.buildCanRunVulkan && inputs.panelsDrawnInVulkan) {
                    if (standInMarkFound) {
                        if (!standInWriterRuns) {
                            store = Store::UntickAndClearMark;
                            notice = Kind::HungLastTime;
                        }
                    } else if (standInTicked) {
                        path = Path::TryVulkan;
                        who = Who::Tick;
                    }
                }
            }
            QCOMPARE(decision.path, path);
            QCOMPARE(decision.who, who);
            QCOMPARE(decision.store, store);
            QCOMPARE(decision.notice, notice);
            QCOMPARE(decision.mark.found, notice == Kind::HungLastTime);
            QCOMPARE(decision.optionNotKnown, inputs.launchMakesAView && asked == Asked::Unknown);
            QCOMPARE(decision.notPartOfThisBuild, inputs.launchMakesAView && asked == Asked::Vulkan && !inputs.buildCanRunVulkan);
        }
    }
    QCOMPARE(walked, 256);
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
        // a panel state that is not good at the shot: the mark is left, and nothing else follows
        for (const PanelState panel : { PanelState::NotKnown, PanelState::Failed }) {
            StartWatch watch = tickedWatch();
            uint64_t finished = 0;
            risingTicks(watch, finished, 12);
            watch.gate();
            QVERIFY(!watch.shotFired(finished + 100, panel));
            QCOMPARE(watch.state(), StartWatch::State::ShotLeft);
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
