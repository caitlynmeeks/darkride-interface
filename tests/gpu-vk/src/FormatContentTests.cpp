//
//  FormatContentTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-26.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "FormatContentTests.h"

#include <cstring>
#include <memory>
#include <vector>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>

#include <gpu/Format.h>
#include <gpu/Stream.h>
#include <gpu/vk/VKPipeline.h>

QTEST_GUILESS_MAIN(FormatContentTests)

using namespace gpu;
using namespace gpu::vk;

namespace {

using Origin = Stream::Format::Origin;
using Answer = FormatContentTable::Answer;

// a two-word content of its own for each n (the words a one-attribute format would give)
std::vector<uint64_t> contentNumbered(uint64_t n) {
    return { n, 1000 + n };
}

uint32_t ask(FormatContentTable& table, const std::vector<uint64_t>& words, Origin origin, Answer& answer) {
    return table.numberOf(words.data(), (uint32_t)words.size(), origin, answer);
}

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/gpu-vk/src/FormatContentTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    return (there && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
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

}

void FormatContentTests::testTheProcessCeilings() {
    // the process's table: 4,096 places, at most 1,024 of them for layouts first met in a mesh's own attribute list;
    // the engine's code and the models (at most 192 layouts, model-baker MeshVertexLayout.h) keep the rest
    QCOMPARE(VKPipelineCache::MAX_FORMAT_CONTENTS, 4096u);
    QCOMPARE(VKPipelineCache::MAX_FORMAT_CONTENTS_FROM_MESHES, 1024u);
    QVERIFY(VKPipelineCache::MAX_FORMAT_CONTENTS - VKPipelineCache::MAX_FORMAT_CONTENTS_FROM_MESHES >= 3072u);
    QCOMPARE(VKPipelineCache::MAX_FORMAT_CONTENT_WORDS, 128u);
}

void FormatContentTests::testTheMeshesShareEndsAtItsCeilingAndTheRestStillNumbers() {
    FormatContentTable table(VKPipelineCache::MAX_FORMAT_CONTENTS, VKPipelineCache::MAX_FORMAT_CONTENTS_FROM_MESHES,
                             VKPipelineCache::MAX_FORMAT_CONTENT_WORDS);
    Answer answer = Answer::Numbered;
    for (uint32_t n = 1; n <= 1024; ++n) {
        QCOMPARE(ask(table, contentNumbered(n), Origin::MeshAttributes, answer), n);
        QVERIFY(answer == Answer::Numbered);
    }
    QCOMPARE(table.knownFromMeshes(), 1024u);
    // the 1,025th new layout from a mesh: no number, and the answer says why
    QCOMPARE(ask(table, contentNumbered(1025), Origin::MeshAttributes, answer), 0u);
    QVERIFY(answer == Answer::FromMeshesFull);
    // asked again: still none, nothing kept for it
    QCOMPARE(ask(table, contentNumbered(1025), Origin::MeshAttributes, answer), 0u);
    QCOMPARE(table.known(), 1024u);
    // a NEW layout from the engine's code (or a model) still gets its number
    QCOMPARE(ask(table, contentNumbered(5000), Origin::Code, answer), 1025u);
    QVERIFY(answer == Answer::Numbered);
    // the refused mesh layout, met in a format from code: it has room there
    QCOMPARE(ask(table, contentNumbered(1025), Origin::Code, answer), 1026u);
    QVERIFY(answer == Answer::Numbered);
    QCOMPARE(table.known(), 1026u);
    QCOMPARE(table.knownFromMeshes(), 1024u);
}

void FormatContentTests::testOneLayoutIsOneNumberWhicheverOriginAsks() {
    FormatContentTable table(16, 8, 128);
    Answer answer = Answer::Numbered;
    // first met in code, then asked by a mesh's format: one number, and the meshes' share is not used
    const uint32_t fromCode = ask(table, contentNumbered(1), Origin::Code, answer);
    QVERIFY(fromCode != 0 && answer == Answer::Numbered);
    QCOMPARE(ask(table, contentNumbered(1), Origin::MeshAttributes, answer), fromCode);
    QVERIFY(answer == Answer::Found);
    QCOMPARE(table.knownFromMeshes(), 0u);
    // first met in a mesh's format, then asked from code: one number, counted once in the share
    const uint32_t fromMesh = ask(table, contentNumbered(2), Origin::MeshAttributes, answer);
    QVERIFY(fromMesh != 0 && fromMesh != fromCode && answer == Answer::Numbered);
    QCOMPARE(ask(table, contentNumbered(2), Origin::Code, answer), fromMesh);
    QVERIFY(answer == Answer::Found);
    QCOMPARE(ask(table, contentNumbered(2), Origin::MeshAttributes, answer), fromMesh);
    QCOMPARE(table.knownFromMeshes(), 1u);
    QCOMPARE(table.known(), 2u);
}

void FormatContentTests::testAKnownLayoutIsFoundAfterTheMeshesShareIsUsed() {
    FormatContentTable table(16, 2, 128);
    Answer answer = Answer::Numbered;
    const uint32_t known = ask(table, contentNumbered(1), Origin::Code, answer);
    const uint32_t first = ask(table, contentNumbered(2), Origin::MeshAttributes, answer);
    const uint32_t second = ask(table, contentNumbered(3), Origin::MeshAttributes, answer);
    QVERIFY(known != 0 && first != 0 && second != 0);
    QCOMPARE(ask(table, contentNumbered(4), Origin::MeshAttributes, answer), 0u);
    QVERIFY(answer == Answer::FromMeshesFull);
    // with the share used, a mesh's format with a layout the table holds is drawn as before
    QCOMPARE(ask(table, contentNumbered(1), Origin::MeshAttributes, answer), known);
    QCOMPARE(ask(table, contentNumbered(2), Origin::MeshAttributes, answer), first);
    QVERIFY(answer == Answer::Found);
}

void FormatContentTests::testTheWholeTableAtItsCeiling() {
    FormatContentTable table(8, 4, 128);
    Answer answer = Answer::Numbered;
    for (uint64_t n = 1; n <= 4; ++n) {
        QVERIFY(ask(table, contentNumbered(n), Origin::MeshAttributes, answer) != 0);
    }
    for (uint64_t n = 5; n <= 8; ++n) {
        QVERIFY(ask(table, contentNumbered(n), Origin::Code, answer) != 0);
    }
    QCOMPARE(table.known(), 8u);
    QCOMPARE(ask(table, contentNumbered(9), Origin::Code, answer), 0u);
    QVERIFY(answer == Answer::Full);
    QCOMPARE(ask(table, contentNumbered(10), Origin::MeshAttributes, answer), 0u);
    QVERIFY(answer == Answer::Full);
    // full, the held contents are still found, never another number
    QCOMPARE(ask(table, contentNumbered(3), Origin::Code, answer), 3u);
    QCOMPARE(ask(table, contentNumbered(8), Origin::MeshAttributes, answer), 8u);
}

void FormatContentTests::testAContentTooLongGetsNoNumber() {
    FormatContentTable table(16, 8, 128);
    Answer answer = Answer::Numbered;
    const std::vector<uint64_t> longest(128, 7);
    const std::vector<uint64_t> tooLong(130, 7);
    QVERIFY(ask(table, longest, Origin::Code, answer) != 0);
    QCOMPARE(ask(table, tooLong, Origin::Code, answer), 0u);
    QVERIFY(answer == Answer::TooLong);
    QCOMPARE(table.known(), 1u);
}

void FormatContentTests::testAFormatIsMadeFromCodeUnlessSaidOtherwise() {
    QVERIFY(Stream::Format().origin() == Origin::Code);
    QVERIFY(std::make_shared<Stream::Format>()->origin() == Origin::Code);
    QVERIFY(Stream::Format(Origin::MeshAttributes).origin() == Origin::MeshAttributes);
    // a change of the attributes keeps the origin
    Stream::Format changed(Origin::MeshAttributes);
    changed.setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
    changed.setAttribute(Stream::TEXCOORD0, 1, Element(VEC2, FLOAT, UV), 0);
    QVERIFY(changed.origin() == Origin::MeshAttributes);

    // the origin is the generation word's top bit and no member of its own: a format made without an origin starts
    // at the generation every format began at before there was an origin, and each change moves the generation and
    // leaves the origin, for both origins
    Stream::Format plain;
    QCOMPARE(plain.contentGeneration(), 1u);
    Stream::Format fromMesh(Origin::MeshAttributes);
    QCOMPARE(fromMesh.contentGeneration(), 0x80000001u);
    uint32_t plainBefore = plain.contentGeneration();
    uint32_t meshBefore = fromMesh.contentGeneration();
    for (int change = 0; change < 1000; change++) {
        plain.setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), (Offset)change);
        fromMesh.setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), (Offset)change);
        QVERIFY(plain.contentGeneration() != plainBefore);
        QVERIFY(fromMesh.contentGeneration() != meshBefore);
        QVERIFY(plain.origin() == Origin::Code);
        QVERIFY(fromMesh.origin() == Origin::MeshAttributes);
        plainBefore = plain.contentGeneration();
        meshBefore = fromMesh.contentGeneration();
    }
}

