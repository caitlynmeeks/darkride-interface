//
//  StateContentTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "StateContentTests.h"

#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <vector>

#include <gpu/Context.h>
#include <gpu/Shader.h>
#include <gpu/vk/VKPipeline.h>

QTEST_GUILESS_MAIN(StateContentTests)

using namespace gpu;
using namespace gpu::vk;

namespace {

// ONE change for each field of gpu::State::Data, in the record's order (State.h). Each sets its field to a value
// that is not the default's. The row counts them against StateWords::COUNT: a field added to the record without a
// word (and a line here) fails the count.
using Change = std::function<void(State::Data&)>;
std::vector<Change> everyFieldChanged() {
    return {
        [](State::Data& d) { d.depthBias = 1.5f; },
        [](State::Data& d) { d.depthBiasSlopeScale = 2.5f; },
        [](State::Data& d) { d.depthTest.writeMask = 0; },
        [](State::Data& d) { d.depthTest.enabled = 1; },
        [](State::Data& d) { d.depthTest.function = LESS; },
        [](State::Data& d) { d.stencilActivation.frontWriteMask = 0x0F; },
        [](State::Data& d) { d.stencilActivation.backWriteMask = 0x0F; },
        [](State::Data& d) { d.stencilActivation.enabled = true; },
        [](State::Data& d) { d.stencilTestFront.function = EQUAL; },
        [](State::Data& d) { d.stencilTestFront.failOp = State::STENCIL_OP_ZERO; },
        [](State::Data& d) { d.stencilTestFront.depthFailOp = State::STENCIL_OP_ZERO; },
        [](State::Data& d) { d.stencilTestFront.passOp = State::STENCIL_OP_ZERO; },
        [](State::Data& d) { d.stencilTestFront.reference = 3; },
        [](State::Data& d) { d.stencilTestFront.readMask = 0x0F; },
        [](State::Data& d) { d.stencilTestBack.function = EQUAL; },
        [](State::Data& d) { d.stencilTestBack.failOp = State::STENCIL_OP_ZERO; },
        [](State::Data& d) { d.stencilTestBack.depthFailOp = State::STENCIL_OP_ZERO; },
        [](State::Data& d) { d.stencilTestBack.passOp = State::STENCIL_OP_ZERO; },
        [](State::Data& d) { d.stencilTestBack.reference = 3; },
        [](State::Data& d) { d.stencilTestBack.readMask = 0x0F; },
        [](State::Data& d) { d.sampleMask = 0x0000FFFF; },
        [](State::Data& d) { d.blendFunction.enabled = 1; },
        [](State::Data& d) { d.blendFunction.sourceColor = State::SRC_ALPHA; },
        [](State::Data& d) { d.blendFunction.sourceAlpha = State::SRC_ALPHA; },
        [](State::Data& d) { d.blendFunction.destColor = State::INV_SRC_ALPHA; },
        [](State::Data& d) { d.blendFunction.destAlpha = State::INV_SRC_ALPHA; },
        [](State::Data& d) { d.blendFunction.opColor = State::BLEND_OP_MAX; },
        [](State::Data& d) { d.blendFunction.opAlpha = State::BLEND_OP_MAX; },
        [](State::Data& d) { d.fillMode = State::FILL_LINE; },
        [](State::Data& d) { d.cullMode = State::CULL_BACK; },
        [](State::Data& d) { d.colorWriteMask = State::WRITE_RED; },
        [](State::Data& d) { d.flags.frontFaceClockwise = true; },
        [](State::Data& d) { d.flags.depthClampEnable = true; },
        [](State::Data& d) { d.flags.scissorEnable = true; },        // not read by make(): in the content all the same
        [](State::Data& d) { d.flags.multisampleEnable = false; },   // not read by make()
        [](State::Data& d) { d.flags.antialisedLineEnable = false; },   // not read by make()
        [](State::Data& d) { d.flags.alphaToCoverageEnable = true; },
    };
}

// a program of its own (two stage shaders with nothing in them: no device, no shader text is asked for)
ShaderPointer aProgram() {
    return Shader::createProgram(Shader::createVertex(Shader::Source()), Shader::createPixel(Shader::Source()));
}

// the key a draw would carry for this Pipeline object: the two numbers, taken as do_setPipeline takes them
PipelineKey keyOf(const PipelinePointer& pipeline) {
    PipelineKey key;
    Stamp stamp = 0;
    key.pipeline = pipeline.get();
    key.stateId = VKPipelineCache::stateNumber(*pipeline, stamp);
    key.programSerial = pipeline->getProgram() ? VKPipelineCache::programNumber(*pipeline->getProgram()) : 0;
    return key;
}

bool sameKey(const PipelineKey& a, const PipelineKey& b) {
    return !(a < b) && !(b < a);
}

// something else in a gpu object's place (another backend's object)
struct Foreign : GPUObject {};

}   // namespace

