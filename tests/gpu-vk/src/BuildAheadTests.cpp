//
//  BuildAheadTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "BuildAheadTests.h"

#include <cstring>

#include <gpu/Batch.h>
#include <gpu/FrameIOKeys.h>
#include <gpu/Stream.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>

QTEST_GUILESS_MAIN(BuildAheadTests)

using namespace gpu;

namespace {

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/gpu-vk/src/BuildAheadTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    return (there && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
}

}

void BuildAheadTests::testTheCommandIsLastAndNoEarlierNumberMoved() {
    QCOMPARE((int)Batch::COMMAND_buildPipelineAhead, (int)Batch::NUM_COMMANDS - 1);
    QCOMPARE((int)Batch::COMMAND_buildPipelineAhead, (int)Batch::COMMAND_popProfileRange + 1);
    // the first and a few in the middle, as they were before the command was added
    QCOMPARE((int)Batch::COMMAND_draw, 0);
    QCOMPARE((int)Batch::COMMAND_drawIndexedInstances, 6);
    QCOMPARE((int)Batch::COMMAND_setInputFormat, 7);
    QCOMPARE((int)Batch::COMMAND_setPipeline, 17);
    QCOMPARE((int)Batch::COMMAND_setFramebuffer, 25);
    QCOMPARE((int)Batch::COMMAND_blit, 28);
}

void BuildAheadTests::testItsSavedFrameNameIsInTheSamePlace() {
    QCOMPARE(QString(keys::COMMAND_NAMES[Batch::COMMAND_buildPipelineAhead]), QString("buildPipelineAhead"));
    QCOMPARE(QString(keys::COMMAND_NAMES[Batch::COMMAND_popProfileRange]), QString("popProfileRange"));
    QCOMPARE(QString(keys::COMMAND_NAMES[Batch::COMMAND_setPipeline]), QString("setPipeline"));
    QCOMPARE(QString(keys::COMMAND_NAMES[Batch::COMMAND_draw]), QString("draw"));
}

void BuildAheadTests::testABatchRecordsThePipelineTheFormatThePrimitiveAndTheStrides() {
    Batch batch("build ahead test");
    const auto format = std::make_shared<Stream::Format>();
    uint16 strides[Batch::BUILD_AHEAD_CHANNELS];
    for (uint32 i = 0; i < Batch::BUILD_AHEAD_CHANNELS; ++i) {
        strides[i] = (uint16)(100 + i);
    }
    batch.buildPipelineAhead(PipelinePointer(), format, TRIANGLE_STRIP, strides, 0x1122334455667788ULL);
    QCOMPARE(batch.getCommands().size(), size_t(1));
    QCOMPARE((int)batch.getCommands()[0], (int)Batch::COMMAND_buildPipelineAhead);
    QCOMPARE(batch.getCommandOffsets()[0], size_t(0));
    QCOMPARE(batch.getParams().size(), size_t(4));
    // in the order the backend reads them: the pipeline's place, the format's place, the primitive, the strides
    QVERIFY(batch._pipelines.get(batch.getParams()[0]._uint) == PipelinePointer());
    QVERIFY(batch._streamFormats.get(batch.getParams()[1]._uint) == format);
    QCOMPARE((int)batch.getParams()[2]._uint, (int)TRIANGLE_STRIP);
    uint16 read[Batch::BUILD_AHEAD_CHANNELS];
    memcpy(read, batch.readData(batch.getParams()[3]._uint), sizeof(read));
    for (uint32 i = 0; i < Batch::BUILD_AHEAD_CHANNELS; ++i) {
        QCOMPARE((int)read[i], (int)(100 + i));
    }
    // the caller's array is copied: changing it afterwards changes nothing in the batch
    strides[0] = 9;
    memcpy(read, batch.readData(batch.getParams()[3]._uint), sizeof(read));
    QCOMPARE((int)read[0], 100);
    // the ticket lies after the strides, whole (64 bits)
    Batch::BuildAheadData data;
    memcpy(&data, batch.readData(batch.getParams()[3]._uint), sizeof(data));
    QCOMPARE(data.ticket, uint64_t(0x1122334455667788ULL));
    QCOMPARE((int)data.strides[15], 115);
}

void BuildAheadTests::testNoStridesGivenIsAllZero() {
    Batch batch("build ahead test");
    batch.buildPipelineAhead(PipelinePointer(), Stream::FormatPointer(), TRIANGLES, nullptr);
    QCOMPARE(batch.getParams().size(), size_t(4));
    uint16 read[Batch::BUILD_AHEAD_CHANNELS];
    memcpy(read, batch.readData(batch.getParams()[3]._uint), sizeof(read));
    for (uint32 i = 0; i < Batch::BUILD_AHEAD_CHANNELS; ++i) {
        QCOMPARE((int)read[i], 0);
    }
    Batch::BuildAheadData data;
    memcpy(&data, batch.readData(batch.getParams()[3]._uint), sizeof(data));
    QCOMPARE(data.ticket, uint64_t(0));   // no ticket given: nobody is answered
    QVERIFY(batch._streamFormats.get(batch.getParams()[1]._uint) == Stream::FormatPointer());
}