void FormatContentTests::testTheWalkLeavesTheOriginOut() {
    Stream::Format fromCode;
    Stream::Format fromMesh(Origin::MeshAttributes);
    for (Stream::Format* format : { &fromCode, &fromMesh }) {
        format->setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
        format->setAttribute(Stream::NORMAL, 1, Element(VEC3, FLOAT, XYZ), 0);
        format->setAttribute(Stream::TEXCOORD0, 2, Element(VEC2, FLOAT, UV), 0);
    }
    VKPipelineCache::FormatContent a, b;
    VKPipelineCache::walkFormat(fromCode, a);
    VKPipelineCache::walkFormat(fromMesh, b);
    QCOMPARE(a.count, 6u);
    QCOMPARE(b.count, a.count);
    QCOMPARE(b.channels, a.channels);
    QCOMPARE(a.channels, 7u);
    QVERIFY(std::memcmp(a.words, b.words, a.count * sizeof(uint64_t)) == 0);
}

void FormatContentTests::testAMeshFormatMadeAgainAndAgainCountsEachNewLayout() {
    // a drawn mesh a script keeps changing: graphics::Mesh::evalVertexFormat makes a NEW format, from its attribute
    // list, at every change (Geometry.cpp). Each new layout is one place of the meshes' share; a layout met again is
    // found; a format from code with one of those layouts gets the same number
    FormatContentTable table(VKPipelineCache::MAX_FORMAT_CONTENTS, 8, VKPipelineCache::MAX_FORMAT_CONTENT_WORDS);
    Answer answer = Answer::Numbered;
    std::vector<uint32_t> numbers;
    for (uint32_t change = 0; change < 8; ++change) {
        auto format = std::make_shared<Stream::Format>(Origin::MeshAttributes);
        format->setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
        format->setAttribute(Stream::TEXCOORD0, 1, Element(VEC2, FLOAT, UV), change * 8);
        VKPipelineCache::FormatContent content;
        VKPipelineCache::walkFormat(*format, content);
        numbers.push_back(table.numberOf(content.words, content.count, format->origin(), answer));
        QVERIFY(numbers.back() != 0 && answer == Answer::Numbered);
        QCOMPARE(table.knownFromMeshes(), change + 1);
    }
    // the ninth change, a layout not seen before: the share is used
    Stream::Format ninth(Origin::MeshAttributes);
    ninth.setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
    ninth.setAttribute(Stream::TEXCOORD0, 1, Element(VEC2, FLOAT, UV), 8 * 8);
    VKPipelineCache::FormatContent content;
    VKPipelineCache::walkFormat(ninth, content);
    QCOMPARE(table.numberOf(content.words, content.count, ninth.origin(), answer), 0u);
    QVERIFY(answer == Answer::FromMeshesFull);
    // changed in place back to the first layout: found
    ninth.setAttribute(Stream::TEXCOORD0, 1, Element(VEC2, FLOAT, UV), 0);
    VKPipelineCache::walkFormat(ninth, content);
    QCOMPARE(table.numberOf(content.words, content.count, ninth.origin(), answer), numbers.front());
    QVERIFY(answer == Answer::Found);
    // the third layout from code: the same number
    Stream::Format fromCode;
    fromCode.setAttribute(Stream::POSITION, 0, Element(VEC3, FLOAT, XYZ), 0);
    fromCode.setAttribute(Stream::TEXCOORD0, 1, Element(VEC2, FLOAT, UV), 2 * 8);
    VKPipelineCache::walkFormat(fromCode, content);
    QCOMPARE(table.numberOf(content.words, content.count, fromCode.origin(), answer), numbers[2]);
    QCOMPARE(table.knownFromMeshes(), 8u);
    QCOMPARE(table.known(), 8u);
}