void StateContentTests::testEqualValuesAreOneContent() {
    State::Data a, b;
    QVERIFY(stateWords(a) == stateWords(b));
    QVERIFY(!(stateWords(a) < stateWords(b)) && !(stateWords(b) < stateWords(a)));
    a.cullMode = b.cullMode = State::CULL_BACK;
    a.depthBias = b.depthBias = 0.25f;
    QVERIFY(stateWords(a) == stateWords(b));
    StateContentTable table(16);
    const uint32_t number = table.numberOf(a);
    QVERIFY(number != 0);
    QCOMPARE(table.numberOf(b), number);
    QCOMPARE(table.known(), 1u);
}

void StateContentTests::testEachFieldInTurnIsAnotherContent() {
    const std::vector<Change> changes = everyFieldChanged();
    QCOMPARE((uint32_t)changes.size(), StateWords::COUNT);   // one change, one word, for each field of the record
    StateContentTable table(64);
    const State::Data plain;
    const StateWords plainWords = stateWords(plain);
    std::set<uint32_t> numbers { table.numberOf(plain) };
    for (size_t index = 0; index < changes.size(); ++index) {
        State::Data changed;
        changes[index](changed);
        const StateWords words = stateWords(changed);
        // exactly ONE word differs from the plain content's, and it is this field's own (no two fields share a word)
        uint32_t differing = 0, where = 0;
        for (uint32_t word = 0; word < StateWords::COUNT; ++word) {
            if (words.words[word] != plainWords.words[word]) {
                ++differing;
                where = word;
            }
        }
        QVERIFY2(differing == 1, qPrintable(QString("field %1: %2 words differ").arg(index).arg(differing)));
        QVERIFY2(where == index, qPrintable(QString("field %1 is in word %2").arg(index).arg(where)));
        const uint32_t number = table.numberOf(changed);
        QVERIFY(number != 0);
        QVERIFY2(numbers.insert(number).second, qPrintable(QString("field %1 got a number given before").arg(index)));
    }
    QCOMPARE((uint32_t)numbers.size(), StateWords::COUNT + 1);
    QCOMPARE(table.known(), StateWords::COUNT + 1);
}

void StateContentTests::testTheFloatsAreComparedByTheirBits() {
    StateContentTable table(16);
    State::Data nan1, nan2, zero, minusZero;
    nan1.depthBias = nan2.depthBias = std::numeric_limits<float>::quiet_NaN();
    QVERIFY(nan1.depthBias != nan2.depthBias);                 // what == says of a NaN
    QVERIFY(stateWords(nan1) == stateWords(nan2));             // the content: equal to itself
    QVERIFY(!(stateWords(nan1) < stateWords(nan1)));
    const uint32_t first = table.numberOf(nan1);
    QVERIFY(first != 0);
    QCOMPARE(table.numberOf(nan2), first);                     // a NaN bias asked twice gets one number
    QCOMPARE(table.numberOf(nan1), first);
    State::Data slopeNan;
    slopeNan.depthBiasSlopeScale = std::numeric_limits<float>::quiet_NaN();
    const uint32_t slope = table.numberOf(slopeNan);
    QVERIFY(slope != 0 && slope != first);
    QCOMPARE(table.numberOf(slopeNan), slope);
    // -0.0 and 0.0 are two contents (harmless: one pipeline more), and each is found again
    minusZero.depthBias = -0.0f;
    QVERIFY(zero.depthBias == minusZero.depthBias);
    const uint32_t plus = table.numberOf(zero), minus = table.numberOf(minusZero);
    QVERIFY(plus != 0 && minus != 0 && plus != minus);
    QCOMPARE(table.numberOf(zero), plus);
    QCOMPARE(table.numberOf(minusZero), minus);
    QCOMPARE(table.known(), 4u);
}

