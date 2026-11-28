//
//  VKPipeline.cpp
//  libraries/gpu-vk/src/gpu/vk
//
//  Created by rendering (Darkride) on 2026-11-12.
//  Copyright 2026 Darkride contributors. MIT License.
//
#include "VKPipeline.h"

#include "VKShader.h"
#include "VKTexture.h"
#include "VKLive.h"

#include <gpu/Context.h>
#include <gpu/Shader.h>
#include <gpu/ShaderConstants.h>
#include <gpu/State.h>

#include <QtCore/QElapsedTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <string>

using namespace gpu;
using namespace gpu::vk;

bool PipelineKey::operator<(const PipelineKey& other) const {
    // by what the pipeline is (the program's number AND the state's content number, the format's content number),
    // never by which gpu::Pipeline asked nor by an address: see the struct. programSerial comes first: left out, one
    // program's pipeline would be found for another program's draw with an equal state.
    const auto mine = std::tie(programSerial, stateId, formatId, primitive, colourCount, depth, samples);
    const auto theirs = std::tie(other.programSerial, other.stateId, other.formatId, other.primitive, other.colourCount, other.depth, other.samples);
    if (mine != theirs) {
        return mine < theirs;
    }
    const int byColours = memcmp(colours, other.colours, sizeof(colours));
    if (byColours != 0) {
        return byColours < 0;
    }
    return memcmp(strides, other.strides, sizeof(strides)) < 0;
}

// ---- What a gpu object is, for the cache's keys ----
namespace {

// What the backend keeps in a gpu object's own gpuObject place, for one gpu::Pipeline or one program (gpu::Shader):
// destroyed with the object (on whichever thread that is: it owns nothing), and a new object that takes the dead
// one's address starts with none. ONE counter for both kinds, 64 bits, only ever incremented: a number is never
// given twice in a process, and 0 is never given.
//   a PROGRAM's   `serial` is its number in the keys (programSerial) and what its layout is kept by. Its end tells
//                 the caches (programDied): their kept pipelines and the layout of that number go at a frame's start.
//   a PIPELINE's  `serial` names nothing any more (no table is keyed by a Pipeline; kept only so the one counter
//                 says how many objects were met). It is the place the Pipeline's STATE CONTENT NUMBER is kept, with
//                 the state's stamp it was found at (stateNumbered). Its end writes NOTHING anywhere: a flood of
//                 dead Pipelines can fill no list.
struct ObjectSerial : GPUObject {
    ObjectSerial(uint64_t serial, bool program) : serial(serial), program(program) {}
    ~ObjectSerial() override {
        if (program) {
            // the caches are told which program's number died, so their entries for it go (nothing is destroyed here)
            VKPipelineCache::programDied(serial);
        }
    }
    const uint64_t serial;
    const bool program;
    // a Pipeline's only: its state's content number (the low 32 bits) and the state's stamp when that number was
    // found (the high 32); 0 = not found yet. One word, so a reader never sees a number with another ask's stamp.
    std::atomic<uint64_t> stateNumbered { 0 };
    // a program's only: whether its vertex stage takes no vertex input (programTakesNoVertexInput). 0 = not asked
    // yet (or its module was not compiled when asked), 1 = it takes inputs, 2 = it takes none
    std::atomic<uint8_t> vertexInput { 0 };
};

std::atomic<uint64_t> nextObjectSerial { 1 };

// CHECKED (a dynamic_cast): null when the object's place holds something that is not ours, or ours of the other
// kind. Made on the first ask. Asked once for each set of another pipeline, never per draw.
// DRAWING THREAD ONLY (security's MUST A, entry 57), and so are stateNumber and programNumber, which call it: a
// second thread's first ask of the same object would replace the object's place and free the ObjectSerial the
// first still holds. The build-ahead handler asks them on the drawing thread too (do_buildPipelineAhead); a thread
// that only QUEUES asks (entry 57's later commits) holds the program and the pipeline objects themselves and never
// calls these.
template <typename U> ObjectSerial* objectSerial(const U& object, bool program) {
    GPUObject* held = Backend::getGPUObject<GPUObject>(object);
    if (!held) {
        ObjectSerial* made = new ObjectSerial(nextObjectSerial++, program);
        Backend::setGPUObject(object, made);
        return made;
    }
    ObjectSerial* mine = dynamic_cast<ObjectSerial*>(held);
    return (mine && mine->program == program) ? mine : nullptr;
}

// the process's ONE table of state contents (never destroyed: a cache may end while the process does)
StateContentTable& processStates() {
    static StateContentTable* const table = new StateContentTable(VKPipelineCache::MAX_STATE_CONTENTS);
    return *table;
}

// the process's ONE table of format contents (never destroyed, as the states')
FormatContentTable& processFormats() {
    static FormatContentTable* const table = new FormatContentTable(VKPipelineCache::MAX_FORMAT_CONTENTS,
        VKPipelineCache::MAX_FORMAT_CONTENTS_FROM_MESHES, VKPipelineCache::MAX_FORMAT_CONTENT_WORDS);
    return *table;
}
// formats refused because the meshes' share was used, over the process's life (all caches): the builder's two lines
std::atomic<uint32_t> formatsRefusedFromMeshesEver { 0 };

}   // namespace

// Drawing thread only: how often a format's content number and a pipeline's state number are asked in a frame
// (integer adds; frameStart keeps the frame's figures and starts them again), and how many asks walked a format.
static uint32_t formatLookupsThisFrame = 0;
static uint32_t formatWalks = 0;
static uint32_t stateNumbersThisFrame = 0;
// of the state asks: those that reached the process's table (the first ask of a Pipeline object, or its state was
// changed in place since: the second kind counted on its own, never expected), in all and in this frame; and the
// asks the table answered with no number (its ceiling; never expected; said 8 times at most)
static uint32_t stateTableAsks = 0;
static uint32_t stateTableAsksThisFrame = 0;
static uint32_t stateTableAsksMostAFrame = 0;
static uint32_t statesFoundAgain = 0;
static uint32_t statesPastTable = 0;

// ---- A render state's content ----
// THE list of a state's fields: every member of gpu::State::Data (State.h), each exactly, a word each. A field added
// to the record is added here, or two states that differ only in it would share a pipeline (the unit rows change
// each field in turn).
StateWords gpu::vk::stateWords(const State::Data& values) {
    StateWords content;
    uint32_t at = 0;
    const auto put = [&content, &at](uint32_t word) { content.words[at++] = word; };
    const auto bitsOf = [](float value) {
        uint32_t bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        return bits;
    };
    const auto putStencil = [&put](const State::StencilTest& test) {
        put((uint32_t)test.function);
        put((uint32_t)test.failOp);
        put((uint32_t)test.depthFailOp);
        put((uint32_t)test.passOp);
        put((uint32_t)(uint8_t)test.reference);
        put((uint32_t)test.readMask);
    };
    put(bitsOf(values.depthBias));
    put(bitsOf(values.depthBiasSlopeScale));
    put((uint32_t)values.depthTest.writeMask);
    put((uint32_t)values.depthTest.enabled);
    put((uint32_t)values.depthTest.function);
    put((uint32_t)values.stencilActivation.frontWriteMask);
    put((uint32_t)values.stencilActivation.backWriteMask);
    put(values.stencilActivation.enabled ? 1u : 0u);
    putStencil(values.stencilTestFront);
    putStencil(values.stencilTestBack);
    put((uint32_t)values.sampleMask);
    put((uint32_t)values.blendFunction.enabled);
    put((uint32_t)values.blendFunction.sourceColor);
    put((uint32_t)values.blendFunction.sourceAlpha);
    put((uint32_t)values.blendFunction.destColor);
    put((uint32_t)values.blendFunction.destAlpha);
    put((uint32_t)values.blendFunction.opColor);
    put((uint32_t)values.blendFunction.opAlpha);
    put((uint32_t)values.fillMode);
    put((uint32_t)values.cullMode);
    put((uint32_t)values.colorWriteMask);
    put(values.flags.frontFaceClockwise ? 1u : 0u);
    put(values.flags.depthClampEnable ? 1u : 0u);
    put(values.flags.scissorEnable ? 1u : 0u);
    put(values.flags.multisampleEnable ? 1u : 0u);
    put(values.flags.antialisedLineEnable ? 1u : 0u);
    put(values.flags.alphaToCoverageEnable ? 1u : 0u);
    static_assert(StateWords::COUNT == 2 + 3 + 3 + 6 + 6 + 1 + 7 + 3 + 6, "one word for each field of gpu::State::Data");
#if defined(__clang__)
    // (security's SHOULD, entry 57 commit 3) the record's size where every build of ours on the Mac is made: a field
    // added to gpu::State::Data fails here until it has its word above and its line in StateContentTests. Not
    // asserted under other compilers: their size of the same record has not been read.
    static_assert(sizeof(State::Data) == 112, "gpu::State::Data changed: give the new field its word");
#endif
    return content;
}

uint32_t StateContentTable::numberOf(const State::Data& values) {
    const StateWords content = stateWords(values);
    std::lock_guard<std::mutex> guard(_mutex);
    const auto found = _numbers.find(content);
    if (found != _numbers.end()) {
        return found->second;
    }
    if (_values.size() >= _ceiling) {
        return 0;   // full: no number, and nothing is kept for the content
    }
    _values.push_back(values);
    const uint32_t number = (uint32_t)_values.size();
    _numbers.emplace(content, number);
    return number;
}

bool StateContentTable::valuesOf(uint32_t number, State::Data& values) const {
    std::lock_guard<std::mutex> guard(_mutex);
    if (number == 0 || number > _values.size()) {
        return false;
    }
    values = _values[number - 1];
    return true;
}

uint32_t StateContentTable::known() const {
    std::lock_guard<std::mutex> guard(_mutex);
    return (uint32_t)_values.size();
}

uint32_t FormatContentTable::numberOf(const uint64_t* words, uint32_t count, Stream::Format::Origin origin, Answer& answer) {
    if (count > _wordsCeiling) {
        answer = Answer::TooLong;
        return 0;
    }
    const std::string content((const char*)words, count * sizeof(uint64_t));   // the origin is not in it
    std::lock_guard<std::mutex> guard(_mutex);
    const auto found = _numbers.find(content);
    if (found != _numbers.end()) {
        answer = Answer::Found;
        return found->second;
    }
    if (_numbers.size() >= _ceiling) {
        answer = Answer::Full;
        return 0;
    }
    const bool fromMeshes = origin == Stream::Format::Origin::MeshAttributes;
    if (fromMeshes && _fromMeshes >= _fromMeshesCeiling) {
        answer = Answer::FromMeshesFull;
        return 0;
    }
    const uint32_t number = (uint32_t)_numbers.size() + 1;
    _numbers.emplace(content, number);
    if (fromMeshes) {
        ++_fromMeshes;
    }
    answer = Answer::Numbered;
    return number;
}

uint32_t FormatContentTable::known() const {
    std::lock_guard<std::mutex> guard(_mutex);
    return (uint32_t)_numbers.size();
}

uint32_t FormatContentTable::knownFromMeshes() const {
    std::lock_guard<std::mutex> guard(_mutex);
    return _fromMeshes;
}