void FormatContentTests::testTheOneMakerMarksItsFormatsBySource() {
    const QByteArray geometry = sourceText("libraries/graphics/src/graphics/Geometry.cpp");
    const QByteArray stream = sourceText("libraries/gpu/src/gpu/Stream.h");
    QVERIFY2(!geometry.isEmpty() && !stream.isEmpty(), "the source tree was not found above the test's folder");
    // graphics::Mesh makes its format in ONE place, from its own attribute list, and marks it there
    QCOMPARE(geometry.count("new VertexFormat("), 1);
    const QByteArray maker = bodyOf(geometry, "void Mesh::evalVertexFormat() {");
    QVERIFY(maker.contains("auto vf = new VertexFormat(gpu::Stream::Format::Origin::MeshAttributes);"));
    // every add, remove and set of a mesh's attributes ends in it
    for (const char* setter : { "void Mesh::setVertexBuffer(const BufferView& buffer) {",
                                "void Mesh::addAttribute(Slot slot, const BufferView& buffer) {",
                                "void Mesh::removeAttribute(Slot slot) {" }) {
        QVERIFY2(bodyOf(geometry, setter).contains("evalVertexFormat();"), setter);
    }
    // the format's origin: fixed when it is made, Code by default. It is the generation word's top bit: the word
    // starts at 1 (the bit clear) unless the one constructor with an origin says otherwise, the header names the
    // bit in three places only (the constant, that constructor, the reader), and the class has no member for it
    QVERIFY(stream.contains("std::atomic<uint32_t> _contentGeneration { 1 };"));
    QVERIFY(stream.contains(": _contentGeneration(origin == Origin::MeshAttributes ? (ORIGIN_BIT | 1u) : 1u) {}"));
    QCOMPARE(stream.count("ORIGIN_BIT"), 3);
    QVERIFY(!stream.contains("Origin _origin"));
}