void StateContentTests::testTheWordsOrderIsStrict() {
    // every pair of the contents with one field changed (and a NaN): never both ways, never a content before itself
    std::vector<StateWords> contents { stateWords(State::Data()) };
    for (const Change& change : everyFieldChanged()) {
        State::Data changed;
        change(changed);
        contents.push_back(stateWords(changed));
    }
    State::Data nan;
    nan.depthBias = std::numeric_limits<float>::quiet_NaN();
    contents.push_back(stateWords(nan));
    for (size_t a = 0; a < contents.size(); ++a) {
        QVERIFY(!(contents[a] < contents[a]));
        for (size_t b = a + 1; b < contents.size(); ++b) {
            QVERIFY(!(contents[a] == contents[b]));
            QVERIFY((contents[a] < contents[b]) != (contents[b] < contents[a]));
        }
    }
}

void StateContentTests::testTheTableKeepsACopyByNumber() {
    StateContentTable table(16);
    State::Data shadow;
    shadow.cullMode = State::CULL_BACK;
    shadow.depthTest = State::DepthTest(true, true, GREATER_EQUAL);
    const uint32_t number = table.numberOf(shadow);
    shadow.cullMode = State::CULL_FRONT;            // the caller's record changes after its number was given
    State::Data kept;
    QVERIFY(table.valuesOf(number, kept));
    QCOMPARE((int)kept.cullMode, (int)State::CULL_BACK);   // the copy is the content the number was given for
    QVERIFY(kept.depthTest.isEnabled());
    QCOMPARE((int)kept.depthTest.getFunction(), (int)GREATER_EQUAL);
    QCOMPARE(table.numberOf(kept), number);
    // no number, and a number never given: nothing is written
    State::Data untouched;
    untouched.sampleMask = 0x12345678;
    QVERIFY(!table.valuesOf(0, untouched));
    QVERIFY(!table.valuesOf(number + 1, untouched));
    QVERIFY(!table.valuesOf(~0u, untouched));
    QCOMPARE(untouched.sampleMask, 0x12345678u);
}

void StateContentTests::testTheTableAtItsCeiling() {
    const uint32_t CEILING = 5;
    StateContentTable table(CEILING);
    std::vector<State::Data> contents(CEILING + 3);
    for (uint32_t index = 0; index < contents.size(); ++index) {
        contents[index].sampleMask = 1000 + index;
    }
    for (uint32_t index = 0; index < CEILING; ++index) {
        QCOMPARE(table.numberOf(contents[index]), index + 1);   // numbers 1, 2, ...: a content's place
    }
    QCOMPARE(table.known(), CEILING);
    for (uint32_t index = CEILING; index < contents.size(); ++index) {
        QCOMPARE(table.numberOf(contents[index]), 0u);          // full: NO number, never another content's
        QCOMPARE(table.numberOf(contents[index]), 0u);          // asked again: still none, nothing was kept
    }
    QCOMPARE(table.known(), CEILING);
    for (uint32_t index = 0; index < CEILING; ++index) {
        QCOMPARE(table.numberOf(contents[index]), index + 1);   // the kept ones keep their numbers: none reused
    }
    State::Data none;
    QVERIFY(!table.valuesOf(CEILING + 1, none));
    // a key whose state has no number is not known: the cache's keyKnown refuses stateId 0 (VKPipeline.cpp), so
    // such a draw is left out and counted. Here: the number a full table gives IS that 0.
    QCOMPARE(VKPipelineCache::MAX_STATE_CONTENTS, 1024u);
}