void BuildAheadTests::testItChangesNoOtherCommandOfTheBatch() {
    // the same commands with and without an ask between them: the others' numbers and parameters are equal
    const auto format = std::make_shared<Stream::Format>();
    Batch plain("plain"), asked("asked");
    plain.setInputFormat(format);
    plain.setPipeline(PipelinePointer());
    asked.setInputFormat(format);
    asked.buildPipelineAhead(PipelinePointer(), Stream::FormatPointer(), LINES, nullptr);
    asked.setPipeline(PipelinePointer());
    QCOMPARE(plain.getCommands().size(), size_t(2));
    QCOMPARE(asked.getCommands().size(), size_t(3));
    QCOMPARE((int)asked.getCommands()[0], (int)plain.getCommands()[0]);
    QCOMPARE((int)asked.getCommands()[2], (int)plain.getCommands()[1]);
    QCOMPARE((int)asked.getCommands()[1], (int)Batch::COMMAND_buildPipelineAhead);
    // the pipeline SET after the ask is the one the batch's own setPipeline named (the null one here), whatever the
    // ask carried
    QVERIFY(asked._pipelines.get(asked.getParams()[asked.getCommandOffsets()[2]]._uint) == PipelinePointer());
    QVERIFY(asked._streamFormats.get(asked.getParams()[asked.getCommandOffsets()[0]]._uint) == format);
}