// WHERE THE TABLE IS ASKED (performance's note on entry 57): only below, in the branch a Pipeline object enters on
// its FIRST set in the process and after a change in place of its state: one map find over at most
// MAX_STATE_CONTENTS contents (about 10 compares of 37 words each) under a mutex nothing holds for longer than
// that. Every other set of another Pipeline object is the cast, the stamp and one atomic load; a set of the object
// already set is one integer compare in the backend (do_setPipeline) and does not come here; a draw never does.
// So one Pipeline object an item (a builder's shader material, later) costs one table ask an item in the frame that
// first sets it, counted (state table asks, and the most in one frame).
uint32_t VKPipelineCache::stateNumber(const Pipeline& pipeline, Stamp& stampSeen) {
    ++stateNumbersThisFrame;
    const StatePointer& live = pipeline.getState();
    ObjectSerial* const mine = live ? objectSerial(pipeline, false) : nullptr;
    if (!mine) {
        return 0;
    }
    // the stamp BEFORE the values: a setter that runs during the ask leaves a stamp that is not this one, so the
    // next set asks again
    const Stamp stamp = live->getStamp();
    stampSeen = stamp;
    const uint64_t numbered = mine->stateNumbered.load(std::memory_order_relaxed);
    uint32_t id = (uint32_t)numbered;
    if (id != 0 && (uint32_t)(numbered >> 32) == (uint32_t)stamp) {
        return id;
    }
    if (id != 0) {
        ++statesFoundAgain;   // changed in place since its number was found: never expected
    }
    ++stateTableAsks;
    stateTableAsksMostAFrame = std::max(stateTableAsksMostAFrame, ++stateTableAsksThisFrame);
    id = processStates().numberOf(live->getValues());
    if (id == 0) {
        // no number: nothing is written into the Pipeline's place (its next set asks again; counted)
        if (++statesPastTable <= 8) {
            vkutil::logLine("render state given no content number: the table of %u contents is full: its draws are left out",
                            MAX_STATE_CONTENTS);
        }
        return 0;
    }
    mine->stateNumbered.store(((uint64_t)(uint32_t)stamp << 32) | id, std::memory_order_relaxed);
    return id;
}

bool VKPipelineCache::stateValues(uint32_t stateId, State::Data& values) {
    return processStates().valuesOf(stateId, values);
}

void VKPipelineCache::stateContentCheck() {
    // not a frame's asks, and not a run's findings: the counters are put back
    const uint32_t before[5] { stateNumbersThisFrame, stateTableAsks, stateTableAsksThisFrame, stateTableAsksMostAFrame, statesFoundAgain };
    State::Data biased;
    biased.depthBias = std::numeric_limits<float>::quiet_NaN();
    biased.cullMode = State::CULL_BACK;
    const StatePointer first = std::make_shared<State>(), second = std::make_shared<State>();
    const StatePointer nan1 = std::make_shared<State>(biased), nan2 = std::make_shared<State>(biased);
    first->setDepthTest(true, true, GREATER_EQUAL);
    second->setDepthTest(true, true, GREATER_EQUAL);
    const PipelinePointer a = Pipeline::create(ShaderPointer(), first), b = Pipeline::create(ShaderPointer(), second);
    const PipelinePointer n1 = Pipeline::create(ShaderPointer(), nan1), n2 = Pipeline::create(ShaderPointer(), nan2);
    Stamp stamp = 0;
    const uint32_t idA = stateNumber(*a, stamp), idB = stateNumber(*b, stamp);
    const uint32_t asksBeforeAgain = stateTableAsks;
    const uint32_t againA = stateNumber(*a, stamp);
    const uint32_t asksForAgain = stateTableAsks - asksBeforeAgain;   // 0: an unchanged state does not reach the table
    second->setCullMode(State::CULL_BACK);
    const uint32_t changed = stateNumber(*b, stamp);
    const StateWords changedContent = stateWords(second->getValues());
    second->setCullMode(State::CULL_NONE);
    const uint32_t changedBack = stateNumber(*b, stamp);
    const uint32_t idNan1 = stateNumber(*n1, stamp), idNan2 = stateNumber(*n2, stamp);
    // the table's copies: the changed content's number still gives the CHANGED values (the state object was changed
    // back since), and the first number gives the first content
    State::Data keptChanged, keptFirst, none;
    const bool keptIsContent = stateValues(changed, keptChanged) && stateWords(keptChanged) == changedContent
        && keptChanged.cullMode == State::CULL_BACK && stateValues(idA, keptFirst)
        && stateWords(keptFirst) == stateWords(first->getValues()) && !stateValues(0, none);
    const bool pass = idA != 0 && idA == idB && againA == idA && asksForAgain == 0 && changed != 0 && changed != idA
        && changedBack == idA && idNan1 != 0 && idNan1 == idNan2 && idNan1 != idA && idNan1 != changed && keptIsContent;
    stateNumbersThisFrame = before[0];
    stateTableAsks = before[1];
    stateTableAsksThisFrame = before[2];
    stateTableAsksMostAFrame = before[3];
    statesFoundAgain = before[4];
    vkutil::logLine("state content check (two Pipeline objects with equal state values; one's state changed in place and back; a NaN "
                    "depth bias in two states): %s: numbers: first %u, equal values %u, asked again %u (reached the table %u times); "
                    "changed in place %u, and back %u; NaN bias %u and %u; the table's copies are the contents: %s; contents known %u",
                    pass ? "PASS" : "FAIL", idA, idB, againA, asksForAgain, changed, changedBack, idNan1, idNan2,
                    keptIsContent ? "yes" : "NO", processStates().known());
}

// A format's content as a number. THE FORMAT KEEPS IT: the ask reads the format's generation and its numbered word
// (Stream.h); equal generations = the number is the content's, and nothing is walked. Otherwise (a format never
// asked, or changed since) the attributes are walked ONCE, the process's table (FormatContentTable) gives the number,
// and the word is written with the generation read BEFORE the walk, so a change during the walk makes the next ask
// walk again. A change in place therefore changes the next draw's key. A REFUSAL IS KEPT TOO (security's S5): the
// word then holds the generation with the number 0, and the format answers 0 at once until it changes (the table
// never frees a place, so asking again could not change the answer; a world's script making many refused formats
// does not make each of their draws walk and lock the table). A format never asked holds 0 in both halves, and its
// generation starts at 1, so it is never taken for a refused one.
// The generation is the low 31 bits of the format's word (its top bit is the format's origin, Stream.h, and is the
// same in every value read here, so the compare is unchanged). It goes round after 2^31 - 1 changes: a wrong match
// would need a multiple of 2^31 - 1 setter calls on ONE Format object between two asks; no caller changes a format in
// place repeatedly, and a script's only path (graphics::Mesh::evalVertexFormat) makes a new Format object for every
// change. If a caller that does is ever added, the generation becomes 64 bits.
uint32_t VKPipelineCache::formatContentId(const Stream::Format& format) {
    ++formatLookupsThisFrame;
    const uint32_t generation = format.contentGeneration();
    const uint64_t numbered = format.contentNumbered();
    uint32_t id = (uint32_t)numbered;
    if (id == 0 || (uint32_t)(numbered >> 32) != generation) {
        if ((uint32_t)(numbered >> 32) == generation) {
            return 0;   // refused at this generation: not walked, not asked again
        }
        id = numberFormat(format, generation);
    }
    return id;
}

// The walk: everything make() reads of a format, each field at a fixed width, two words an attribute, and the channels
// its attributes use. Rare: once for each format object and once more for each change. The origin is not read.
void VKPipelineCache::walkFormat(const Stream::Format& format, FormatContent& content) {
    content.count = 0;
    content.channels = 0;
    for (const auto& attribute : format.getAttributes()) {
        if (content.count + 2 <= MAX_FORMAT_CONTENT_WORDS) {
            content.words[content.count] = (uint64_t)(uint8_t)attribute.first
                | ((uint64_t)(uint8_t)attribute.second._channel << 8) | ((uint64_t)attribute.second._element.getRaw() << 16)
                | ((uint64_t)(uint32_t)attribute.second._frequency << 32);
            content.words[content.count + 1] = (uint64_t)attribute.second._offset;
        }
        content.count += 2;   // past MAX_FORMAT_CONTENT_WORDS only counted: the table then gives no number
        if (attribute.second._channel < FORMAT_CHANNEL_BITS) {
            content.channels |= 1u << attribute.second._channel;
        }
    }
}

uint32_t VKPipelineCache::numberFormat(const Stream::Format& format, uint32_t generation) {
    FormatContent content;
    walkFormat(format, content);
    FormatContentTable::Answer answer = FormatContentTable::Answer::Numbered;
    const uint32_t id = processFormats().numberOf(content.words, content.count, format.origin(), answer);
    ++formatWalks;
    if (id == 0) {
        // no number: the refusal is kept in the format (formatContentId), and counted
        format.setContentNumbered(generation, 0);
        if (answer == FormatContentTable::Answer::FromMeshesFull) {
            // the builder's line, ONCE in the process's life (no world name, no address); the count comes at the end
            if (formatsRefusedFromMeshesEver.fetch_add(1) == 0) {
                vkutil::logLine("vertex formats: meshes made or changed by scripts have used the %u different vertex layouts "
                                "a run allows; a script mesh with a layout not seen before is not drawn with Vulkan until "
                                "Darkride restarts (OpenGL draws it). Models, avatars and the world's own objects are not "
                                "affected. How many were left out is said when the Vulkan view ends",
                                MAX_FORMAT_CONTENTS_FROM_MESHES);
            }
        } else if (++_counts.formatsPastTable <= LINES_A_KIND) {
            vkutil::logLine("vertex format given no content number: the table of %u contents is full, or the format has more "
                            "than %u attributes (%u here): its draws are left out", MAX_FORMAT_CONTENTS,
                            MAX_FORMAT_CONTENT_WORDS / 2, content.count / 2);
        }
        return 0;
    }
    if (id >= _formatChannels.size()) {
        _formatChannels.resize(id + 1, 0);
    }
    _formatChannels[id] = content.channels | FORMAT_CHANNELS_HELD;
    format.setContentNumbered(generation, id);
    return id;
}

// The channels a format's attributes use, as bits (channel 0 = bit 0), for the key's stride loop: kept with the number
// at the one walk, so no draw walks the format's map. A number this cache has not walked itself (another cache
// numbered the format) is walked here once.
uint32_t VKPipelineCache::formatChannels(uint32_t id, const Stream::Format& format) {
    if (id < _formatChannels.size() && (_formatChannels[id] & FORMAT_CHANNELS_HELD)) {
        return _formatChannels[id] & ~FORMAT_CHANNELS_HELD;
    }
    uint32_t channels = 0;
    for (const auto& attribute : format.getAttributes()) {
        if (attribute.second._channel < FORMAT_CHANNEL_BITS) {
            channels |= 1u << attribute.second._channel;
        }
    }
    if (id != 0 && id <= MAX_FORMAT_CONTENTS) {
        if (id >= _formatChannels.size()) {
            _formatChannels.resize(id + 1, 0);
        }
        _formatChannels[id] = channels | FORMAT_CHANNELS_HELD;
    }
    return channels;
}

