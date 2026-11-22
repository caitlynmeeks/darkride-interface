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
    QCOMPARE(draw.count("answer(buildahead::Result::HeldForBudget);"), 1);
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