void BuildAheadTests::testSavedFramesNeverHoldItAndAnUnknownNameIsRefused() {
    const QByteArray writer = sourceText("libraries/gpu/src/gpu/FrameWriter.cpp");
    const QByteArray reader = sourceText("libraries/gpu/src/gpu/FrameReader.cpp");
    if (writer.isEmpty() || reader.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // the writer's loop over a batch's commands leaves the command out, before writeCommand
    const int skip = writer.indexOf("if (batch._commands[i] == Batch::COMMAND_buildPipelineAhead) {");
    const int write = writer.indexOf("node.push_back(writeCommand(i, batch));");
    QVERIFY(skip > 0);
    QVERIFY(write > skip);
    QVERIFY(writer.mid(skip, write - skip).contains("continue;"));
    QCOMPARE(writer.count("writeCommand(i, batch)"), 1);
    // the reader looks a name up with find() and throws on one it does not know; no operator[] on the map is left
    QVERIFY(reader.contains("names.find(commandName)"));
    QVERIFY(reader.contains("found == names.end() || found->second == Batch::COMMAND_buildPipelineAhead"));
    QVERIFY(!reader.contains("getCommandNameMap()["));
}

void BuildAheadTests::testOpenGLDoesNothingAndVulkanHasItsHandler() {
    const QByteArray glHeader = sourceText("libraries/gpu-gl-common/src/gpu/gl/GLBackend.h");
    const QByteArray glTable = sourceText("libraries/gpu-gl-common/src/gpu/gl/GLBackend.cpp");
    const QByteArray vkTable = sourceText("libraries/gpu-vk/src/gpu/vk/VKBackend.cpp");
    if (glHeader.isEmpty() || glTable.isEmpty() || vkTable.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    QVERIFY(glHeader.contains("virtual void do_buildPipelineAhead(const Batch& batch, size_t paramOffset) final {}"));
    // the last entry of each backend's table, after the profile range's (the tables are in the enum's order)
    const int glPop = glTable.indexOf("(&::gpu::gl::GLBackend::do_popProfileRange),");
    const int glAhead = glTable.indexOf("(&::gpu::gl::GLBackend::do_buildPipelineAhead),");
    QVERIFY(glPop > 0 && glAhead > glPop);
    QVERIFY(glTable.mid(glAhead).indexOf("};") < 80);
    const int vkAhead = vkTable.indexOf("&VKBackend::do_buildPipelineAhead,");
    QVERIFY(vkAhead > vkTable.indexOf("// popProfileRange"));
    QVERIFY(vkTable.mid(vkAhead).indexOf("};") < 60);
}

void BuildAheadTests::testTheVulkanKeyIsBuiltInOnePlace() {
    const QByteArray draw = sourceText("libraries/gpu-vk/src/gpu/vk/VKBackendDraw.cpp");
    if (draw.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // one key object is declared and filled, inside keyFor; the draw and the ask each call keyFor once
    QCOMPARE(draw.count("PipelineKey key;"), 1);
    QCOMPARE(draw.count("key.stateId = "), 1);
    QCOMPARE(draw.count("key.strides[channel] = "), 1);
    QCOMPARE(draw.count("= keyFor("), 2);
    const int keyFor = draw.indexOf("PipelineKey VKBackend::keyFor(");
    QVERIFY(keyFor > 0 && draw.indexOf("PipelineKey key;") > keyFor);
    // the ask makes through the cache's build-ahead door, the draw through its own; neither through the other's
    QCOMPARE(draw.count("_pipelines->forBuildAhead(key, result)"), 1);
    QCOMPARE(draw.count("_pipelines->forDraw(key)"), 1);
}

void BuildAheadTests::testTheHandlerAnswersTheListOnceAndTheBudgetIsAskedInOnePlace() {
    const QByteArray draw = sourceText("libraries/gpu-vk/src/gpu/vk/VKBackendDraw.cpp");
    const QByteArray cache = sourceText("libraries/gpu-vk/src/gpu/vk/VKPipeline.cpp");
    const QByteArray backend = sourceText("libraries/gpu-vk/src/gpu/vk/VKBackend.cpp");
    if (draw.isEmpty() || cache.isEmpty() || backend.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // the list's answer is called in ONE place of the backend, with the command's own ticket, and only for a
    // ticket that is not 0; the handler reaches it on each of its two ways out that handled the command
    QCOMPARE(draw.count("->answer("), 1);
    QCOMPARE(draw.count("list->answer(data.ticket, result);"), 1);
    QCOMPARE(draw.count("if (data.ticket != 0) {"), 1);
    QCOMPARE(draw.count("answer(buildahead::Result::Refused);"), 1);
    // and on its early way out (no frame being recorded): the pair waits again instead of meeting the backstop
    QCOMPARE(draw.count("answer(buildahead::Result::HeldNoFrame);"), 1);
    const int handler = draw.indexOf("bool VKBackend::do_buildPipelineAhead(const Batch& batch, size_t paramOffset) {");
    const int handlerEnd = draw.indexOf("bool VKBackend::issueDraw(", handler);
    QVERIFY(handler > 0 && handlerEnd > handler);
    const QByteArray body = draw.mid(handler, handlerEnd - handler);
    QCOMPARE(body.count("return false;") + body.count("return true;"), 3);
    QCOMPARE(body.count("answer(buildahead::Result::") + body.count("    answer(result);"), 3);   // one before each
    QCOMPARE(draw.count("    answer(result);"), 1);   // the handler's last line before its return
    QCOMPARE(cache.count("->answer(") + backend.count("->answer("), 0);
    // the answer comes after the cache's work: the list's lock is never held across a build
    QVERIFY(draw.indexOf("_pipelines->forBuildAhead(key, result)") < draw.lastIndexOf("answer(result);"));
    // the budget is asked where a pipeline would be built and nowhere else in the backend
    QCOMPARE(cache.count("->mayBuild()"), 1);
    QCOMPARE(draw.count("mayBuild") + backend.count("mayBuild"), 0);
    const int door = cache.indexOf("VKPipelineCache::forBuildAhead(const PipelineKey& key, buildahead::Result& result) {");
    const int found = cache.indexOf("_pipelines.find(key)", door);
    const int asked = cache.indexOf("->mayBuild()");
    QVERIFY(door > 0 && found > door && asked > found);   // found kept first: that costs no budget
    QCOMPARE(cache.count("list->built(ms);"), 1);
    QCOMPARE(cache.count("list->frameBegan("), 1);
}

void BuildAheadTests::testTheListsTablesGetTheirRoomOutsideAnAnswer() {
    // the room is given where a List is made and again where a visit's tables are swapped out, never in answer()
    // or refuse(): read from the source, since a vector's growth cannot be seen from outside
    const QByteArray text = sourceText("libraries/gpu/src/gpu/BuildAhead.cpp");
    if (text.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    QCOMPARE(text.count("_done.reserve(DONE_ROOM);"), 1);       // the constructor's
    QCOMPARE(text.count("_handed.reserve(HANDED_ROOM);"), 1);
    QCOMPARE(text.count("done.reserve(DONE_ROOM);"), 2);        // and letGo's, for the tables swapped in
    QCOMPARE(text.count("handed.reserve(HANDED_ROOM);"), 2);
    const int letGo = text.indexOf("void List::letGo(bool closing) {");
    const int lock = text.indexOf("std::lock_guard<std::mutex> lock(_mutex);", letGo);
    const int room = text.indexOf("done.reserve(DONE_ROOM);", letGo);
    QVERIFY(letGo > 0 && room > letGo && room < lock);         // outside the lock
    const int answer = text.indexOf("void List::answer(uint64_t ticket, Result result) {");
    const int refuse = text.indexOf("void List::refuse(uint64_t ticket) {");
    QVERIFY(answer > 0 && refuse > answer && letGo > refuse);
    QVERIFY(!text.mid(answer, letGo - answer).contains("reserve("));
    // refuse() never touches the "which drain frame ran" mark, and cannot name a result
    QVERIFY(!text.mid(refuse, letGo - refuse).contains("_lastDrainFrameRan ="));
    QVERIFY(!text.mid(refuse, letGo - refuse).contains("Result::"));
}

void BuildAheadTests::testTheBudgetsFrameBeginsOnlyWithSomethingOpen() {
    const QByteArray cache = sourceText("libraries/gpu-vk/src/gpu/vk/VKPipeline.cpp");
    if (cache.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    const int test = cache.indexOf("if (buildahead::List* const list = buildahead::list(); list && list->anythingOpen()) {");
    const int call = cache.indexOf("list->frameBegan(");
    QVERIFY(test > 0 && call > test && call - test < 200);
    QCOMPARE(cache.count("steady_clock::now()"), cache.mid(0, test).count("steady_clock::now()") + cache.mid(call).count("steady_clock::now()"));
}

void BuildAheadTests::testTheDrainJobSitsBetweenTheFramebufferAndItsFirstClearOnlyWhereTheBackendBuildsAhead() {
    const QByteArray forward = sourceText("libraries/render-utils/src/RenderForwardTask.cpp");
    const QByteArray deferred = sourceText("libraries/render-utils/src/RenderDeferredTask.cpp");
    if (forward.isEmpty() || deferred.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    const int made = forward.indexOf("task.addJob<PreparePrimaryFramebufferMSAA>(\"PreparePrimaryBufferForward\")");
    const int lighting = forward.indexOf("task.addJob<SetFrameLighting>(");
    const int test = forward.indexOf("if (gpu::backendChoice().buildsPipelinesAhead) {");
    const int job = forward.indexOf("task.addJob<BuildPipelinesAhead>(\"BuildPipelinesAhead\", scaledPrimaryFramebuffer, shapePlumber, buildAheadShadowPlumber);");
    const int closed = forward.indexOf("\n    }\n", test);
    const int clear = forward.indexOf("task.addJob<PrepareForward>(");
    const int stencil = forward.indexOf("task.addJob<PrepareStencil>(");
    const int firstDraw = forward.indexOf("task.addJob<DrawForward>(");
    QVERIFY(made > 0 && lighting > made && test > lighting && job > test && closed > job && clear > closed);
    QVERIFY(stencil > clear && firstDraw > stencil);
    QCOMPARE(forward.count("addJob<BuildPipelinesAhead>"), 1);
    // no job is added between the drain and the job that sets and clears the frame's framebuffer
    QCOMPARE(forward.mid(job + 10, clear - job - 10).count("addJob<"), 0);
    // the deferred task carries none: while the main view runs the deferred branch nothing drains, and the
    // display's end line says so ("the main view's drain job ran NO")
    QCOMPARE(deferred.count("BuildPipelinesAhead"), 0);
}

void BuildAheadTests::testTheDrainJobLooksBeforeItLocksAndNeverSetsAPipeline() {
    const QByteArray common = sourceText("libraries/render-utils/src/RenderCommonTask.cpp");
    const QByteArray header = sourceText("libraries/render-utils/src/RenderCommonTask.h");
    if (common.isEmpty() || header.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    const int run = common.indexOf("void BuildPipelinesAhead::run(");
    const int end = common.indexOf("DrawLayered3D::DrawLayered3D(bool opaque)", run);
    QVERIFY(run > 0 && end > run);
    const QByteArray body = common.mid(run, end - run);
    const int list = body.indexOf("gpu::buildahead::list()");
    const int mark = body.indexOf("!list->isDrainOwner(static_cast<const QObject*>(renderContext->jobConfig.get()))");
    const int step = body.indexOf("gpu::buildahead::drainStep(*list, max)");
    const int clock = body.indexOf("steady_clock::now()");
    const int take = body.indexOf("list->take(max, ++_drainFrame, nowNs, _handed);");
    const int batch = body.indexOf("gpu::doInBatch(");
    QVERIFY(list > 0 && mark > list && step > mark && clock > step && take > clock && batch > take);
    QCOMPARE(body.count("steady_clock::now()"), 1);
    QCOMPARE(body.count("->take("), 1);
    QCOMPARE(body.count("gpu::doInBatch("), 1);
    // a ride in view: counted and nothing taken. Who drains is the list's set-once owner: never the render mode, and
    // never a property of the job's config (a script can write those through Render.getConfig)
    QVERIFY(body.indexOf("list->noteHeldForARide();") > step && body.indexOf("list->noteHeldForARide();") < clock);
    QVERIFY(!body.contains("_renderMode"));
    QVERIFY(!header.contains("drains MEMBER"));
    QVERIFY(!header.contains("BuildPipelinesAheadConfig"));
    QVERIFY(header.contains("using JobModel = render::Job::ModelI<BuildPipelinesAhead, Inputs>;"));
    QCOMPARE(body.count("isDrainOwner("), 1);
    // a shape key becomes a Pipeline by a lookup: pickPipeline would set it in the batch and bind its resources
    QCOMPARE(body.count("->findPipeline("), 1);
    QVERIFY(!body.contains("pickPipeline"));
    QVERIFY(!body.contains("setPipeline"));
    QCOMPARE(body.count("batch.buildPipelineAhead("), 1);
    QCOMPARE(body.count("batch.setFramebuffer("), 1);
}

void BuildAheadTests::testAnswerAndRefuseHaveOneCallerEach() {
    const char* const others[] = {
        "libraries/gpu-vk/src/gpu/vk/VKPipeline.cpp", "libraries/gpu-vk/src/gpu/vk/VKBackend.cpp",
        "libraries/display-plugins-vk/src/display-plugins-vk/VulkanDisplayPlugin.cpp",
        "libraries/render-utils/src/RenderForwardTask.cpp", "libraries/render-utils/src/RenderDeferredTask.cpp",
        "libraries/render-utils/src/RenderShadowTask.cpp", "libraries/render-utils/src/RenderLocalShadowTask.cpp",
        "libraries/gpu/src/gpu/Batch.cpp", "libraries/gpu/src/gpu/Context.cpp" };
    const QByteArray draw = sourceText("libraries/gpu-vk/src/gpu/vk/VKBackendDraw.cpp");
    const QByteArray common = sourceText("libraries/render-utils/src/RenderCommonTask.cpp");
    if (draw.isEmpty() || common.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // answer(): the backend's handler alone. refuse(): the drain job alone.
    QCOMPARE(draw.count("->answer("), 1);
    QCOMPARE(draw.count("->refuse(") + draw.count(".refuse("), 0);   // (the file has a local function of that name)
    QCOMPARE(common.count("->refuse("), 1);
    QCOMPARE(common.count("list->refuse(one.ticket);"), 1);
    QCOMPARE(common.count("answer("), 0);
    for (const char* path : others) {
        const QByteArray text = sourceText(path);
        QVERIFY2(!text.isEmpty(), path);
        QVERIFY2(text.count("->answer(") + text.count("->refuse(") + text.count(".answer(") + text.count(".refuse(") == 0, path);
    }
}

void BuildAheadTests::testTheDrainsShadowFormatsAndStateAreTheShadowTasks() {
    const QByteArray common = sourceText("libraries/render-utils/src/RenderCommonTask.cpp");
    const QByteArray forward = sourceText("libraries/render-utils/src/RenderForwardTask.cpp");
    const QByteArray sun = sourceText("libraries/render-utils/src/LightStage.cpp");
    const QByteArray sunTask = sourceText("libraries/render-utils/src/RenderShadowTask.cpp");
    const QByteArray lights = sourceText("libraries/render-utils/src/RenderLocalShadowTask.cpp");
    if (common.isEmpty() || forward.isEmpty() || sun.isEmpty() || sunTask.isEmpty() || lights.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // the depth element: the same words in the drain, the sun's cascades and the lights' atlases
    const char* const element = "auto depthFormat = gpu::Element(gpu::SCALAR, gpu::FLOAT, gpu::DEPTH);";
    QCOMPARE(common.count(element), 1);
    QVERIFY(sun.count(element) >= 1);
    QVERIFY(lights.count(element) >= 1);
    QVERIFY(common.contains("_shadowFramebuffer->setDepthBuffer(depth, depthFormat);"));
    QVERIFY(sun.contains("cascade.framebuffer->setDepthBuffer(map, depthFormat, cascadeIndex);"));
    // the state: the same two values as the sun shadow task's plumber (the lights' task uses the same)
    QVERIFY(sunTask.contains("state->setCullMode(gpu::State::CULL_BACK);"));
    QVERIFY(sunTask.contains("state->setDepthTest(true, true, gpu::GREATER_EQUAL);"));
    QVERIFY(lights.contains("setCullMode(gpu::State::CULL_BACK);"));
    QVERIFY(lights.contains("setDepthTest(true, true, gpu::GREATER_EQUAL);"));
    const int test = forward.indexOf("if (gpu::backendChoice().buildsPipelinesAhead) {");
    const QByteArray block = forward.mid(test, forward.indexOf("\n    }\n", test) - test);
    QVERIFY(block.contains("shadowState->setCullMode(gpu::State::CULL_BACK);"));
    QVERIFY(block.contains("shadowState->setDepthTest(true, true, gpu::GREATER_EQUAL);"));
    QVERIFY(block.contains("initZPassPipelines(*buildAheadShadowPlumber, shadowState,"));
}

void BuildAheadTests::testALostDeviceStopsTheList() {
    const QByteArray display = sourceText("libraries/display-plugins-vk/src/display-plugins-vk/VulkanDisplayPlugin.cpp");
    const QByteArray list = sourceText("libraries/gpu/src/gpu/BuildAhead.cpp");
    if (display.isEmpty() || list.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // the one place a loss is noted stops the list, right after the note and before the line and the listener
    const int lost = display.indexOf("void pictureLost(gpu::ViewLoss::Kind kind, const char* place, const char* cause, int result) {");
    const int noted = display.indexOf("if (!gpu::vk::noteDeviceLost()) {", lost);
    const int stop = display.indexOf("buildAhead->stopHanding();", noted);
    const int line = display.indexOf("qCCritical(displayPlugins)", noted);
    QVERIFY(lost > 0 && noted > lost && stop > noted && line > stop);
    QCOMPARE(display.count("stopHanding()"), 1);
    QCOMPARE(display.count("noteDeviceLost()"), 1);
    // and stopping takes no lock and lets go of nothing
    const int body = list.indexOf("void List::stopHanding() {");
    const QByteArray stopBody = list.mid(body, list.indexOf("\n}\n", body) - body);
    QVERIFY(body > 0 && !stopBody.contains("_mutex") && !stopBody.contains("swap") && !stopBody.contains("clear"));
}

void BuildAheadTests::testTheApplicationNamesTheDrainStartsTheTimerAndEndsBothInOrder() {
    const QByteArray choice = sourceText("interface/src/graphics/GraphicsBackendChoice.cpp");
    const QByteArray startup = sourceText("interface/src/ApplicationStartup.cpp");
    const QByteArray shutdown = sourceText("interface/src/ApplicationShutdown.cpp");
    if (choice.isEmpty() || startup.isEmpty() || shutdown.isEmpty()) {
        QSKIP("the source tree this test was built from is not above the test's folder");
    }
    // the switch and the list: set where the Vulkan view has really started, nowhere else
    const int started = choice.indexOf("bool startVulkanView(QWindow* viewWindow, gpu::ViewWindowHooks& hooks) {");
    const int startedEnd = choice.indexOf("\n}\n", started);
    const int flag = choice.indexOf("choice.buildsPipelinesAhead = true;");
    const int made = choice.indexOf("gpu::buildahead::start();");
    QVERIFY(started > 0 && flag > started && made > flag && made < startedEnd);
    QVERIFY(choice.indexOf("viewStarted = true;", started) < flag);
    QCOMPARE(choice.count("buildsPipelinesAhead = true"), 1);
    QCOMPARE(choice.count("gpu::buildahead::start()"), 1);
    QCOMPARE(startup.count("buildahead::start()") + shutdown.count("buildahead::start()"), 0);
    // the drain is named by the job's full path to the list (set once there), not by a property
    const int start = choice.indexOf("void graphics::startBuildAhead(bool (*rideInView)()) {");
    const int presented = choice.indexOf("void graphics::buildAheadWorldPresented(bool presented) {");
    const int end = choice.indexOf("void graphics::endBuildAhead() {");
    const int endEnd = choice.indexOf("\n}\n", end);
    QVERIFY(start > 0 && presented > start && end > presented && endEnd > end);
    const QByteArray startBody = choice.mid(start, presented - start);
    QCOMPARE(choice.count("\"RenderMainView.DeferredForwardSwitch.RenderForwardTask.BuildPipelinesAhead\""), 1);
    QCOMPARE(startBody.count("getConfig(QString::fromLatin1(DRAIN_JOB))"), 1);
    QCOMPARE(startBody.count("list->setDrainOwner(job)"), 1);
    QVERIFY(!startBody.contains("setProperty"));
    QCOMPARE(choice.count("setDrainOwner("), 1);
    // one line either way at the start: marked or NOT FOUND. Whether the main view draws forward is NOT said
    // there (the switch still holds its built value then: the first seated start's wrong 'draws deferred' line);
    // it is said once an arrival, from one read of the switch's branch, in fixed words and the branch number only
    QVERIFY(startBody.contains("was NOT FOUND"));
    QVERIFY(startBody.contains("the main view's job marked\""));
    QVERIFY(!startBody.contains("property(\"branch\")"));
    QVERIFY(!startBody.contains("draws forward\"") && !startBody.contains("deferred now"));
    const QByteArray presentedBody = choice.mid(presented, end - presented);
    QCOMPARE(presentedBody.count("list->setPresented(presented);"), 1);
    QCOMPARE(presentedBody.count("property(\"branch\")"), 1);
    QCOMPARE(choice.count("property(\"branch\")"), 1);
    QVERIFY(presentedBody.indexOf("if (!presented) {") > presentedBody.indexOf("list->setPresented(presented);"));
    QVERIFY(presentedBody.indexOf("property(\"branch\")") > presentedBody.indexOf("if (!presented) {"));
    QVERIFY(presentedBody.contains("at this arrival the main view draws forward\""));
    QVERIFY(presentedBody.contains("at this arrival the main view does not draw forward (branch \""));
    // the timer: four times a second, and its callback is the call and one store
    QVERIFY(startBody.contains("rideInViewTimer->setInterval(250);"));
    const int callback = startBody.indexOf("[list, rideInView] {");
    const int callbackEnd = startBody.indexOf("});", callback);
    QVERIFY(callback > 0 && callbackEnd > callback);
    QCOMPARE(startBody.mid(callback, callbackEnd - callback).simplified(), QByteArray("[list, rideInView] { list->setRideInView(rideInView());"));
    QCOMPARE(choice.count("setRideInView("), 1);
    // the end: the timer stopped and deleted, THEN the list closed
    const QByteArray endBody = choice.mid(end, endEnd - end);
    const int stop = endBody.indexOf("rideInViewTimer->stop();");
    const int gone = endBody.indexOf("delete rideInViewTimer;");
    const int closed = endBody.indexOf("gpu::buildahead::end();");
    QVERIFY(stop > 0 && gone > stop && closed > gone);
    QCOMPARE(choice.count("gpu::buildahead::end()"), 1);
    // its callers. The shutdown: before the entities go, and so before the display's plugin and the graphics engine
    const int quit = shutdown.indexOf("void Application::cleanupBeforeQuit() {");
    const int ended = shutdown.indexOf("graphics::endBuildAhead();", quit);
    const int entities = shutdown.indexOf("getEntities()->shutdown();", quit);
    const int plugin = shutdown.indexOf("_display.releasePlugin();", quit);
    const int engine = shutdown.indexOf("_graphicsEngine.shutdown();", quit);
    QVERIFY(quit > 0 && ended > quit && entities > ended && plugin > entities && engine > plugin);
    QCOMPARE(shutdown.count("graphics::endBuildAhead();"), 1);
    // and wherever the start-up record is emptied: the plug-in backstop itself, and a failed start through the
    // function its one caller calls on the next line
    QCOMPARE(choice.count("choice = gpu::BackendChoice();"), 1);
    const int emptied = choice.indexOf("choice = gpu::BackendChoice();");
    QVERIFY(choice.indexOf("graphics::endBuildAhead();", emptied) - emptied < 60);
    QCOMPARE(startup.count("choice = gpu::BackendChoice();"), 1);
    const int failed = startup.indexOf("choice = gpu::BackendChoice();");
    QVERIFY(startup.indexOf("graphics::backendCouldNotStart();", failed) - failed < 60);
    const int could = choice.indexOf("void graphics::backendCouldNotStart() {");
    QVERIFY(choice.indexOf("graphics::endBuildAhead();", could) - could < 60);
    // the application's start line, after the render engine is built; the arrival gate, false as well as true
    const int built = startup.indexOf("_graphicsEngine.initializeRender();");
    const int named = startup.indexOf("graphics::startBuildAhead([]() -> bool { return qApp->isRideInView(); });");
    QVERIFY(built > 0 && named > built);
    QCOMPARE(startup.count("graphics::startBuildAhead("), 1);
    const int gate = startup.indexOf("noteWorldPresented(physicsEnabled);");
    const int told = startup.indexOf("graphics::buildAheadWorldPresented(physicsEnabled);");
    QVERIFY(gate > 0 && told > gate && told - gate < 250);
    QCOMPARE(choice.count("list->setPresented(presented);"), 1);
}


// Entry 57 commit 5, part a (the model parts ask). Read from the source: the ask sits at the end of the one function
// that sets a part's shape key (so all seven callers are covered and none changed), behind a test of the part's own
// members; the slow path reads the list's room before anything else and gives the list only keys the part computed.
void BuildAheadTests::testAModelPartAsksOnceAKeyFromTheOnePlaceItsKeyIsSet() {
    const QByteArray header = sourceText("libraries/render-utils/src/MeshPartPayload.h");
    const QByteArray payload = sourceText("libraries/render-utils/src/MeshPartPayload.cpp");
    const QByteArray model = sourceText("libraries/render-utils/src/Model.cpp");
    const QByteArray cauterized = sourceText("libraries/render-utils/src/CauterizedModel.cpp");
    // the test: the part's own members only, and the call only when the key differs
    const int test = header.indexOf("void askAheadIfKeyChanged() {");
    const int testEnd = header.indexOf("\n    }\n", test);
    QVERIFY(test > 0 && testEnd > test);
    const QByteArray testBody = header.mid(test, testEnd - test);
    QVERIFY(testBody.contains("if (_asksAhead && _shapeKey.isValid() && (uint32_t)_shapeKey._flags.to_ulong() != _lastAskedKeyBits) {"));
    QCOMPARE(testBody.count("askAhead();"), 1);
    QVERIFY(!testBody.contains("gpu::") && !testBody.contains("lock") && !testBody.contains("atomic"));
    QVERIFY(header.contains("Q_NEVER_INLINE void askAhead();"));
    QVERIFY(header.contains("bool _asksAhead { false };"));
    // one caller of the test: the end of setShapeKey; the models' files do not name it
    QCOMPARE(payload.count("askAheadIfKeyChanged();"), 1);
    QCOMPARE(model.count("askAhead") + cauterized.count("askAhead"), 0);
    const int set = payload.indexOf("void ModelMeshPartPayload::setShapeKey(");
    const int setEnd = payload.indexOf("\n}\n", set);
    const int called = payload.indexOf("askAheadIfKeyChanged();");
    QVERIFY(set > 0 && called > set && called < setEnd);
    QVERIFY(setEnd - called < 40);   // the last statement
    // an invalidated key returns before it
    const int invalid = payload.indexOf("_shapeKey = ShapeKey::Builder::invalid();", set);
    QVERIFY(invalid > set && invalid < called && payload.indexOf("return;", invalid) < called);
    // the flag is fixed when the part is made, from the start-up record
    QCOMPARE(payload.count("_asksAhead = gpu::backendChoice().buildsPipelinesAhead;"), 1);
    QCOMPARE(payload.count("_asksAhead ="), 1);
    // the slow path: last-asked first (once a key whatever the list answers), then the room before any pair is made
    const int slow = payload.indexOf("void ModelMeshPartPayload::askAhead() {");
    const int slowEnd = payload.indexOf("\n}\n", slow);
    QVERIFY(slow > 0 && slowEnd > slow);
    const QByteArray slowBody = payload.mid(slow, slowEnd - slow);
    const int last = slowBody.indexOf("_lastAskedKeyBits = (uint32_t)_shapeKey._flags.to_ulong();");
    const int room = slowBody.indexOf("if (!list || !list->hasRoom() || !_drawMesh) {");
    const int firstAsk = slowBody.indexOf("list->ask(pair);");
    QVERIFY(last > 0 && room > last && firstAsk > room);
    // the guard: a part stops asking after MAX_ASKS asks (a key flipped every frame), before the list is touched
    const int full = slowBody.indexOf("if (_asksMade >= MAX_ASKS) {");
    const int counted = slowBody.indexOf("++_asksMade;");
    const int listRead = slowBody.indexOf("gpu::buildahead::list()");
    QVERIFY(full > last && slowBody.indexOf("return;", full) < counted && counted < listRead && listRead < room);
    QCOMPARE(payload.count("_asksMade"), 3);   // the two above and the constructor's "_asksMade = 0;"
    QCOMPARE(payload.count("_asksMade = 0;"), 1);
    QVERIFY(header.contains("uint8_t _asksMade : 7;") && header.contains("static const uint8_t MAX_ASKS { 8 };"));
    QCOMPARE(slowBody.count("list->ask(pair);"), 4);   // forward, its fade twin, shadow, its fade twin
    // OWN CONTENT (commit 10): the part's word is written once, in the constructor, from its own model; the mark on
    // its pairs and the one translucent twin (a fifth ask, counted when added) come from that word alone
    QVERIFY(header.contains("uint8_t _ownContent : 1;"));
    QCOMPARE(payload.count("_ownContent ="), 1);
    QCOMPARE(payload.count("_ownContent = model->isOwnContent() ? 1 : 0;"), 1);
    QVERIFY(payload.indexOf("_ownContent = model->isOwnContent()") < payload.indexOf("void ModelMeshPartPayload::setShapeKey("));
    QCOMPARE(slowBody.count("pair.keptOverVisits = _ownContent != 0;"), 1);
    QCOMPARE(slowBody.count("keptOverVisits"), 1);
    const int twin = slowBody.indexOf("if (_ownContent && !key.isTranslucent() && !key.isWireframe() && !_shapeKey.hasOwnPipeline()) {");
    QVERIFY(twin > firstAsk);
    QCOMPARE(slowBody.count("if (list->ask(pair) == gpu::buildahead::List::Asked::Added) {"), 1);
    QCOMPARE(slowBody.count("list->noteTwinAsked();"), 1);
    QVERIFY(slowBody.indexOf("list->noteTwinAsked();") > twin);
    // the model's word: set only, one caller in the tree's own-avatar model, never read but by the part
    const QByteArray modelHeader = sourceText("libraries/render-utils/src/Model.h");
    QCOMPARE(modelHeader.count("void setOwnContent() { _ownContent = true; }"), 1);
    QCOMPARE(modelHeader.count("_ownContent ="), 1);
    QVERIFY(modelHeader.indexOf("void setOwnContent()") < modelHeader.indexOf("public slots:"));
    QCOMPARE(model.count("OwnContent") + cauterized.count("OwnContent"), 0);
    QCOMPARE(sourceText("interface/src/avatar/MySkeletonModel.cpp").count("setOwnContent();"), 1);
    // A SHADER OF ITS OWN THAT THIS BACKEND DRAWS (commit 5 of the built shader texts, eea74e7401; this row was
    // written 11-24 after FINAL's readiness check read 6 asks against the 5 below): ONE more ask statement, in the
    // same function, so it is still once a key from the one place the key is set (askAhead's one caller above, its
    // last-asked line first, MAX_ASKS and the list's room before it). It gives the list the material's OWN
    // pipeline objects, never a key number: a copy of the part's pair with byShapeKey off and no key bits, the
    // pipeline from the part's own top material by Procedural::pipelineAhead with its one-argument form (null for
    // any text the app was not built with), for exactly two fixed keys (opaque, translucent), a null never asked.
    // It sits between the translucent twin and the shadow pairs and does not change `pair`. So one call asks at
    // most 6 pairs (forward, its fade twin, the two own pipelines, shadow, its fade twin: a part with a shader of
    // its own asks no translucent twin), and a part at most MAX_ASKS x 6 in its life; the list's own ceiling
    // (MAX_PAIRS_A_VISIT, read in ask() itself) is not this function's to keep.
    const int ownBlock = slowBody.indexOf("if (_shapeKey.hasOwnPipeline() && !_drawMaterials.empty() && _drawMaterials.top().material");
    const int shadowBlock = slowBody.indexOf("if (_itemKey.isShadowCaster()) {");
    QVERIFY(ownBlock > twin && shadowBlock > ownBlock);
    const QByteArray ownBody = slowBody.mid(ownBlock, shadowBlock - ownBlock);
    QCOMPARE(slowBody.count("list->ask(own);"), 1);
    QCOMPARE(ownBody.count("list->ask("), 1);
    QCOMPARE(ownBody.count("gpu::buildahead::Pair own = pair;"), 1);
    QCOMPARE(slowBody.count("own.byShapeKey = false;"), 1);
    QCOMPARE(ownBody.count("own.byShapeKey = false;"), 1);
    QCOMPARE(ownBody.count("own.shapeKeyBits = 0;"), 1);
    QVERIFY(!ownBody.contains("pair.") && !ownBody.contains("pair ="));   // the part's pair is read once (the copy), never written
    QCOMPARE(ownBody.count("for (const bool translucent : { false, true }) {"), 1);
    QCOMPARE(ownBody.count("for ("), 1);
    QCOMPARE(slowBody.count("pipelineAhead("), 1);
    QCOMPARE(ownBody.count("own.pipeline = procedural->pipelineAhead("), 1);
    QCOMPARE(ownBody.count("own.pipeline ="), 1);
    // the one-argument form: the key's closing bracket ends the call (no "own text too")
    QVERIFY(ownBody.contains("ProceduralProgramKey(translucent, _shapeKey.isDeformed(), _shapeKey.isDualQuatSkinned(), true));"));
    const int nullTest = ownBody.indexOf("if (own.pipeline) {");
    QVERIFY(nullTest > 0 && ownBody.indexOf("list->ask(own);") > nullTest);
    // SIX ask statements in the file and in the function: the four by key, own content's translucent twin, and the
    // own pipeline's one (in its loop of two). A seventh, anywhere in the file, fails here.
    QCOMPARE(payload.count("list->ask("), 6);
    QCOMPARE(slowBody.count("list->ask("), 6);
    // every key given comes from the part's own key: no number from anywhere else is put into shapeKeyBits
    QCOMPARE(slowBody.count("pair.shapeKeyBits = "), 5);
    QCOMPARE(slowBody.count("pair.shapeKeyBits = (uint32_t)ShapeKey::Builder(key).withTranslucent().build()._flags.to_ulong();"), 1);
    QVERIFY(slowBody.contains("const ShapeKey key = _shapeKey.hasOwnPipeline() ? _plainShapeKey : _shapeKey;"));
    QVERIFY(slowBody.contains("pair.shapeKeyBits = (uint32_t)key._flags.to_ulong();"));
    QVERIFY(slowBody.contains("pair.shapeKeyBits = (uint32_t)ShapeKey::Builder(key).withFade().build()._flags.to_ulong();"));
    QVERIFY(slowBody.contains("pair.shapeKeyBits = (uint32_t)shadow.build()._flags.to_ulong();"));
    QVERIFY(slowBody.contains("pair.shapeKeyBits = (uint32_t)ShapeKey::Builder(shadow).withFade().build()._flags.to_ulong();"));
    QVERIFY(slowBody.contains("pair.byShapeKey = true;") && !slowBody.contains("pair.pipeline"));
    // the shadow pairs only for a shadow caster, the fade twins only with an impostor switch
    QCOMPARE(slowBody.count("if (_itemKey.isShadowCaster()) {"), 1);
    QCOMPARE(slowBody.count("if (_impostorSwitch) {"), 2);
}