void VKPipelineCache::formatContentCheck() {
    const Element element(VEC3, FLOAT, XYZ);
    const auto fill = [&element](Stream::Format& format, uint32_t attributes, uint32_t lastOffset) {
        for (uint32_t slot = 0; slot < attributes; ++slot) {
            format.setAttribute((Stream::Slot)slot, (Stream::Slot)0, element, slot + 1 == attributes ? lastOffset : slot * 12);
        }
    };
    Stream::Format a16, b16, c16, start16, a17, b17, c17;
    fill(a16, 16, 1000);
    fill(b16, 16, 1001);       // differs from a16 in the last attribute only
    fill(c16, 16, 1000);       // another object with a16's content
    fill(start16, 16, 15 * 12);   // the first 16 attributes of a17, and no more
    fill(a17, 17, 1000);       // one more than the fixed buffer holds
    fill(b17, 17, 1001);
    fill(c17, 17, 1000);
    const uint32_t before = formatLookupsThisFrame;
    const uint32_t ids[7] { formatContentId(a16), formatContentId(b16), formatContentId(c16), formatContentId(start16),
                            formatContentId(a17), formatContentId(b17), formatContentId(c17) };
    const uint32_t walksBeforeAgain = formatWalks;
    const uint32_t again16 = formatContentId(a16), again17 = formatContentId(a17);
    const uint32_t walksForAgain = formatWalks - walksBeforeAgain;   // 0: an unchanged format is not walked again
    // security's item 19: a format CHANGED IN PLACE gets its new content's number at the next ask, and its old one
    // when it is changed back (c16 becomes b16's content, then a16's again)
    c16.setAttribute((Stream::Slot)15, (Stream::Slot)0, element, 1001);
    const uint32_t changed = formatContentId(c16);
    c16.setAttribute((Stream::Slot)15, (Stream::Slot)0, element, 1000);
    const uint32_t changedBack = formatContentId(c16);
    // the channels kept with a number: the check's formats all feed channel 0 alone
    const uint32_t channels16 = formatChannels(ids[0], a16);
    formatLookupsThisFrame = before;   // not a frame's lookups
    const bool pass = ids[0] != 0 && ids[4] != 0 && ids[0] == ids[2] && ids[0] != ids[1] && ids[4] == ids[6] && ids[4] != ids[5]
        && ids[3] != ids[4] && ids[3] != ids[0] && ids[0] != ids[4] && again16 == ids[0] && again17 == ids[4]
        && a17.getAttributes().size() == 17 && walksForAgain == 0 && changed == ids[1] && changedBack == ids[0]
        && channels16 == 1u;
    vkutil::logLine("format content check (16 and 17 attributes; two that differ only in the last attribute; a 16 that is a 17's "
                    "start): %s: numbers 16: %u, last differs %u, same content %u, asked again %u; the 17's start alone %u; 17: %u, last "
                    "differs %u, same content %u, asked again %u; the 17 holds %zu attributes; asked again walked %u formats; a 16 "
                    "changed in place to the 'last differs' content %u, and back %u; the 16's channels as bits %u",
                    pass ? "PASS" : "FAIL", ids[0], ids[1], ids[2], again16, ids[3], ids[4], ids[5], ids[6], again17,
                    a17.getAttributes().size(), walksForAgain, changed, changedBack, channels16);
}

uint64_t VKPipelineCache::programNumber(const Shader& program) {
    // a stage shader's place holds its VKShader, never a number: only a program is asked (0 = nothing is looked up)
    const ObjectSerial* const mine = program.getType() == Shader::PROGRAM ? objectSerial(program, true) : nullptr;
    return mine ? mine->serial : 0;
}

bool gpu::vk::takesNoVertexInput(const std::array<NumberKind, MAX_INPUT_LOCATIONS>* moduleInputs, size_t reflectedFormatInputs) {
    if (!moduleInputs || reflectedFormatInputs != 0) {
        return false;
    }
    for (uint32_t location = 0; location < MAX_INPUT_LOCATIONS; ++location) {
        if (formatFedInput((int32_t)location) && (*moduleInputs)[location] != NumberKind::NONE) {
            return false;
        }
    }
    return true;
}

bool VKPipelineCache::programTakesNoVertexInput(const Shader& program, const VKShader* vertexModule) {
    static const uint8_t NOT_ASKED = 0, TAKES_INPUT = 1, TAKES_NONE = 2;
    ObjectSerial* const mine = program.getType() == Shader::PROGRAM ? objectSerial(program, true) : nullptr;
    if (!mine) {
        return false;
    }
    const uint8_t kept = mine->vertexInput.load(std::memory_order_relaxed);
    if (kept != NOT_ASKED) {
        return kept == TAKES_NONE;
    }
    const ShaderPointer& vertexShader = program.getShaders().size() > Shader::VERTEX ? program.getShaders()[Shader::VERTEX] : ShaderPointer();
    if (!vertexShader || !vertexModule || vertexModule->module == VK_NULL_HANDLE) {
        return false;   // not compiled: nothing is kept, the key carries the format
    }
    // the reflection the pipeline's vertex layout is made from (make(), below); once per program, never at a draw
    size_t reflected = 0;
    for (const auto& input : vertexShader->getReflection(dialectInUse(), shader::Variant::Mono).inputs) {
        if (formatFedInput(input.second)) {
            ++reflected;
        }
    }
    const bool none = takesNoVertexInput(&vertexModule->inputKinds, reflected);
    mine->vertexInput.store(none ? TAKES_NONE : TAKES_INPUT, std::memory_order_relaxed);
    return none;
}

bool gpu::vk::layoutCovers(const ProgramLayout& layout, const ShaderBindings& module, std::string& lacking) {
    const size_t before = lacking.size();
    const auto note = [&lacking](uint32_t set, uint32_t binding, const char* why) {
        lacking += (lacking.empty() ? "set " : ", set ") + std::to_string(set) + " binding " + std::to_string(binding) + why;
    };
    for (const ShaderBindings::Shared& pair : module.shared) {
        note(pair.set, pair.binding, " (two variables of the module at this one binding)");
    }
    for (uint32_t number : module.uniformBuffers) {
        if (std::find(layout.uniformBuffers.begin(), layout.uniformBuffers.end(), number) == layout.uniformBuffers.end()) {
            note(SET_UNIFORM_BUFFERS, number, "");
        }
    }
    for (const TextureBinding& texture : module.textures) {
        // the descriptor's type is the layout's: a texture buffer is a buffer view, everything else an image with a sampler
        const TextureBinding* declared = nullptr;
        for (const TextureBinding& candidate : layout.textures) {
            if (candidate.binding == texture.binding) {
                declared = &candidate;
            }
        }
        if (!declared) {
            note(SET_TEXTURES, texture.binding, "");
        } else if ((declared->dim == TextureBinding::DIM_BUFFER) != (texture.dim == TextureBinding::DIM_BUFFER)) {
            note(SET_TEXTURES, texture.binding, " (declared as the other kind of descriptor)");
        } else if (declared->dim != texture.dim || declared->arrayed != texture.arrayed
                   || declared->multisampled != texture.multisampled || declared->depth != texture.depth) {
            // one descriptor, one image view: 2D against cube, an array against a single, a shadow sampler against a plain one
            note(SET_TEXTURES, texture.binding, " (declared as another type of texture)");
        }
    }
    for (uint32_t number : module.storageBuffers) {
        if (std::find(layout.storageBuffers.begin(), layout.storageBuffers.end(), number) == layout.storageBuffers.end()) {
            note(SET_RESOURCE_BUFFERS, number, "");
        }
    }
    return lacking.size() == before;
}

static void destroyLayout(const vkutil::Context& context, const ProgramLayout& layout) {
    if (layout.layout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(context.device, layout.layout, nullptr);
    }
    for (VkDescriptorSetLayout set : layout.sets) {
        if (set != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(context.device, set, nullptr);
        }
    }
}

// The living caches, for programDied: one mutex over the list and over every cache's list of dead numbers. Never
// destroyed (a gpu object can die while the process ends, after a static's own end).
static std::mutex& cachesMutex() {
    static std::mutex* const mutex = new std::mutex;
    return *mutex;
}
static std::vector<VKPipelineCache*>& livingCaches() {
    static std::vector<VKPipelineCache*>* const caches = new std::vector<VKPipelineCache*>;
    return *caches;
}

VKPipelineCache::VKPipelineCache(const vkutil::Context& context) : _context(context), _vertexFormats(VertexFormatsTaken::ofDevice(context)) {
    {
        std::lock_guard<std::mutex> guard(cachesMutex());
        livingCaches().push_back(this);
    }
    // the start's line: which of our vertex formats this device does NOT take (format numbers only). A pipeline that
    // would feed an input with one of them is refused at make (vertexFeedFor).
    std::string notTaken;
    for (uint32_t index = 0; index < VertexFormatsTaken::COUNT; ++index) {
        if (!_vertexFormats.takes(VertexFormatsTaken::LIST[index])) {
            notTaken += (notTaken.empty() ? "" : ", ") + std::to_string((int)VertexFormatsTaken::LIST[index]);
        }
    }
    vkutil::logLine("vertex formats not taken by this device (VkFormat numbers, of the %u the engine can feed): %s",
                    VertexFormatsTaken::COUNT, notTaken.empty() ? "none" : notTaken.c_str());
}

static std::atomic<uint64_t> programDeathsSeen { 0 };
uint64_t VKPipelineCache::programDeaths() {
    return programDeathsSeen.load(std::memory_order_relaxed);
}