void FormatContentTests::testARefusedFormatKeepsItsRefusalBySource() {
    const QByteArray cache = sourceText("libraries/gpu-vk/src/gpu/vk/VKPipeline.cpp");
    QVERIFY2(!cache.isEmpty(), "the source tree was not found above the test's folder");
    // a refused format answers 0 at once until it changes: not walked, the table not asked
    const QByteArray lookup = bodyOf(cache, "uint32_t VKPipelineCache::formatContentId(const Stream::Format& format) {");
    const int refusedKept = lookup.indexOf("return 0;   // refused at this generation: not walked, not asked again");
    const int walked = lookup.indexOf("id = numberFormat(format, generation);");
    QVERIFY(refusedKept > 0 && walked > refusedKept);
    // the refusal is written into the format with its generation, before either line
    const QByteArray numbering = bodyOf(cache, "uint32_t VKPipelineCache::numberFormat(const Stream::Format& format, uint32_t generation) {");
    const int written = numbering.indexOf("format.setContentNumbered(generation, 0);");
    const int builderLine = numbering.indexOf("vertex formats: meshes made or changed by scripts have used the %u");
    QVERIFY(written > 0 && builderLine > written);
    // the builder's lines name no world, address or file: numbers only
    const QByteArray ending = bodyOf(cache, "VKPipelineCache::~VKPipelineCache() {");
    QVERIFY(ending.contains("script mesh format(s) were not drawn with Vulkan in this run"));
    for (const QByteArray& body : { numbering, ending }) {
        QCOMPARE(body.count("%s"), 0);
    }
}