void StateContentTests::testTwoPipelineObjectsWithEqualStateGetOneNumber() {
    // two plumbers' objects: each its own gpu::State object, equal values
    const StatePointer mainViews = std::make_shared<State>(), mirrors = std::make_shared<State>();
    for (const StatePointer& state : { mainViews, mirrors }) {
        state->setCullMode(State::CULL_BACK);
        state->setDepthTest(true, true, GREATER_EQUAL);
    }
    const ShaderPointer program = aProgram();
    const PipelinePointer a = Pipeline::create(program, mainViews), b = Pipeline::create(program, mirrors);
    Stamp stampA = -1, stampB = -1;
    const uint32_t idA = VKPipelineCache::stateNumber(*a, stampA), idB = VKPipelineCache::stateNumber(*b, stampB);
    QVERIFY(idA != 0);
    QCOMPARE(idB, idA);
    QCOMPARE(stampA, mainViews->getStamp());
    QCOMPARE(stampB, mirrors->getStamp());
    State::Data kept;
    QVERIFY(VKPipelineCache::stateValues(idA, kept));
    QVERIFY(stateWords(kept) == stateWords(mainViews->getValues()));
    // another content: another number
    const StatePointer other = std::make_shared<State>();
    other->setCullMode(State::CULL_FRONT);
    other->setDepthTest(true, true, GREATER_EQUAL);
    Stamp stamp = 0;
    const uint32_t idOther = VKPipelineCache::stateNumber(*Pipeline::create(program, other), stamp);
    QVERIFY(idOther != 0 && idOther != idA);
}

void StateContentTests::testAnUnchangedStateDoesNotReachTheTableAgain() {
    // seen from outside: the number comes back the same, and the stamp handed back is the state's own, however
    // often it is asked. (That the asks after the first do not reach the table is the start-up check's figure,
    // "reached the table 0 times", printed by every Vulkan start: the cache's counters are not a test's to read.)
    const StatePointer state = std::make_shared<State>();
    state->setSampleMask(0x00FF00FF);
    const PipelinePointer pipeline = Pipeline::create(aProgram(), state);
    Stamp stamp = -1;
    const uint32_t first = VKPipelineCache::stateNumber(*pipeline, stamp);
    QVERIFY(first != 0);
    for (int ask = 0; ask < 100; ++ask) {
        Stamp again = -1;
        QCOMPARE(VKPipelineCache::stateNumber(*pipeline, again), first);
        QCOMPARE(again, state->getStamp());
    }
}

void StateContentTests::testAStateChangedInPlaceGetsItsNewNumberAndBack() {
    const StatePointer state = std::make_shared<State>();
    state->setColorWriteMask(State::WRITE_RED);
    const PipelinePointer pipeline = Pipeline::create(aProgram(), state);
    Stamp stamp = -1;
    const uint32_t first = VKPipelineCache::stateNumber(*pipeline, stamp);
    const Stamp firstStamp = stamp;
    state->setCullMode(State::CULL_BACK);
    QVERIFY(state->getStamp() != firstStamp);       // what do_setPipeline compares: the stamp has moved
    const uint32_t changed = VKPipelineCache::stateNumber(*pipeline, stamp);
    QVERIFY(changed != 0 && changed != first);
    QCOMPARE(stamp, state->getStamp());
    // the first number's copy is still the FIRST content: a pipeline made for a key with it is that content's
    State::Data keptFirst, keptChanged;
    QVERIFY(VKPipelineCache::stateValues(first, keptFirst));
    QCOMPARE((int)keptFirst.cullMode, (int)State::CULL_NONE);
    QVERIFY(VKPipelineCache::stateValues(changed, keptChanged));
    QCOMPARE((int)keptChanged.cullMode, (int)State::CULL_BACK);
    state->setCullMode(State::CULL_NONE);
    QCOMPARE(VKPipelineCache::stateNumber(*pipeline, stamp), first);    // and back
    state->setCullMode(State::CULL_BACK);
    QCOMPARE(VKPipelineCache::stateNumber(*pipeline, stamp), changed);
}