void VKPipelineCache::programDied(uint64_t programSerial) {
    // any thread, inside a program's end: a word written under a mutex nothing holds for long (the drawing thread
    // only TRIES it, sweepDead), nothing looked up, nothing destroyed
    programDeathsSeen.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> guard(cachesMutex());
    for (VKPipelineCache* cache : livingCaches()) {
        std::vector<uint64_t>& list = cache->_deadPrograms;
        if (list.size() >= MAX_DEAD_WAITING) {
            // security, 11-19: the list has a ceiling (a cache that draws no new frame while a world makes and
            // drops materials). A number not written down is only COUNTED: its entries (the program's kept
            // pipelines AND its layout, both still in the tables) then stay until the cache's end.
            cache->_deadNotWritten.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        list.push_back(programSerial);
        cache->_deadWaiting.store(true, std::memory_order_relaxed);
    }
}

// What becomes of a dead PROGRAM's entries: its number is never given again, so an entry kept by it would never be
// found again; its kept pipelines and then its layout are taken out here. THE ONE MOMENT a kept pipeline is retired:
// the frame's start after its program's number arrived in the list. A dead gpu::Pipeline retires nothing (several
// Pipeline objects share a kept pipeline; none of them owns it). No living Pipeline can ask for a dead program's
// pipeline: a Pipeline holds its program (gpu/Pipeline.h), so the program ends only after every Pipeline naming it.
void VKPipelineCache::sweepDead() {
    if (!_deadWaiting.load(std::memory_order_relaxed)) {
        return;   // the usual frame: one load
    }
    std::vector<uint64_t> programs;
    {
        // tried, never waited for (the holder may be a low-priority thread switched out)
        std::unique_lock<std::mutex> guard(cachesMutex(), std::try_to_lock);
        if (!guard.owns_lock()) {
            return;   // the next frame takes them
        }
        programs.swap(_deadPrograms);
        _deadWaiting.store(false, std::memory_order_relaxed);
    }
    const auto start = std::chrono::steady_clock::now();
    _counts.deadProgramsSwept += programs.size();
    if (!programs.empty()) {
        // FIRST the dead programs' kept pipelines, in this same sweep and BEFORE their layouts below: so a pipeline
        // made with a layout is retired no later than the layout, and rule 3 (a layout is destroyed only in a run
        // that left no retired pipeline waiting) destroys it first. One walk of the table, whatever number of deaths.
        std::sort(programs.begin(), programs.end());
        takeDeadPrograms(_pipelines, programs, [this](const VKPipelineObject& object) {
            if (object.pipeline != VK_NULL_HANDLE) {
                ++_counts.deadEntriesRetired;
            }
            countKept(object, -1);
            retire(object);   // destroyed once the frames that may name it are done (destroyRetired)
        });
    }
    bool layoutRetired = false;
    for (const uint64_t program : programs) {
        // A dead program's layout: out of the kept map, stamped as a retired pipeline is (this frame's number);
        // destroyRetired frees it once its five rules hold (VKPipeline.h, RetiredLayout).
        // Not here: the frame recorded last may still be on the GPU with it bound, and descriptor sets made for it
        // still exist until this frame's start has dropped them.
        const auto found = _layouts.find(program);
        if (found != _layouts.end()) {
            _retiredLayouts.push_back(RetiredLayout { std::move(found->second), frameNumber() });
            _layouts.erase(found);
            ++_counts.deadLayoutsRetired;
            layoutRetired = true;
        }
    }
    if (layoutRetired) {
        // Rule 5: the backend's kept descriptor sets may have been made for a layout retired now. One ask a sweep,
        // however many layouts (the backend compares the number once a frame, after frameStart, in this same frame's
        // start: VKBackend::beginFrame), as a texture's or a buffer's death asks. With sets not kept, the per-frame
        // pool is reset there at every frame's start.
        noteDeviceObjectDied();
        _counts.layoutsMostWaiting = std::max(_counts.layoutsMostWaiting, _retiredLayouts.size());
    }
    _counts.longestSweepMs = std::max(_counts.longestSweepMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
}

void VKPipelineCache::destroyRetired() {
    if ((_retiredPipelines.empty() && _retiredLayouts.empty()) || !isLive()) {
        return;   // not live (the tools): kept until the cache's end
    }
    if (deviceIsLost()) {
        return;   // (d) below: a device seen lost is asked nothing more
    }
    // WHERE THIS SAFETY TEXT STANDS (11-21): (a)-(f) and the five rules below were read against the LAB's display
    // path (VulkanLabDisplayPlugin.cpp; the line numbers are its). The product's display path is a later commit: it
    // re-anchors each letter at its own file:line, and writes (d) anew, because the product does NOT end the process
    // on a lost device. THAT COMMIT HAS WRITTEN (d) (below); the other letters still carry the lab file's line
    // numbers and are re-anchored when the product's path is reviewed whole. Until then the build's switch that
    // lets the setting be on stays off, so nothing live reaches this function.
    // FRAME STAMPS (security's MUST, 11-21; they replace the trash-run number the texts below were first written
    // for). A pipeline retired while frameNumber() read N left every table then, so nothing recorded after frame N
    // names it; frames up to N may. It is destroyed only once lastFinishedFrame() has reached N (retiredReady):
    // the display path raises that number only after a wait for a frame's own fence, or for the whole device, came
    // back with success (VKLive.h), so every command buffer that could name it has run to its end. A frame whose
    // submit failed or that was never handed over is never noted finished: what was retired in it waits for a
    // later frame's finish (a larger number covers it; its own commands never ran). Nothing here waits for the
    // GPU. The same rule a dead texture's image is destroyed by (recycleFinished). Where (a)-(f) below say "a
    // trash run" or "the trash-run number has moved on", read "the frame it was retired in is known finished".
    // Security's three questions (11-19), as read in VulkanLabDisplayPlugin.cpp at 4612782f77:
    // (a) Who can still name it. Every present records a NEW command buffer: a held frame is not a kept buffer run
    //     again, it is only composited again (beginFrame with newFrame false, then compositeLayers; :1349-1354),
    //     and its draws ask this cache at their own recording. One frame is in flight at most (a present waits for
    //     the last one, :1182; the view begins none while one is in flight, :558). The trash is emptied only with a
    //     new frame queued and none in flight (:1030-1032), before that frame's recording begins. So after a
    //     trash run, every buffer recorded before it has finished, and none recorded after it can name a pipeline
    //     that left the tables before it.
    // (b) No worker holds or makes it: a job's pipeline is taken out of the job when it is adopted (take()), and
    //     only adopted pipelines are ever retired; a job that is let go destroys its own, never-drawn pipeline.
    // (c) No frame finished (a minimised window, a resize, a lost device, a wait that timed out): the pipeline waits
    //     here, and the cache's end destroys what waits, as before.
    // (d) A LOST DEVICE, IN THE PRODUCT (written anew 11-21 with the "picture lost" commit; it replaces the lab's
    //     text, in which every seen loss ended the process). A loss that is SEEN no longer ends the process: the
    //     display path's pictureLost (VulkanDisplayPlugin.cpp:118, its ONE caller of gpu::vk::noteDeviceLost) sets
    //     the process's lost flag (VKLive.cpp:55) at any of its eight device places, and from then on NOTHING is
    //     asked of that device, not even a destroy (stricter than security's rule, which lets destroys and frees
    //     run): this function returns at its top (the test above), the cache's end and the backend's end return
    //     before their first destroy, the trash is never emptied again (destroyUpTo, VKLive.cpp:87), and the
    //     display path begins and executes no frame, so frameStart is not reached again either. What waits here
    //     then goes with the process. A loss NOT seen yet: this function may still call vkDestroyPipeline once
    //     more. That stays valid: by the specification's "Lost Device" a loss destroys no child object, its handles
    //     stay valid and are still to be destroyed, and a command that reports no error must still work. A create
    //     call that fails on a lost device leaves a job with no pipeline: nothing to retire. A failed wait for the
    //     device is never made again (the display path's dropSwapchain returns at its top once the flag is set). An
    //     ordinary quit of the client destroys no device: Context::destroy's one client caller is a failed start's
    //     take-down (VulkanView::takeDownFailedStart), which skips it when that start's device stopped answering.
    // Performance's budget (11-19), BY TIME since the fourth lab commit: a run stops once DESTROY_BUDGET_MS is spent
    // or MAX_DESTROYED_A_FRAME are destroyed, whichever comes first; the rest keep their stamps and go at the next
    // frames' starts (a world left at once retires every hook pipeline together).
    // Security's two questions on the time budget (19:05 11-19):
    // (e) It cannot destroy a pipeline a frame in flight still uses. Which pipelines MAY be destroyed is decided by
    //     `ready` alone, the same test as before (the trash-run number has moved on since the pipeline was retired:
    //     (a) above). The budget is read only together with `ready` and can only turn a destroy into a wait: there
    //     is no path on which the clock or the count makes a pipeline that is not ready be destroyed.
    // (f) It cannot leave a retired pipeline alive for good. The clock is looked at AFTER a destroy, never before
    //     the first one, so a run that finds a pipeline ready destroys at least one however slow the call was; the
    //     list is walked from its front and keeps its order, so the oldest ready one goes first; and what still
    //     waits when the cache ends is destroyed there (~VKPipelineCache), as before. A pipeline that waits longer
    //     left every table when it was retired: nothing can name it while it waits, it only holds its memory.
    // A DEAD PROGRAM's LAYOUT (the fifth lab commit; VKPipeline.h, RetiredLayout) goes in the same run, after the
    // pipelines, under five rules. Why each makes the destroy safe:
    // 1. `ready`: the frame the layout was retired in is known finished, as for a pipeline (FRAME STAMPS above):
    //    every command buffer recorded before the retiring has finished, and none recorded later can name it: the
    //    layout left _layouts at the retiring, a program's number is never given again, and a program is dead only
    //    when no gpu::Pipeline holds it, so no frame still to be drawn carries a draw with it (a queued gpu::Frame
    //    holds its Pipelines, a Pipeline holds its program). AND it was retired in an EARLIER frame's start: so
    //    that frame's start has run to its end since, with the sets' drop of rule 5 in it. (With frame stamps the
    //    second half follows from the first: this function runs at a frame's start, and the frame it runs in is
    //    not finished. The test stays, written out.)
    // 2. No job holds it: a PipelineJob filled with its handle keeps a count on its LayoutHold until the job is
    //    destroyed, and jobs are filled and destroyed on this thread only (a worker's count moves to the list
    //    this thread empties: VKHookWorkers.h), so the count read here cannot rise or fall under the read. A job
    //    let go in sweepDead may still be inside vkCreateGraphicsPipelines naming the layout: then the count is 2
    //    and the layout waits (counted: frames held by a job).
    // 3. No retired pipeline waits: a layout is destroyed only in a run that left _retiredPipelines empty. A dead
    //    program's kept pipelines are retired in the SAME sweep as its layout and before it (sweepDead; since the
    //    key is by content, entry 57: they are found by the program's number, not by a dead Pipeline's), so they
    //    are destroyed first; a pipeline made with the layout is never alive after it.
    // 4. No death went unwritten (_deadNotWritten): then no layout is freed before the cache's end. (Since the key
    //    is by content the list holds programs' numbers only, and a program whose death went unwritten keeps BOTH
    //    its pipelines and its layout in the tables, so this rule no longer guards a case that is known; it stands
    //    as reviewed.)
    // 5. No descriptor set made for it is left: the retiring asked for the kept sets' drop (sweepDead), carried
    //    out later in that same frame's start; sets that are not kept go with the per-frame pool at every frame's
    //    start; and no set is made for it afterwards (rule 1's reason). A kept set's key carries the layout's
    //    serial, never given again.
    // So at the destroy nothing names the layout: no pipeline, no command buffer in flight, no set, no job. The
    // specification's finer permissions (a set layout destroyed while sets made from it live; a pipeline layout
    // destroyed after its pipelines were made) are not leaned on: drivers differ there.
    // The budget is the pipelines' own, shared: one clock for the run, the same DESTROY_BUDGET_MS looked at after
    // each layout (four destroy calls), the same ceiling by count with a layout counted as one. Questions (e) and
    // (f) hold for a layout as written: the budget only turns a destroy into a wait, and what waits at the cache's
    // end is destroyed there. "The first ready one of a run with nothing destroyed yet always goes" is true for a
    // layout only when the pipelines' part of the same run destroyed nothing: the time spent carries over (one
    // clock), so after pipelines the first ready layout may wait for the next frame (security, 11-19).
    const uint64_t finished = lastFinishedFrame();
    const uint64_t frame = frameNumber();
    const auto start = std::chrono::steady_clock::now();
    const auto spentMs = [start] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
    size_t keptCount = 0;
    uint32_t destroyed = 0;
    bool held = false;
    bool timeSpent = false;
    for (const Retired& retired : _retiredPipelines) {
        const bool ready = retiredReady(retired.frameThen, finished);
        if (ready && !timeSpent && destroyed < MAX_DESTROYED_A_FRAME) {
            vkDestroyPipeline(_context.device, retired.pipeline, nullptr);
            ++_counts.retiredDestroyed;
            ++destroyed;
            timeSpent = spentMs() >= DESTROY_BUDGET_MS;
        } else {
            held = held || ready;
            _retiredPipelines[keptCount++] = retired;
        }
    }
    _retiredPipelines.resize(keptCount);
    uint32_t layoutsDestroyed = 0;
    if (!_retiredLayouts.empty() && _retiredPipelines.empty()) {   // rule 3
        if (_deadNotWritten.load(std::memory_order_relaxed) != 0) {
            ++_counts.layoutFramesHeldByUnwritten;   // rule 4: they wait for the cache's end
        } else {
            size_t keptLayouts = 0;
            bool heldByJob = false;
            for (size_t index = 0; index < _retiredLayouts.size(); ++index) {
                RetiredLayout& retired = _retiredLayouts[index];
                const bool ready = retiredReady(retired.frameThen, finished) && frame > retired.frameThen;   // rule 1
                const bool named = retired.layout.hold.use_count() > 1;                          // rule 2
                if (ready && !named && !timeSpent && destroyed + layoutsDestroyed < MAX_DESTROYED_A_FRAME) {
                    const double before = spentMs();
                    destroyLayout(_context, retired.layout);
                    const double after = spentMs();
                    _counts.longestLayoutMs = std::max(_counts.longestLayoutMs, after - before);
                    ++_counts.layoutsDestroyed;
                    ++layoutsDestroyed;
                    timeSpent = after >= DESTROY_BUDGET_MS;
                } else {
                    heldByJob = heldByJob || (ready && named);
                    held = held || (ready && !named);
                    if (keptLayouts != index) {
                        _retiredLayouts[keptLayouts] = std::move(retired);
                    }
                    ++keptLayouts;
                }
            }
            _retiredLayouts.erase(_retiredLayouts.begin() + (std::ptrdiff_t)keptLayouts, _retiredLayouts.end());
            _counts.layoutFramesHeldByJob += heldByJob ? 1 : 0;
        }
    }
    if (held) {
        ++_counts.destroyHeldFrames;
        ++(timeSpent ? _counts.destroyStoppedByTime : _counts.destroyStoppedByCount);
    }
    if (destroyed + layoutsDestroyed > 0) {
        // on the drawing thread, at a frame's start: its longest run (pipelines and layouts together)
        _counts.longestDestroyMs = std::max(_counts.longestDestroyMs, spentMs());
        _counts.mostDestroyedARun = std::max(_counts.mostDestroyedARun, destroyed);
        _counts.mostLayoutsARun = std::max(_counts.mostLayoutsARun, layoutsDestroyed);
    }
}

// The number of a pair of shader names (asked once for each pipeline made: a string put together and one lookup)
uint32_t VKPipelineCache::namesNumber(const std::string& vertexName, const std::string& pixelName) {
    // a name is counted by its first MAX_NAME_LENGTH bytes (the build's names are short; should a
    // builder's material ever name a shader, a long name can neither grow the list's strings nor the quit's line)
    static const size_t MAX_NAME_LENGTH = 96;
    const std::string names = vertexName.substr(0, MAX_NAME_LENGTH) + " + " + pixelName.substr(0, MAX_NAME_LENGTH);
    const auto found = _namesNumbers.find(names);
    if (found != _namesNumbers.end()) {
        return found->second;
    }
    static const size_t MAX_NAMES = 4096;   // the build's shaders give some hundreds of pairs; past it: not counted
    if (_names.size() >= MAX_NAMES) {
        return 0;
    }
    _names.push_back(names);
    _keptByNames.push_back(0);
    _madeByNames.push_back(0);
    return _namesNumbers[names] = (uint32_t)_names.size();
}

void VKPipelineCache::countKept(const VKPipelineObject& object, int by) {
    if (object.pipeline == VK_NULL_HANDLE || object.namesNumber == 0 || object.namesNumber > _keptByNames.size()) {
        return;
    }
    uint32_t& kept = _keptByNames[object.namesNumber - 1];
    if (by > 0) {
        ++kept;
        ++_madeByNames[object.namesNumber - 1];
    } else if (kept > 0) {
        --kept;
    }
}

void VKPipelineCache::sayKept() const {
    size_t withPipeline = 0;
    for (const auto& entry : _pipelines) {
        withPipeline += entry.second.pipeline != VK_NULL_HANDLE ? 1 : 0;
    }
    uint32_t pairs = 0;
    uint64_t counted = 0;
    for (const auto& named : _namesNumbers) {
        const uint32_t keptNow = _keptByNames[named.second - 1];
        if (keptNow > 0) {
            ++pairs;
            counted += keptNow;
            vkutil::logLine("kept pipeline pair: %s: kept %u, made so far %u", named.first.c_str(), keptNow, _madeByNames[named.second - 1]);
        }
    }
    vkutil::logLine("kept pipelines: %zu with a pipeline (of %zu entries), %llu of them counted under %u pairs of shader names "
                    "(%zu pairs met in all); %zu layouts; dead programs' layouts still waiting %zu, retired pipelines still waiting %zu",
                    withPipeline, _pipelines.size(), (unsigned long long)counted, pairs, _names.size(), _layouts.size(),
                    _retiredLayouts.size(), _retiredPipelines.size());
}

VKPipelineCache::Counts VKPipelineCache::counts() const {
    Counts counts = _counts;
    counts.formatWalks = formatWalks;
    counts.formatContentsKnown = processFormats().known();
    counts.stateContentsKnown = processStates().known();
    counts.stateTableAsks = stateTableAsks;
    counts.stateTableAsksMostAFrame = stateTableAsksMostAFrame;
    counts.statesFoundAgain = statesFoundAgain;
    counts.statesPastTable = statesPastTable;
    counts.deadNotWritten = _deadNotWritten.load(std::memory_order_relaxed);
    counts.retiredWaiting = _retiredPipelines.size();
    counts.layoutsWaiting = _retiredLayouts.size();
    counts.keptPipelines = _pipelines.size();
    counts.keptLayouts = _layouts.size();
    return counts;
}

VKPipelineCache::~VKPipelineCache() {
    bool lastCache = false;
    {
        // no number is written down for this cache from here on
        std::lock_guard<std::mutex> guard(cachesMutex());
        std::vector<VKPipelineCache*>& caches = livingCaches();
        caches.erase(std::remove(caches.begin(), caches.end(), this), caches.end());
        lastCache = caches.empty();
    }
    // the builder's second line (S5), only when the meshes' share was used: how many script formats were left out
    const uint32_t refusedFromMeshes = formatsRefusedFromMeshesEver.load();
    if (lastCache && refusedFromMeshes != 0) {
        vkutil::logLine("vertex formats: %u script mesh format(s) were not drawn with Vulkan in this run: the %u different "
                        "vertex layouts a run allows for meshes made or changed by scripts were used", refusedFromMeshes,
                        MAX_FORMAT_CONTENTS_FROM_MESHES);
    }
    if (deviceIsLost()) {
        return;   // a device seen lost is asked nothing, not even a destroy: what waits goes with the process
    }
    // every job ran in line and is gone: nothing names a pipeline, a layout or a module of this cache from another thread
    for (const auto& entry : _pipelines) {
        if (entry.second.pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(_context.device, entry.second.pipeline, nullptr);
        }
    }
    for (const Retired& retired : _retiredPipelines) {
        vkDestroyPipeline(_context.device, retired.pipeline, nullptr);
    }
    for (const auto& entry : _layouts) {
        destroyLayout(_context, entry.second);
    }
    for (const RetiredLayout& retired : _retiredLayouts) {
        destroyLayout(_context, retired.layout);
    }
}

void VKPipelineCache::frameStart() {
    if (!_checkedOnce) {
        _checkedOnce = true;
        formatContentCheck();
        stateContentCheck();
        VKTexture::fileNameCheck();   // the file-name rule of the texture lines, five addresses
    }
    _counts.formatLookupsLastFrame = formatLookupsThisFrame;
    _counts.stateNumbersLastFrame = stateNumbersThisFrame;
    formatLookupsThisFrame = 0;
    stateNumbersThisFrame = 0;
    stateTableAsksThisFrame = 0;
    // the build-ahead budget's frame (gpu/BuildAhead.h): this frame's spend starts at nothing, the bucket gets
    // back what is due. One pointer read when the process has no list, one more atomic read when it has one and
    // nothing waits or is handed: the clock is read only for a frame that may build ahead. (The bucket catches up
    // from its own stamp at the next such frame; a command that runs with nothing open, one recorded before a
    // newVisit(), meets the budget as the last such frame left it and its answer is for an unknown ticket.)
    if (buildahead::List* const list = buildahead::list(); list && list->anythingOpen()) {
        list->frameBegan(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    // in this order: what the sweep retires now is stamped with this frame and waits for a later one
    sweepDead();
    destroyRetired();
}

// A key with a number of 0 (its program has none; its state has no content number: no state, or the states' table
// is full), or whose format and content number do not go together (a format with no number: the table's ceiling), is
// looked up in no table: nothing is made or kept for it and its draw is left out, never drawn with another state's
// or another program's pipeline. Never expected.
// (ONE test for a draw's key and a build-ahead's)
static bool keyHasItsNumbers(const PipelineKey& key) {
    return key.stateId != 0 && key.programSerial != 0 && key.pipeline && (key.format != nullptr) == (key.formatId != 0);
}

bool VKPipelineCache::keyKnown(const PipelineKey& key) {
    if (keyHasItsNumbers(key)) {
        return true;
    }
    if (++_counts.keysNotKnown <= LINES_A_KIND) {
        vkutil::logLine("pipeline key not known (program number %llu, state content number %u, format %s, content number %u): the draw is left out",
                        (unsigned long long)key.programSerial, key.stateId, key.format ? "set" : "none", key.formatId);
    }
    return false;
}

static const VKPipelineObject NO_PIPELINE;

const VKPipelineObject& VKPipelineCache::get(const PipelineKey& key) {
    _formatRefusedNow = false;   // says what THIS lookup's make did (the backend asks right after it)
    return keyKnown(key) ? kept(key) : NO_PIPELINE;
}

VKPipelineCache::Drawn VKPipelineCache::forDraw(const PipelineKey& key) {
    static const ProgramLayout NO_LAYOUT;
    Drawn drawn;
    _formatRefusedNow = false;
    if (!keyKnown(key)) {
        drawn.layout = &NO_LAYOUT;
        drawn.object = &NO_PIPELINE;
        return drawn;
    }
    drawn.layout = key.pipeline->getProgram() ? layoutFor(*key.pipeline->getProgram(), key.programSerial) : &NO_LAYOUT;
    drawn.object = drawn.layout->layout != VK_NULL_HANDLE ? &kept(key) : &NO_PIPELINE;
    return drawn;
}

VKPipelineCache::Drawn VKPipelineCache::forBuildAhead(const PipelineKey& key, buildahead::Result& result) {
    static const ProgramLayout NO_LAYOUT;
    ++_counts.buildAheadAsks;
    Drawn none;
    none.layout = &NO_LAYOUT;
    none.object = &NO_PIPELINE;
    _formatRefusedNow = false;
    if (!keyHasItsNumbers(key)) {
        ++_counts.buildAheadRefused;
        result = buildahead::Result::Refused;
        return none;
    }
    const auto found = _pipelines.find(key);
    if (found != _pipelines.end()) {
        // kept already (a failed one too: asked once, as at a draw): no budget, nothing made
        ++_counts.buildAheadFound;
        result = found->second.pipeline != VK_NULL_HANDLE ? buildahead::Result::Found : buildahead::Result::Refused;
        Drawn kept;
        kept.layout = key.pipeline->getProgram() ? layoutFor(*key.pipeline->getProgram(), key.programSerial) : &NO_LAYOUT;
        kept.object = &found->second;
        return kept;
    }
    // a pipeline would be built now: the one place the budget is asked (the process's list holds it)
    buildahead::List* const list = buildahead::list();
    if (list && !list->mayBuild()) {
        ++_counts.buildAheadHeld;
        result = buildahead::Result::HeldForBudget;
        return none;
    }
    const uint32_t builtBefore = _counts.builtAhead;
    const double msBefore = _counts.builtAheadMs;
    _buildingAhead = true;
    const Drawn built = forDraw(key);
    _buildingAhead = false;
    if (_counts.builtAhead != builtBefore) {
        // kept() made one for this ask (a failed make is kept and counted there too): its time goes to the budget
        const double ms = _counts.builtAheadMs - msBefore;
        _counts.slowestBuiltAheadMs = std::max(_counts.slowestBuiltAheadMs, ms);
        if (list) {
            list->built(ms);
        }
    }
    result = (built.object && built.object->pipeline != VK_NULL_HANDLE) ? buildahead::Result::Built : buildahead::Result::Refused;
    return built;
}

// the kept pipeline of a known key: one map find at a draw; made (in line) on the first ask
const VKPipelineObject& VKPipelineCache::kept(const PipelineKey& key) {
    const auto found = _pipelines.find(key);
    if (found != _pipelines.end()) {
        return found->second;
    }
    QElapsedTimer timer;
    timer.start();
    const VKPipelineObject pipeline = make(key);
    if (_formatRefusedNow) {
        return NO_PIPELINE;   // refused at make for its format's content: nothing is kept
    }
    const double ms = timer.nsecsElapsed() / 1.0e6;
    _counts.makingMs += ms;
    _counts.slowestMs = std::max(_counts.slowestMs, ms);
    if (_buildingAhead) {
        // made for a build-ahead ask, not for a draw: counted apart, and 'made after loading' stays the draws' own
        ++_counts.builtAhead;
        _counts.builtAheadMs += ms;
        if (_afterLoading) {
            ++_counts.builtAheadAfterLoading;
        }
    } else if (_afterLoading) {
        // performance's counter: a pipeline made AT A DRAW in a frame after the loading screen has gone
        ++_counts.madeAfterLoading;
        _counts.slowestAfterLoadingMs = std::max(_counts.slowestAfterLoadingMs, ms);
        _counts.newestAfterLoadingNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    ++(pipeline.pipeline != VK_NULL_HANDLE ? _counts.made : _counts.failed);
    countKept(pipeline, +1);
    if (_afterLoading && _lateLinesSaid < LATE_LINES) {
        sayLate(key, pipeline, ms);
    }
    return _pipelines[key] = pipeline;   // a failed one too: asked once
}

// One line for a pipeline made after loading: which pair of shader names, and what in its key made it a new one
// (the pair's count says whether the program was drawn before with another state, format or target). Written where
// the pipeline was just made (a make takes milliseconds; this is one formatted line), never at a draw that finds its
// pipeline, and at most LATE_LINES times in the process's life: a world that keeps making pipelines cannot fill a
// log with them (the count in the diagnostics line goes on). Names as the kept-pipelines line cuts them.
void VKPipelineCache::sayLate(const PipelineKey& key, const VKPipelineObject& pipeline, double ms) {
    ++_lateLinesSaid;
    const bool named = pipeline.namesNumber != 0 && pipeline.namesNumber <= _names.size();
    const uint32_t ofPair = named ? _madeByNames[pipeline.namesNumber - 1] : 0;
    // 12 bytes a format: an extension's format number has ten digits (1000xxxxxx), and a space before it
    char colours[Framebuffer::MAX_NUM_RENDER_BUFFERS * 12 + 12] = "none";
    size_t at = 0;
    for (uint32_t i = 0; i < key.colourCount && i < Framebuffer::MAX_NUM_RENDER_BUFFERS && at + 12 < sizeof(colours); ++i) {
        at += (size_t)snprintf(colours + at, sizeof(colours) - at, i == 0 ? "%d" : " %d", (int)key.colours[i]);
    }
    // from the table's copy of the key's state content (what the pipeline was made from), not the live state
    State::Data values;
    const unsigned long long state = stateValues(key.stateId, values) ? (unsigned long long)State::evalSignature(values).to_ullong() : 0ull;
    // the wall clock at the line (the make ended just before it): milliseconds since 1970, the clock a script's
    // Date.now() and the lab's own "at wall clock" lines read, so a make can be set against a ride's marks
    const long long wallMs = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    vkutil::logLine("pipeline made after loading, line %u of at most %u, at wall clock %lld ms: %s; %s %s in %.1f ms; pipelines of this pair made so far %u; "
                    "key: program number %llu, state content %u, format content %u, primitive %d, colour formats %s, depth format %d, "
                    "samples %d, state fields set 0x%llx",
                    _lateLinesSaid, LATE_LINES, wallMs, named ? _names[pipeline.namesNumber - 1].c_str() : "a pair with no name kept",
                    pipeline.pipeline != VK_NULL_HANDLE ? "made" : "FAILED", _buildingAhead ? "for a build-ahead ask" : "at a draw", ms, ofPair, (unsigned long long)key.programSerial,
                    key.stateId, key.formatId, (int)key.primitive, colours, (int)key.depth, (int)key.samples, state);
}

// The descriptor sets a program's shaders name, read from their SPIR-V: uniform buffers in set 0, textures in set 1
// (a texture buffer among them is a buffer view: the Mac's shader dialect reads the object transforms and the resource
// buffers that way), storage buffers in set 2 (the other dialect's resource buffers).
const ProgramLayout* VKPipelineCache::layoutFor(const Shader& program, uint64_t programNumber) {
    if (programNumber == 0) {
        static const ProgramLayout NOT_KNOWN;   // no number, so nothing is looked up, made or kept for it
        return &NOT_KNOWN;
    }
    const auto found = _layouts.find(programNumber);
    if (found != _layouts.end()) {
        return &found->second;
    }
    ProgramLayout layout;
    buildLayout(program, layout);
    return &(_layouts[programNumber] = layout);
}

// The descriptor set layouts and the pipeline layout for a program, from its two stage shaders' modules. False when
// the device refused one (said).
bool VKPipelineCache::buildLayout(const Shader& program, ProgramLayout& layout) {
    // each binding is named for the stages that really read it (a layer over Metal spends a buffer slot per stage)
    std::vector<VkDescriptorSetLayoutBinding> bindings[3];
    const auto add = [&](uint32_t set, uint32_t number, VkDescriptorType type, VkShaderStageFlags stage) {
        for (auto& binding : bindings[set]) {
            if (binding.binding == number) {
                binding.stageFlags |= stage;
                return false;
            }
        }
        VkDescriptorSetLayoutBinding binding {};
        binding.binding = number;
        binding.descriptorType = type;
        binding.descriptorCount = 1;
        binding.stageFlags = stage;
        bindings[set].push_back(binding);
        return true;
    };
    const VkShaderStageFlags stageOf[2] { VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT };
    for (uint32_t stage = 0; stage < 2 && stage < program.getShaders().size(); ++stage) {
        bool madeNow = false;
        const VKShader* module = program.getShaders()[stage] ? VKShader::sync(_context, *program.getShaders()[stage], madeNow) : nullptr;
        if (!module) {
            continue;
        }
        for (uint32_t number : module->bindings.uniformBuffers) {
            const bool dynamic = keepSets() && number == slot::buffer::CameraTransform;
            if (add(SET_UNIFORM_BUFFERS, number, dynamic ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                    stageOf[stage])) {
                layout.uniformBuffers.push_back(number);
                layout.cameraDynamic = layout.cameraDynamic || dynamic;
            }
        }
        for (const TextureBinding& texture : module->bindings.textures) {
            const VkDescriptorType type = texture.dim == TextureBinding::DIM_BUFFER ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER
                : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            if (add(SET_TEXTURES, texture.binding, type, stageOf[stage])) {
                layout.textures.push_back(texture);
            }
        }
        for (uint32_t number : module->bindings.storageBuffers) {
            const bool dynamic = keepSets() && number == slot::storage::ObjectTransforms;
            if (add(SET_RESOURCE_BUFFERS, number, dynamic ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                    stageOf[stage])) {
                layout.storageBuffers.push_back(number);
                layout.objectsDynamic = layout.objectsDynamic || dynamic;
            }
        }
        layout.unsupported.insert(layout.unsupported.end(), module->bindings.unsupported.begin(), module->bindings.unsupported.end());
    }
    vkutil::setValidationLabel("layout of program " + std::to_string(program.getID()));
    bool ok = true;
    for (uint32_t set = 0; set < 3; ++set) {
        VkDescriptorSetLayoutCreateInfo info { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        info.bindingCount = (uint32_t)bindings[set].size();
        info.pBindings = bindings[set].data();
        ok = ok && vkCreateDescriptorSetLayout(_context.device, &info, nullptr, &layout.sets[set]) == VK_SUCCESS;
    }
    VkPipelineLayoutCreateInfo info { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    info.setLayoutCount = 3;
    info.pSetLayouts = layout.sets;
    ok = ok && vkCreatePipelineLayout(_context.device, &info, nullptr, &layout.layout) == VK_SUCCESS;
    static uint64_t lastSerial = 0;   // drawing thread only, as every layout is built there
    layout.hold = std::make_shared<LayoutHold>();   // (drawing thread: what a job naming this layout counts on)
    layout.serial = ok ? ++lastSerial : 0;   // (a layout that was not made is never bound for: the draw leaves on its null handle)
    if (!ok) {
        vkutil::logLine("pipeline layout not made for program %u", (unsigned)program.getID());
    }
    return ok;
}

// a vertex attribute's format: its scalars as they lie in the buffer
static VkFormat evalVertexFormat(const Element& element) {
    const uint32_t count = element.getScalarCount();
    if (count < 1 || count > 4) {
        return VK_FORMAT_UNDEFINED;
    }
    const bool bgra = element.getSemantic() == BGRA || element.getSemantic() == SBGRA;
    static const VkFormat FLOATS[4] { VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT };
    static const VkFormat HALFS[4] { VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT };
    static const VkFormat INT32S[4] { VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT, VK_FORMAT_R32G32B32A32_SINT };
    static const VkFormat UINT32S[4] { VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT };
    static const VkFormat INT16S[4] { VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16_SINT, VK_FORMAT_R16G16B16A16_SINT };
    static const VkFormat UINT16S[4] { VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16_UINT, VK_FORMAT_R16G16B16A16_UINT };
    static const VkFormat NINT16S[4] { VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM, VK_FORMAT_R16G16B16A16_SNORM };
    static const VkFormat NUINT16S[4] { VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16_UNORM, VK_FORMAT_R16G16B16A16_UNORM };
    static const VkFormat INT8S[4] { VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8_SINT, VK_FORMAT_R8G8B8A8_SINT };
    static const VkFormat UINT8S[4] { VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8B8_UINT, VK_FORMAT_R8G8B8A8_UINT };
    static const VkFormat NINT8S[4] { VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8_SNORM, VK_FORMAT_R8G8B8_SNORM, VK_FORMAT_R8G8B8A8_SNORM };
    static const VkFormat NUINT8S[4] { VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
    switch (element.getType()) {
        case FLOAT: return FLOATS[count - 1];
        case HALF: return HALFS[count - 1];
        case INT32: return INT32S[count - 1];
        case UINT32: return UINT32S[count - 1];
        case INT16: return INT16S[count - 1];
        case UINT16: return UINT16S[count - 1];
        case NINT16: return NINT16S[count - 1];
        case NUINT16: return NUINT16S[count - 1];
        case INT8: return INT8S[count - 1];
        case UINT8: return UINT8S[count - 1];
        case NINT8: return NINT8S[count - 1];
        case NUINT8: return (bgra && count == 4) ? VK_FORMAT_B8G8R8A8_UNORM : NUINT8S[count - 1];
        case NINT2_10_10_10: return VK_FORMAT_A2B10G10R10_SNORM_PACK32;
        case NUINT2: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        default: return VK_FORMAT_UNDEFINED;
    }
}

static VkBlendFactor evalBlendFactor(State::BlendArg arg) {
    switch (arg) {
        case State::ZERO: return VK_BLEND_FACTOR_ZERO;
        case State::ONE: return VK_BLEND_FACTOR_ONE;
        case State::SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
        case State::INV_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case State::SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
        case State::INV_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case State::DEST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
        case State::INV_DEST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case State::DEST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
        case State::INV_DEST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case State::SRC_ALPHA_SAT: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case State::FACTOR_COLOR: return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case State::INV_FACTOR_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case State::FACTOR_ALPHA: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case State::INV_FACTOR_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: return VK_BLEND_FACTOR_ONE;
    }
}

// The gpu library's stencil operations, comparison functions and blend operations are cast straight to Vulkan's:
// these lines hold the two lists against each other, value by value, so a reordered enum does not compile.
static_assert((int)State::STENCIL_OP_KEEP == (int)VK_STENCIL_OP_KEEP && (int)State::STENCIL_OP_ZERO == (int)VK_STENCIL_OP_ZERO
              && (int)State::STENCIL_OP_REPLACE == (int)VK_STENCIL_OP_REPLACE
              && (int)State::STENCIL_OP_INCR_SAT == (int)VK_STENCIL_OP_INCREMENT_AND_CLAMP
              && (int)State::STENCIL_OP_DECR_SAT == (int)VK_STENCIL_OP_DECREMENT_AND_CLAMP
              && (int)State::STENCIL_OP_INVERT == (int)VK_STENCIL_OP_INVERT
              && (int)State::STENCIL_OP_INCR == (int)VK_STENCIL_OP_INCREMENT_AND_WRAP
              && (int)State::STENCIL_OP_DECR == (int)VK_STENCIL_OP_DECREMENT_AND_WRAP && (int)State::NUM_STENCIL_OPS == 8,
              "gpu::State::StencilOp is cast to VkStencilOp");
static_assert((int)NEVER == (int)VK_COMPARE_OP_NEVER && (int)LESS == (int)VK_COMPARE_OP_LESS && (int)EQUAL == (int)VK_COMPARE_OP_EQUAL
              && (int)LESS_EQUAL == (int)VK_COMPARE_OP_LESS_OR_EQUAL && (int)GREATER == (int)VK_COMPARE_OP_GREATER
              && (int)NOT_EQUAL == (int)VK_COMPARE_OP_NOT_EQUAL && (int)GREATER_EQUAL == (int)VK_COMPARE_OP_GREATER_OR_EQUAL
              && (int)ALWAYS == (int)VK_COMPARE_OP_ALWAYS && (int)NUM_COMPARISON_FUNCS == 8,
              "gpu::ComparisonFunction is cast to VkCompareOp");
static_assert((int)State::BLEND_OP_ADD == (int)VK_BLEND_OP_ADD && (int)State::BLEND_OP_SUBTRACT == (int)VK_BLEND_OP_SUBTRACT
              && (int)State::BLEND_OP_REV_SUBTRACT == (int)VK_BLEND_OP_REVERSE_SUBTRACT && (int)State::BLEND_OP_MIN == (int)VK_BLEND_OP_MIN
              && (int)State::BLEND_OP_MAX == (int)VK_BLEND_OP_MAX && (int)State::NUM_BLEND_OPS == 5,
              "gpu::State::BlendOp is cast to VkBlendOp");
static_assert((int)State::WRITE_RED == (int)VK_COLOR_COMPONENT_R_BIT && (int)State::WRITE_GREEN == (int)VK_COLOR_COMPONENT_G_BIT
              && (int)State::WRITE_BLUE == (int)VK_COLOR_COMPONENT_B_BIT && (int)State::WRITE_ALPHA == (int)VK_COLOR_COMPONENT_A_BIT,
              "gpu::State::ColorMask is cast to VkColorComponentFlags");

static VkStencilOpState evalStencil(const State::StencilTest& test, uint8 writeMask) {
    VkStencilOpState state {};
    // the gpu library's stencil operations and comparison functions are in Vulkan's order
    state.failOp = (VkStencilOp)test.getFailOp();
    state.passOp = (VkStencilOp)test.getPassOp();
    state.depthFailOp = (VkStencilOp)test.getDepthFailOp();
    state.compareOp = (VkCompareOp)test.getFunction();
    state.compareMask = test.getReadMask();
    state.writeMask = writeMask;
    state.reference = (uint8_t)test.getReference();
    return state;
}

// the same bytes read as the kind of number the shader asks for (an integer input must get an integer format of its sign)
static VkFormat matchKind(VkFormat format, NumberKind kind) {
    if (kind == NumberKind::SIGNED) {
        switch (format) {
            case VK_FORMAT_R8_UINT: return VK_FORMAT_R8_SINT;
            case VK_FORMAT_R8G8_UINT: return VK_FORMAT_R8G8_SINT;
            case VK_FORMAT_R8G8B8_UINT: return VK_FORMAT_R8G8B8_SINT;
            case VK_FORMAT_R8G8B8A8_UINT: return VK_FORMAT_R8G8B8A8_SINT;
            case VK_FORMAT_R16_UINT: return VK_FORMAT_R16_SINT;
            case VK_FORMAT_R16G16_UINT: return VK_FORMAT_R16G16_SINT;
            case VK_FORMAT_R16G16B16_UINT: return VK_FORMAT_R16G16B16_SINT;
            case VK_FORMAT_R16G16B16A16_UINT: return VK_FORMAT_R16G16B16A16_SINT;
            case VK_FORMAT_R32_UINT: return VK_FORMAT_R32_SINT;
            case VK_FORMAT_R32G32_UINT: return VK_FORMAT_R32G32_SINT;
            case VK_FORMAT_R32G32B32_UINT: return VK_FORMAT_R32G32B32_SINT;
            case VK_FORMAT_R32G32B32A32_UINT: return VK_FORMAT_R32G32B32A32_SINT;
            default: break;
        }
    }
    return format;
}

// every format evalVertexFormat can answer with (its twelve tables of four, and the three it names alone)
const VkFormat VertexFormatsTaken::LIST[VertexFormatsTaken::COUNT] {
    VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
    VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT,
    VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT, VK_FORMAT_R32G32B32A32_SINT,
    VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT,
    VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16_SINT, VK_FORMAT_R16G16B16A16_SINT,
    VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16_UINT, VK_FORMAT_R16G16B16A16_UINT,
    VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM, VK_FORMAT_R16G16B16A16_SNORM,
    VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16_UNORM, VK_FORMAT_R16G16B16A16_UNORM,
    VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8_SINT, VK_FORMAT_R8G8B8A8_SINT,
    VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8B8_UINT, VK_FORMAT_R8G8B8A8_UINT,
    VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8_SNORM, VK_FORMAT_R8G8B8_SNORM, VK_FORMAT_R8G8B8A8_SNORM,
    VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
    VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_A2B10G10R10_SNORM_PACK32, VK_FORMAT_A2B10G10R10_UNORM_PACK32,
};
static_assert(VertexFormatsTaken::COUNT <= 64, "a bit a format");

bool VertexFormatsTaken::takes(VkFormat format) const {
    for (uint32_t index = 0; index < COUNT; ++index) {
        if (LIST[index] == format) {
            return ((bits >> index) & 1u) != 0;
        }
    }
    return false;   // not a format of ours: never taken
}

VertexFormatsTaken VertexFormatsTaken::ofDevice(const vkutil::Context& context) {
    VertexFormatsTaken taken;
    for (uint32_t index = 0; index < COUNT; ++index) {
        if (context.formatAnswer(LIST[index]).buffer & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) {
            taken.bits |= (uint64_t)1 << index;
        }
    }
    return taken;
}

// what kind of number a shader reads from a vertex format: signed or unsigned integers as they are, everything else
// (floats, halves, normalized and packed formats) as floats
static NumberKind kindOfVertexFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_SINT: case VK_FORMAT_R8G8_SINT: case VK_FORMAT_R8G8B8_SINT: case VK_FORMAT_R8G8B8A8_SINT:
        case VK_FORMAT_R16_SINT: case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16B16_SINT: case VK_FORMAT_R16G16B16A16_SINT:
        case VK_FORMAT_R32_SINT: case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R32G32B32_SINT: case VK_FORMAT_R32G32B32A32_SINT:
            return NumberKind::SIGNED;
        case VK_FORMAT_R8_UINT: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8B8_UINT: case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R16_UINT: case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16B16_UINT: case VK_FORMAT_R16G16B16A16_UINT:
        case VK_FORMAT_R32_UINT: case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32B32_UINT: case VK_FORMAT_R32G32B32A32_UINT:
            return NumberKind::UNSIGNED;
        default:
            return NumberKind::FLOAT;
    }
}

VertexFeedAnswer gpu::vk::vertexFeedFor(bool fed, const Element& element, NumberKind kind, const VertexFormatsTaken& taken) {
    VertexFeedAnswer answer;
    if (!fed) {
        return answer;   // the constants: OpenGL's rule for an input the format does not feed
    }
    // the same bytes read as a signed integer when the shader's input is signed (matchKind): the one conversion
    const VkFormat format = matchKind(evalVertexFormat(element), kind);
    if (format == VK_FORMAT_UNDEFINED) {
        answer.feed = VertexFeed::REFUSED_ELEMENT;
    } else if (!taken.takes(format)) {
        answer.feed = VertexFeed::REFUSED_BY_DEVICE;
        answer.format = format;
    } else if (kind != NumberKind::NONE && kindOfVertexFormat(format) != kind) {
        // a float input fed integer data, an integer input fed float or normalized data, an unsigned input fed signed
        answer.feed = VertexFeed::REFUSED_KIND;
        answer.format = format;
    } else {
        answer.feed = VertexFeed::FORMAT;
        answer.format = format;
    }
    return answer;
}

void PipelineJob::link() {
    vertexInput.vertexBindingDescriptionCount = (uint32_t)bindings.size();
    vertexInput.pVertexBindingDescriptions = bindings.data();
    vertexInput.vertexAttributeDescriptionCount = (uint32_t)attributes.size();
    vertexInput.pVertexAttributeDescriptions = attributes.data();
    multisample.pSampleMask = &sampleMask;
    colourBlend.attachmentCount = (uint32_t)blendAttachments.size();
    colourBlend.pAttachments = blendAttachments.data();
    dynamic.dynamicStateCount = 3;
    dynamic.pDynamicStates = dynamics;
    rendering.pColorAttachmentFormats = colours;
    info.pNext = &rendering;
    info.pStages = stages;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depthStencil;
    info.pColorBlendState = &colourBlend;
    info.pDynamicState = &dynamic;
}

void PipelineJob::run() {
    if (cancelled.load()) {
        return;   // let go before it ran: nothing is made (result stays VK_NOT_READY)
    }
    const auto start = std::chrono::steady_clock::now();
    result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (result != VK_SUCCESS) {
        pipeline = VK_NULL_HANDLE;
    }
}

VkPipeline PipelineJob::take() {
    const VkPipeline made = pipeline;
    pipeline = VK_NULL_HANDLE;
    return made;
}

PipelineJob::~PipelineJob() {
    // made and never taken (left to the process when the device was seen lost: VKLive.h)
    if (pipeline != VK_NULL_HANDLE && !deviceIsLost()) {
        vkDestroyPipeline(device, pipeline, nullptr);
    }
}

void VKPipelineCache::retire(const VKPipelineObject& object) {
    if (object.pipeline == VK_NULL_HANDLE) {
        return;
    }
    // not destroyed here (a frame recorded earlier may still name it): destroyRetired does it at a later frame's
    // start, once the frames that could name it are done
    _retiredPipelines.push_back(Retired { object.pipeline, frameNumber() });
    ++_counts.retiredEver;
    _counts.retiredMostWaiting = std::max(_counts.retiredMostWaiting, _retiredPipelines.size());
}

VKPipelineObject VKPipelineCache::make(const PipelineKey& key) {
    VKPipelineObject object;
    if ((key.format ? formatContentId(*key.format) : 0) != key.formatId) {
        // Once, at make: the format this pipeline would be built from must have the content the key names (a format
        // changed in place while it was the bound one would not). Else no pipeline is made for the key and this draw
        // is left out. Counted on its own, and NOT kept by the caller: a kept refusal would leave out, for good,
        // every draw whose format really has the content the key names. takeFormatRefusal tells the backend.
        _formatRefusedNow = true;
        if (++_counts.refusedAtMake <= LINES_A_KIND) {
            vkutil::logLine("pipeline refused at make: the vertex format's content is not the one its key names (content number "
                            "%u in the key): no pipeline is made or kept for it, the content is read again", key.formatId);
        }
        return object;
    }
    // Of the draw's gpu::Pipeline only its PROGRAM is read (fixed when the Pipeline was made; its number is the
    // key's programSerial, taken from this same object where it was set). The render state is NEVER read from the
    // live gpu::State: `state` is the table's COPY of the content the key names (stateId), so the pipeline made is
    // the key's content whatever was done to the state object since its number was taken, on whichever thread.
    const ShaderPointer& program = key.pipeline->getProgram();
    State::Data stateCopy;
    if (!program || !stateValues(key.stateId, stateCopy) || program->getShaders().size() <= Shader::PIXEL) {
        return object;
    }
    const State::Data* const state = &stateCopy;
    const ShaderPointer& vertexShader = program->getShaders()[Shader::VERTEX];
    const ShaderPointer& pixelShader = program->getShaders()[Shader::PIXEL];
    bool madeNow = false;
    const VKShader* vertexModule = vertexShader ? VKShader::sync(_context, *vertexShader, madeNow) : nullptr;
    const VKShader* pixelModule = pixelShader ? VKShader::sync(_context, *pixelShader, madeNow) : nullptr;
    const ProgramLayout* layout = layoutFor(*program, key.programSerial);
    if (!vertexModule || !pixelModule || !vertexModule->hold || !pixelModule->hold || layout->layout == VK_NULL_HANDLE) {
        return object;
    }
    // the shaders' names in the build, for the lines (at most 96 bytes of each are ever printed)
    const std::string& vertexName = vertexShader->getSource().name;
    const std::string& pixelName = pixelShader->getSource().name;
    // A module that names a binding its layout does not declare: the pipeline is NOT made (so never bound, and every
    // draw with it is left out and counted). For every program.
    {
        std::string lacking;
        const bool vertexCovered = layoutCovers(*layout, vertexModule->bindings, lacking);
        const bool pixelCovered = layoutCovers(*layout, pixelModule->bindings, lacking);
        if (!vertexCovered || !pixelCovered) {
            if (++_counts.refusedByLayout <= LINES_A_KIND) {
                vkutil::logLine("pipeline REFUSED (not made, never bound): %.96s + %.96s: its layout lacks %.400s", vertexName.c_str(),
                                pixelName.c_str(), lacking.c_str());
            }
            return object;
        }
    }
    object.layout = layout->layout;

    // Everything the create call reads is put in a job that owns it (PipelineJob in the header); the call itself is
    // the job's run(), in line here.
    PipelineJob job;
    job.device = _context.device;
    job.modules[0] = vertexModule->hold;
    job.modules[1] = pixelModule->hold;
    job.vertexName = vertexName;
    job.pixelName = pixelName;
    VkPipelineShaderStageCreateInfo* const stages = job.stages;
    stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexModule->module;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = pixelModule->module;
    stages[0].pName = stages[1].pName = "main";

    // The vertex layout: each input the vertex shader reads comes from the format's attribute at that slot; the draw
    // call info from its own per-instance buffer; an input the format does not feed from the constants (OpenGL's
    // current attribute values). Which inputs: the build's reflection, in its order (every module is the build's).
    std::vector<VkVertexInputAttributeDescription>& attributes = job.attributes;
    std::vector<VkVertexInputBindingDescription>& bindings = job.bindings;
    const auto newBinding = [&](uint32_t stride, VkVertexInputRate rate) {
        bindings.push_back({ (uint32_t)bindings.size(), stride, rate });
        return (int8_t)(bindings.size() - 1);
    };
    const Shader::Reflection vertexReflection = vertexShader->getReflection(dialectInUse(), shader::Variant::Mono);
    bool declaredAt[MAX_INPUT_LOCATIONS] {};
    for (const auto& input : vertexReflection.inputs) {
        if (input.second < 0 || input.second >= (int32_t)MAX_INPUT_LOCATIONS) {
            continue;
        }
        const uint32_t location = (uint32_t)input.second;
        declaredAt[location] = true;
        const NumberKind kind = vertexModule->inputKinds[location];
        VkVertexInputAttributeDescription attribute {};
        attribute.location = location;
        if (location == Stream::DRAW_CALL_INFO) {
            if (object.drawCallInfoBinding < 0) {
                object.drawCallInfoBinding = newBinding(2 * sizeof(int16_t), VK_VERTEX_INPUT_RATE_INSTANCE);
            }
            attribute.binding = (uint32_t)object.drawCallInfoBinding;
            attribute.format = kind == NumberKind::UNSIGNED ? VK_FORMAT_R16G16_UINT : VK_FORMAT_R16G16_SINT;
            attributes.push_back(attribute);
            continue;
        }
        const Stream::Attribute* fed = nullptr;
        if (key.format) {
            const auto found = key.format->getAttributes().find((Stream::Slot)location);
            if (found != key.format->getAttributes().end()) {
                if (found->second._channel >= VKPipelineObject::MAX_CHANNELS) {
                    // fed from a channel past the backend's table: data that cannot be bound. A refusal like the
                    // three below (the pipeline is NOT made), never the constants in the data's place. Never expected.
                    if (++_counts.refusedByVertexFormat <= LINES_A_KIND) {
                        vkutil::logLine("pipeline REFUSED for a vertex input (not made): %.96s + %.96s: input %u is fed from channel %u, "
                                        "past the %u the backend binds", vertexName.c_str(), pixelName.c_str(), location,
                                        (unsigned)found->second._channel, (unsigned)VKPipelineObject::MAX_CHANNELS);
                    }
                    return object;
                }
                fed = &found->second;
            }
        }
        const VertexFeedAnswer feed = vertexFeedFor(fed != nullptr, fed ? fed->_element : Element(), kind, _vertexFormats);
        if (feed.refused()) {
            // ONE refusal for the three cases with no good answer (an element with no Vulkan format, a format the
            // device does not take for vertex input, data of another kind than the input reads): the pipeline is
            // NOT made. Never a conversion, never the constants in the data's place. Never expected.
            if (++_counts.refusedByVertexFormat <= LINES_A_KIND) {
                vkutil::logLine("pipeline REFUSED for a vertex input (not made): %.96s + %.96s: input %u, case %d, element type %d "
                                "count %d, VkFormat %d, the input's kind %d", vertexName.c_str(), pixelName.c_str(), location,
                                (int)feed.feed, (int)fed->_element.getType(), (int)fed->_element.getScalarCount(), (int)feed.format, (int)kind);
            }
            return object;
        }
        if (feed.feed == VertexFeed::FORMAT) {
            int8_t& binding = object.channelBinding[fed->_channel];
            if (binding < 0) {
                binding = newBinding(key.strides[fed->_channel],
                                     fed->_frequency == Stream::PER_INSTANCE ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX);
            }
            attribute.binding = (uint32_t)binding;
            attribute.format = feed.format;
            attribute.offset = (uint32_t)fed->_offset;
        } else {
            // the constants: one buffer, sixteen float values then sixteen integer ones, every vertex reading the same
            if (object.defaultsBinding < 0) {
                object.defaultsBinding = newBinding(0, VK_VERTEX_INPUT_RATE_VERTEX);
            }
            const bool isFloat = kind == NumberKind::FLOAT || kind == NumberKind::NONE;
            attribute.binding = (uint32_t)object.defaultsBinding;
            attribute.format = isFloat ? VK_FORMAT_R32G32B32A32_SFLOAT
                : kind == NumberKind::SIGNED ? VK_FORMAT_R32G32B32A32_SINT : VK_FORMAT_R32G32B32A32_UINT;
            attribute.offset = (location + (isFloat ? 0 : MAX_INPUT_LOCATIONS)) * 4 * sizeof(float);
        }
        attributes.push_back(attribute);
    }
    // The module reads an input the reflection does not list: no attribute was declared for it above, so the shader
    // would read an input Vulkan was never told about. The pipeline is NOT made. For a shader from the build the
    // module and the reflection come from one compile, so this is never expected.
    for (uint32_t location = 0; location < MAX_INPUT_LOCATIONS; ++location) {
        if (vertexModule->inputKinds[location] != NumberKind::NONE && !declaredAt[location]) {
            if (++_counts.refusedByModuleInput <= LINES_A_KIND) {
                vkutil::logLine("pipeline REFUSED (not made): %.96s: the module reads input %u, which its reflection does not list",
                                vertexName.c_str(), location);
            }
            return object;
        }
    }

    switch (key.primitive) {
        case POINTS: job.assembly.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST; break;
        case LINES: job.assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; break;
        case LINE_STRIP: job.assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
        case TRIANGLES: job.assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; break;
        case TRIANGLE_STRIP: job.assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; break;
        default: return object;   // triangle fans: not on every device (none of Apple's)
    }

    job.viewport.viewportCount = 1;
    job.viewport.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo& raster = job.raster;
    raster.depthClampEnable = state->flags.depthClampEnable && _context.features.depthClamp;
    raster.polygonMode = (state->fillMode == State::FILL_LINE && _context.features.fillModeNonSolid) ? VK_POLYGON_MODE_LINE
        : (state->fillMode == State::FILL_POINT && _context.features.fillModeNonSolid) ? VK_POLYGON_MODE_POINT : VK_POLYGON_MODE_FILL;
    raster.cullMode = state->cullMode == State::CULL_FRONT ? VK_CULL_MODE_FRONT_BIT
        : state->cullMode == State::CULL_BACK ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    // rows are kept as OpenGL keeps them, which turns a triangle's winding over in Vulkan's eyes: the other one is front
    raster.frontFace = state->flags.frontFaceClockwise ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    raster.depthBiasEnable = state->depthBias != 0.0f || state->depthBiasSlopeScale != 0.0f;
    raster.depthBiasConstantFactor = state->depthBias;
    raster.depthBiasSlopeFactor = state->depthBiasSlopeScale;
    raster.lineWidth = 1.0f;

    job.sampleMask = state->sampleMask;
    job.multisample.rasterizationSamples = key.samples;
    job.multisample.alphaToCoverageEnable = state->flags.alphaToCoverageEnable;

    VkPipelineDepthStencilStateCreateInfo& depthStencil = job.depthStencil;
    depthStencil.depthTestEnable = state->depthTest.isEnabled();
    depthStencil.depthWriteEnable = state->depthTest.isEnabled() && state->depthTest.getWriteMask() != 0;
    depthStencil.depthCompareOp = (VkCompareOp)state->depthTest.getFunction();
    depthStencil.stencilTestEnable = state->stencilActivation.isEnabled();
    depthStencil.front = evalStencil(state->stencilTestFront, state->stencilActivation.getWriteMaskFront());
    depthStencil.back = evalStencil(state->stencilTestBack, state->stencilActivation.getWriteMaskBack());

    const State::BlendFunction& blend = state->blendFunction;
    VkPipelineColorBlendAttachmentState blendAttachment {};
    blendAttachment.blendEnable = blend.isEnabled();
    blendAttachment.srcColorBlendFactor = evalBlendFactor(blend.getSourceColor());
    blendAttachment.dstColorBlendFactor = evalBlendFactor(blend.getDestinationColor());
    blendAttachment.colorBlendOp = (VkBlendOp)blend.getOperationColor();   // the same order
    blendAttachment.srcAlphaBlendFactor = evalBlendFactor(blend.getSourceAlpha());
    blendAttachment.dstAlphaBlendFactor = evalBlendFactor(blend.getDestinationAlpha());
    blendAttachment.alphaBlendOp = (VkBlendOp)blend.getOperationAlpha();
    blendAttachment.colorWriteMask = (VkColorComponentFlags)state->colorWriteMask;   // the same bits
    job.blendAttachments.assign(key.colourCount, blendAttachment);

    memcpy(job.colours, key.colours, sizeof(job.colours));
    job.rendering.colorAttachmentCount = key.colourCount;
    job.rendering.depthAttachmentFormat = key.depth;
    job.rendering.stencilAttachmentFormat = (evalAspect(key.depth) & VK_IMAGE_ASPECT_STENCIL_BIT) ? key.depth : VK_FORMAT_UNDEFINED;

    job.info.stageCount = 2;
    job.info.layout = layout->layout;
    job.layoutHold = layout->hold;   // rule 2 of a dead program's layout: not destroyed while this job lives
    object.namesNumber = namesNumber(job.vertexName, job.pixelName);
    job.link();
    job.label = "pipeline " + job.vertexName.substr(0, 96) + " + " + job.pixelName.substr(0, 96);
    vkutil::setValidationLabel(job.label);
    job.run();
    const VkResult result = job.result;
    object.pipeline = job.take();
    if (result != VK_SUCCESS) {
        vkutil::logLine("pipeline not made: vkCreateGraphicsPipelines = %d for program %u (%.96s + %.96s)", (int)result,
                        (unsigned)program->getID(), vertexName.c_str(), pixelName.c_str());
        object.pipeline = VK_NULL_HANDLE;
    }
    return object;
}