void StateContentTests::testNoStateAndAForeignObjectGetNoNumber() {
    Stamp stamp = 0;
    const PipelinePointer stateless = Pipeline::create(aProgram(), StatePointer());
    QCOMPARE(VKPipelineCache::stateNumber(*stateless, stamp), 0u);
    QCOMPARE(keyOf(stateless).stateId, 0u);
    // a Pipeline whose gpuObject place holds something that is not ours: no number (a checked cast), asked twice
    const PipelinePointer taken = Pipeline::create(aProgram(), std::make_shared<State>());
    Backend::setGPUObject(*taken, new Foreign());
    QCOMPARE(VKPipelineCache::stateNumber(*taken, stamp), 0u);
    QCOMPARE(VKPipelineCache::stateNumber(*taken, stamp), 0u);
    // the same for a program's place, and a stage shader is never numbered
    const ShaderPointer program = aProgram();
    Backend::setGPUObject(*program, new Foreign());
    QCOMPARE(VKPipelineCache::programNumber(*program), uint64_t(0));
    QCOMPARE(VKPipelineCache::programNumber(*Shader::createVertex(Shader::Source())), uint64_t(0));
}

void StateContentTests::testTheKeyComparesProgramAndState() {
    PipelineKey a, b;
    a.programSerial = b.programSerial = 7;
    a.stateId = b.stateId = 3;
    QVERIFY(sameKey(a, b));
    // which Pipeline object asked is NOT compared
    const PipelinePointer one = Pipeline::create(ShaderPointer(), StatePointer()), two = Pipeline::create(ShaderPointer(), StatePointer());
    a.pipeline = one.get();
    b.pipeline = two.get();
    QVERIFY(sameKey(a, b));
    // the program's number IS (left out, one program's pipeline would be found for another program's draw)
    b.programSerial = 8;
    QVERIFY(!sameKey(a, b));
    QVERIFY((a < b) != (b < a));
    b.programSerial = 7;
    // and the state's content number
    b.stateId = 4;
    QVERIFY(!sameKey(a, b));
    QVERIFY((a < b) != (b < a));
    b.stateId = 3;
    // the rest of the key as before: format content, primitive, target formats, samples, strides
    b.formatId = 1;
    QVERIFY(!sameKey(a, b));
    b.formatId = 0;
    b.depth = VK_FORMAT_D32_SFLOAT;
    QVERIFY(!sameKey(a, b));
    b.depth = a.depth;
    b.strides[3] = 12;
    QVERIFY(!sameKey(a, b));
    b.strides[3] = 0;
    QVERIFY(sameKey(a, b));
}

// The sky's case (entry 57 commit 5): a program whose vertex stage takes no input is keyed without the format a
// draw before it left set, so it has one pipeline under every leftover layout; a program WITH inputs, a
// world-written one included, still has one a layout.
void StateContentTests::testAProgramWithNoVertexInputIsKeyedWithoutTheFormat() {
    // the rule: the compiled module reads no input AND the build's reflection lists none
    std::array<NumberKind, MAX_INPUT_LOCATIONS> none {};
    QVERIFY(takesNoVertexInput(&none, 0));
    // no module (not compiled, or failed): not known, so NOT "no input"
    QVERIFY(!takesNoVertexInput(nullptr, 0));
    // the module reads one input a format could feed, at any such location and of any kind (a world-written
    // shader's position, say)
    for (uint32_t location = 0; location < MAX_INPUT_LOCATIONS; ++location) {
        for (const NumberKind kind : { NumberKind::FLOAT, NumberKind::SIGNED, NumberKind::UNSIGNED }) {
            std::array<NumberKind, MAX_INPUT_LOCATIONS> one {};
            one[location] = kind;
            if (location == (uint32_t)Stream::DRAW_CALL_INFO) {
                // tone mapping's case: the draw call info alone is the backend's own buffer, never a format's
                QVERIFY(takesNoVertexInput(&one, 0));
            } else {
                QVERIFY(!takesNoVertexInput(&one, 0));
            }
            QVERIFY(!takesNoVertexInput(&one, 1));
        }
    }
    // the reflection lists a format's input the module does not read: the two disagree, so NOT "no input"
    QVERIFY(!takesNoVertexInput(&none, 1));
    // which reflected inputs count: every location but the draw call info's (one outside the table counts too)
    QVERIFY(!formatFedInput((int32_t)Stream::DRAW_CALL_INFO));
    for (const int32_t location : { -1, 0, (int32_t)Stream::POSITION, (int32_t)Stream::DRAW_CALL_INFO - 1, (int32_t)MAX_INPUT_LOCATIONS, 99 }) {
        QVERIFY(formatFedInput(location));
    }
    // the draw call info WITH a real attribute keeps its format
    std::array<NumberKind, MAX_INPUT_LOCATIONS> both {};
    both[Stream::DRAW_CALL_INFO] = NumberKind::SIGNED;
    both[Stream::POSITION] = NumberKind::FLOAT;
    QVERIFY(!takesNoVertexInput(&both, 1));
    QVERIFY(!takesNoVertexInput(&both, 0));

    // the format a key is made with, under two layouts left set by other draws
    const Stream::FormatPointer layoutA = std::make_shared<Stream::Format>(), layoutB = std::make_shared<Stream::Format>();
    layoutA->setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
    layoutB->setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
    layoutB->setAttribute(Stream::NORMAL, 0, Element(VEC3, FLOAT, XYZ), 12);
    QVERIFY(keyFormatFor(true, layoutA.get()) == nullptr);
    QVERIFY(keyFormatFor(true, layoutB.get()) == nullptr);
    QVERIFY(keyFormatFor(true, nullptr) == nullptr);
    QVERIFY(keyFormatFor(false, layoutA.get()) == layoutA.get());
    QVERIFY(keyFormatFor(false, layoutB.get()) == layoutB.get());
    // and the keys, as keyFor fills them: no format = content number 0 and no strides
    PipelineKey skyA, skyB, meshA, meshB;
    for (PipelineKey* key : { &skyA, &skyB, &meshA, &meshB }) {
        key->programSerial = 7;
        key->stateId = 3;
    }
    const auto fill = [](PipelineKey& key, const Stream::Format* format, uint32_t contentNumber, uint16_t stride) {
        key.format = format;
        key.formatId = format ? contentNumber : 0;
        if (format) {
            key.strides[0] = stride;
        }
    };
    fill(skyA, keyFormatFor(true, layoutA.get()), 1, 12);
    fill(skyB, keyFormatFor(true, layoutB.get()), 2, 24);
    fill(meshA, keyFormatFor(false, layoutA.get()), 1, 12);
    fill(meshB, keyFormatFor(false, layoutB.get()), 2, 24);
    QVERIFY(sameKey(skyA, skyB));      // one pipeline for the sky
    QVERIFY(!sameKey(meshA, meshB));   // one a layout for a program with inputs
    QVERIFY(!sameKey(skyA, meshA));

    // tone mapping's case (Windows round 18: its pipeline was made late, at a draw, once per leftover layout): its
    // vertex module reads the draw call info alone. The rule's answer, put through the same keyFormatFor a draw and
    // a build-ahead ask both use, gives ONE key under three leftover layouts, and the ask's key (the command's
    // format) is the draw's key (the format last set).
    std::array<NumberKind, MAX_INPUT_LOCATIONS> drawCallInfoOnly {};
    drawCallInfoOnly[Stream::DRAW_CALL_INFO] = NumberKind::SIGNED;
    const bool toneTakesNone = takesNoVertexInput(&drawCallInfoOnly, 0);
    QVERIFY(toneTakesNone);
    const Stream::FormatPointer layoutC = std::make_shared<Stream::Format>();
    layoutC->setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
    layoutC->setAttribute(Stream::TEXCOORD0, 1, Element(VEC2, FLOAT, UV), 0);
    PipelineKey toneAsk, toneA, toneB, toneC;
    for (PipelineKey* key : { &toneAsk, &toneA, &toneB, &toneC }) {
        key->programSerial = 9;
        key->stateId = 3;
    }
    fill(toneAsk, keyFormatFor(toneTakesNone, nullptr), 0, 0);   // the ask at the task's start: no format set yet
    fill(toneA, keyFormatFor(toneTakesNone, layoutA.get()), 1, 12);
    fill(toneB, keyFormatFor(toneTakesNone, layoutB.get()), 2, 24);
    fill(toneC, keyFormatFor(toneTakesNone, layoutC.get()), 3, 12);
    QVERIFY(sameKey(toneA, toneB) && sameKey(toneB, toneC));   // made once, whatever layout was left set
    QVERIFY(sameKey(toneAsk, toneA));                          // the ask's key is the draw's
    std::map<PipelineKey, int> made;
    for (const PipelineKey* key : { &toneAsk, &toneA, &toneB, &toneC }) {
        ++made[*key];
    }
    QCOMPARE(made.size(), size_t(1));
    // the same module WITH a position keeps one key a layout (the draw call info beside a real attribute)
    std::array<NumberKind, MAX_INPUT_LOCATIONS> withPosition = drawCallInfoOnly;
    withPosition[Stream::POSITION] = NumberKind::FLOAT;
    QVERIFY(!takesNoVertexInput(&withPosition, 1));
}

void StateContentTests::testOnePipelineObjectsEndRetiresNothing() {
    const ShaderPointer program = aProgram();
    const StatePointer stateA = std::make_shared<State>(), stateB = std::make_shared<State>();
    stateA->setCullMode(State::CULL_BACK);
    stateB->setCullMode(State::CULL_BACK);
    PipelinePointer a = Pipeline::create(program, stateA);
    const PipelinePointer b = Pipeline::create(program, stateB);
    const PipelineKey keyA = keyOf(a), keyB = keyOf(b);
    QVERIFY(keyA.stateId != 0 && keyA.programSerial != 0);
    QVERIFY(sameKey(keyA, keyB));                    // two objects, equal program and state: ONE key
    std::map<PipelineKey, int> kept;
    kept[keyA] = 41;
    QCOMPARE(kept.size(), size_t(1));
    QCOMPARE(kept.count(keyB), size_t(1));           // the other object's draw finds the entry

    const uint64_t deathsBefore = VKPipelineCache::programDeaths();
    a.reset();                                        // one of the two Pipeline objects ends
    QCOMPARE(VKPipelineCache::programDeaths(), deathsBefore);   // its end wrote no number down, for any cache
    // so the next sweep has no number of it: nothing leaves the table
    int retired = 0;
    QCOMPARE(takeDeadPrograms(kept, std::vector<uint64_t>(), [&retired](int) { ++retired; }), size_t(0));
    QCOMPARE(retired, 0);
    QCOMPARE(kept.size(), size_t(1));
    const PipelineKey again = keyOf(b);               // the other's key still finds the entry
    QVERIFY(sameKey(again, keyB));
    QCOMPARE(kept.at(again), 41);
}

void StateContentTests::testEqualStateWithTwoProgramsIsTwoEntries() {
    const StatePointer state = std::make_shared<State>();
    state->setDepthTest(true, true, GREATER_EQUAL);
    const PipelinePointer a = Pipeline::create(aProgram(), state), b = Pipeline::create(aProgram(), state);
    const PipelineKey keyA = keyOf(a), keyB = keyOf(b);
    QCOMPARE(keyA.stateId, keyB.stateId);
    QVERIFY(keyA.programSerial != 0 && keyB.programSerial != 0 && keyA.programSerial != keyB.programSerial);
    QVERIFY(!sameKey(keyA, keyB));
    std::map<PipelineKey, int> kept;
    kept[keyA] = 1;
    QCOMPARE(kept.count(keyB), size_t(0));           // neither is found by the other's key
    kept[keyB] = 2;
    QCOMPARE(kept.size(), size_t(2));
    QCOMPARE(kept.at(keyA), 1);
    QCOMPARE(kept.at(keyB), 2);
}

void StateContentTests::testOneProgramWithStatesDifferingInOneFieldIsTwoEntries() {
    const ShaderPointer program = aProgram();
    const PipelinePointer plain = Pipeline::create(program, std::make_shared<State>(State::Data()));
    const PipelineKey plainKey = keyOf(plain);
    std::map<PipelineKey, int> kept;
    kept[plainKey] = -1;
    int index = 0;
    for (const Change& change : everyFieldChanged()) {
        State::Data values;
        change(values);
        const PipelinePointer changed = Pipeline::create(program, std::make_shared<State>(values));
        const PipelineKey key = keyOf(changed);
        QCOMPARE(key.programSerial, plainKey.programSerial);
        QVERIFY2(key.stateId != 0 && key.stateId != plainKey.stateId, qPrintable(QString("field %1").arg(index)));
        QVERIFY2(kept.count(key) == 0, qPrintable(QString("field %1 found another content's entry").arg(index)));
        kept[key] = index++;
    }
    QCOMPARE(kept.size(), size_t(StateWords::COUNT + 1));
}

void StateContentTests::testAProgramsEndRetiresEveryEntryOfItOnce() {
    ShaderPointer dying = aProgram();
    const ShaderPointer living = aProgram();
    const StatePointer back = std::make_shared<State>(), front = std::make_shared<State>();
    back->setCullMode(State::CULL_BACK);
    front->setCullMode(State::CULL_FRONT);
    std::map<PipelineKey, int> kept;
    uint64_t dyingNumber = 0;
    {
        // three entries of the dying program (two states; one state with two target formats), two of the living one
        const PipelinePointer d1 = Pipeline::create(dying, back), d2 = Pipeline::create(dying, front);
        const PipelinePointer l1 = Pipeline::create(living, back), l2 = Pipeline::create(living, front);
        PipelineKey key = keyOf(d1);
        dyingNumber = key.programSerial;
        kept[key] = 101;
        key.depth = VK_FORMAT_D32_SFLOAT;
        kept[key] = 102;
        kept[keyOf(d2)] = 103;
        kept[keyOf(l1)] = 201;
        kept[keyOf(l2)] = 202;
        QCOMPARE(kept.size(), size_t(5));
        // the Pipeline objects end here: nothing is written, the program still lives (held below)
        const uint64_t deathsBefore = VKPipelineCache::programDeaths();
        Q_UNUSED(deathsBefore);
    }
    const uint64_t deathsBefore = VKPipelineCache::programDeaths();
    dying.reset();                                    // the last holder: the program ends
    QCOMPARE(VKPipelineCache::programDeaths(), deathsBefore + 1);
    // the sweep: the dead number among others that name nothing here (sorted, as sweepDead sorts them)
    std::vector<uint64_t> dead { dyingNumber, ~uint64_t(0), 0 };
    std::sort(dead.begin(), dead.end());
    std::vector<int> retired;
    QCOMPARE(takeDeadPrograms(kept, dead, [&retired](int value) { retired.push_back(value); }), size_t(3));
    std::sort(retired.begin(), retired.end());
    QCOMPARE(retired, (std::vector<int> { 101, 102, 103 }));     // every entry of it, each exactly once
    QCOMPARE(kept.size(), size_t(2));                             // the table holds none of it after
    for (const auto& entry : kept) {
        QVERIFY(entry.first.programSerial != dyingNumber);
        QVERIFY(entry.second == 201 || entry.second == 202);
    }
    // a second sweep with the same number retires nothing more
    retired.clear();
    QCOMPARE(takeDeadPrograms(kept, dead, [&retired](int value) { retired.push_back(value); }), size_t(0));
    QVERIFY(retired.empty());
    QCOMPARE(kept.size(), size_t(2));
}

void StateContentTests::testADeadProgramsNumberIsNeverGivenAgain() {
    // A find with a dead program's number can only come from a key that carries it, and no later program is ever
    // given it: programs made after the death (the allocator may hand one the dead one's address) all get new,
    // larger numbers. So a kept entry of a dead program cannot be found by a later program's draw.
    std::set<uint64_t> deadNumbers;
    uint64_t largest = 0;
    for (int round = 0; round < 64; ++round) {
        const ShaderPointer program = aProgram();
        const uint64_t number = VKPipelineCache::programNumber(*program);
        QVERIFY(number != 0);
        QCOMPARE(VKPipelineCache::programNumber(*program), number);   // an object keeps its number
        QVERIFY2(deadNumbers.count(number) == 0, "a dead program's number was given again");
        QVERIFY(number > largest);
        largest = number;
        deadNumbers.insert(number);
    }   // each program ends at its round's end
    QCOMPARE(deadNumbers.size(), size_t(64));
}
