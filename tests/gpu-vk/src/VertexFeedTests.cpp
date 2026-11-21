//
//  VertexFeedTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "VertexFeedTests.h"

#include <gpu/vk/VKPipeline.h>

QTEST_GUILESS_MAIN(VertexFeedTests)

using namespace gpu;
using namespace gpu::vk;

namespace {
// Tables built by hand: no device is asked.
VertexFormatsTaken takesNone() {
    return VertexFormatsTaken();
}
VertexFormatsTaken takesAll() {
    VertexFormatsTaken taken;
    taken.bits = (uint64_t(1) << VertexFormatsTaken::COUNT) - 1;
    return taken;
}
VertexFormatsTaken takesAllBut(VkFormat format) {
    VertexFormatsTaken taken = takesAll();
    for (uint32_t index = 0; index < VertexFormatsTaken::COUNT; ++index) {
        if (VertexFormatsTaken::LIST[index] == format) {
            taken.bits &= ~(uint64_t(1) << index);
        }
    }
    return taken;
}
const NumberKind KINDS[] { NumberKind::NONE, NumberKind::FLOAT, NumberKind::SIGNED, NumberKind::UNSIGNED };

const Element POSITION { VEC3, FLOAT, XYZ };
const Element COLOR_BYTES { VEC4, NUINT8, RGBA };
const Element COLOR_BYTES_BGRA { VEC4, NUINT8, BGRA };
const Element NORMAL_BYTES { VEC3, NUINT8, XYZ };
const Element UNSIGNED_INDICES { VEC4, UINT16, XYZW };
const Element SIGNED_INDICES { VEC4, INT16, XYZW };
// no Vulkan vertex format for these: sixteen scalars; a normalized 32-bit integer; compressed blocks
const Element A_MATRIX { MAT4, FLOAT, XYZW };
const Element NORMALIZED_32 { VEC2, NUINT32, UV };
const Element BLOCKS { VEC4, COMPRESSED, RGBA };
}

void VertexFeedTests::testTheListNamesEachFormatOnce() {
    for (uint32_t a = 0; a < VertexFormatsTaken::COUNT; ++a) {
        QVERIFY(VertexFormatsTaken::LIST[a] != VK_FORMAT_UNDEFINED);
        for (uint32_t b = a + 1; b < VertexFormatsTaken::COUNT; ++b) {
            QVERIFY2(VertexFormatsTaken::LIST[a] != VertexFormatsTaken::LIST[b], "a format is in the list twice");
        }
        QVERIFY(takesAll().takes(VertexFormatsTaken::LIST[a]));
        QVERIFY(!takesNone().takes(VertexFormatsTaken::LIST[a]));
    }
    // a format that is not one of ours is never taken, whatever the bits say
    QVERIFY(!takesAll().takes(VK_FORMAT_UNDEFINED));
    QVERIFY(!takesAll().takes(VK_FORMAT_R64_SFLOAT));
    QVERIFY(!takesAll().takes(VK_FORMAT_D32_SFLOAT));
}

// Not fed = the constants: with any table, any kind of input, and whatever element is passed along.
void VertexFeedTests::testNotFedIsTheConstants() {
    const VertexFormatsTaken tables[] { takesNone(), takesAll() };
    const Element elements[] { POSITION, COLOR_BYTES, A_MATRIX, BLOCKS };
    for (const auto& taken : tables) {
        for (const auto& element : elements) {
            for (const auto kind : KINDS) {
                const VertexFeedAnswer answer = vertexFeedFor(false, element, kind, taken);
                QCOMPARE(answer.feed, VertexFeed::CONSTANTS);
                QCOMPARE(answer.format, VK_FORMAT_UNDEFINED);
                QVERIFY(!answer.refused());
            }
        }
    }
}

void VertexFeedTests::testFedAndTakenIsTheFormat() {
    VertexFeedAnswer answer = vertexFeedFor(true, POSITION, NumberKind::FLOAT, takesAll());
    QCOMPARE(answer.feed, VertexFeed::FORMAT);
    QCOMPARE(answer.format, VK_FORMAT_R32G32B32_SFLOAT);
    QVERIFY(!answer.refused());

    // normalized bytes read as floats
    answer = vertexFeedFor(true, COLOR_BYTES, NumberKind::FLOAT, takesAll());
    QCOMPARE(answer.feed, VertexFeed::FORMAT);
    QCOMPARE(answer.format, VK_FORMAT_R8G8B8A8_UNORM);

    // four normalized bytes in blue-green-red-alpha order have their own format
    answer = vertexFeedFor(true, COLOR_BYTES_BGRA, NumberKind::FLOAT, takesAll());
    QCOMPARE(answer.feed, VertexFeed::FORMAT);
    QCOMPARE(answer.format, VK_FORMAT_B8G8R8A8_UNORM);

    answer = vertexFeedFor(true, UNSIGNED_INDICES, NumberKind::UNSIGNED, takesAll());
    QCOMPARE(answer.feed, VertexFeed::FORMAT);
    QCOMPARE(answer.format, VK_FORMAT_R16G16B16A16_UINT);

    // the one conversion: unsigned integers read by a signed input are the same bytes named signed
    answer = vertexFeedFor(true, UNSIGNED_INDICES, NumberKind::SIGNED, takesAll());
    QCOMPARE(answer.feed, VertexFeed::FORMAT);
    QCOMPARE(answer.format, VK_FORMAT_R16G16B16A16_SINT);
}

// Fed with something the tables cannot name = REFUSED, also on a device that takes every format; never the constants.
void VertexFeedTests::testFedWithAnElementWithoutAFormatIsRefused() {
    const Element elements[] { A_MATRIX, NORMALIZED_32, BLOCKS };
    const VertexFormatsTaken tables[] { takesNone(), takesAll() };
    for (const auto& taken : tables) {
        for (const auto& element : elements) {
            for (const auto kind : KINDS) {
                const VertexFeedAnswer answer = vertexFeedFor(true, element, kind, taken);
                QCOMPARE(answer.feed, VertexFeed::REFUSED_ELEMENT);
                QCOMPARE(answer.format, VK_FORMAT_UNDEFINED);
                QVERIFY(answer.refused());
            }
        }
    }
}

void VertexFeedTests::testADeviceThatTakesNoneRefusesEveryFedInput() {
    const Element elements[] { POSITION, COLOR_BYTES, COLOR_BYTES_BGRA, NORMAL_BYTES, UNSIGNED_INDICES, SIGNED_INDICES };
    for (const auto& element : elements) {
        for (const auto kind : KINDS) {
            const VertexFeedAnswer answer = vertexFeedFor(true, element, kind, takesNone());
            QCOMPARE(answer.feed, VertexFeed::REFUSED_BY_DEVICE);
            QVERIFY(answer.format != VK_FORMAT_UNDEFINED);   // the refusal names the format the device does not take
            QVERIFY(answer.refused());
        }
    }
}

// Vulkan does not require the three-component byte formats of a device: one such device, everything else as before.
void VertexFeedTests::testADeviceWithoutOneFormatRefusesOnlyThatOne() {
    const VertexFormatsTaken taken = takesAllBut(VK_FORMAT_R8G8B8_UNORM);
    VertexFeedAnswer answer = vertexFeedFor(true, NORMAL_BYTES, NumberKind::FLOAT, taken);
    QCOMPARE(answer.feed, VertexFeed::REFUSED_BY_DEVICE);
    QCOMPARE(answer.format, VK_FORMAT_R8G8B8_UNORM);
    QVERIFY(answer.refused());

    answer = vertexFeedFor(true, COLOR_BYTES, NumberKind::FLOAT, taken);
    QCOMPARE(answer.feed, VertexFeed::FORMAT);
    answer = vertexFeedFor(true, POSITION, NumberKind::FLOAT, taken);
    QCOMPARE(answer.feed, VertexFeed::FORMAT);

    // the device test is made on the format AFTER the signed reading: without the signed format, a signed input
    // fed unsigned integers is refused by the device, and an unsigned input still reads them
    const VertexFormatsTaken noSigned = takesAllBut(VK_FORMAT_R16G16B16A16_SINT);
    answer = vertexFeedFor(true, UNSIGNED_INDICES, NumberKind::SIGNED, noSigned);
    QCOMPARE(answer.feed, VertexFeed::REFUSED_BY_DEVICE);
    QCOMPARE(answer.format, VK_FORMAT_R16G16B16A16_SINT);
    answer = vertexFeedFor(true, UNSIGNED_INDICES, NumberKind::UNSIGNED, noSigned);
    QCOMPARE(answer.feed, VertexFeed::FORMAT);
}

void VertexFeedTests::testAnotherKindOfNumberIsRefused() {
    struct Row { Element element; NumberKind kind; };
    const Row rows[] {
        { UNSIGNED_INDICES, NumberKind::FLOAT },    // a float input fed integers
        { SIGNED_INDICES, NumberKind::FLOAT },
        { POSITION, NumberKind::SIGNED },           // an integer input fed floats
        { POSITION, NumberKind::UNSIGNED },
        { COLOR_BYTES, NumberKind::UNSIGNED },      // an integer input fed normalized bytes
        { COLOR_BYTES, NumberKind::SIGNED },
        { SIGNED_INDICES, NumberKind::UNSIGNED },   // an unsigned input fed signed integers: no conversion that way
    };
    for (const auto& row : rows) {
        const VertexFeedAnswer answer = vertexFeedFor(true, row.element, row.kind, takesAll());
        QCOMPARE(answer.feed, VertexFeed::REFUSED_KIND);
        QVERIFY(answer.format != VK_FORMAT_UNDEFINED);
        QVERIFY(answer.refused());
    }
}

void VertexFeedTests::testAnInputTheModuleDoesNotReadTakesAnyData() {
    const Element elements[] { POSITION, COLOR_BYTES, UNSIGNED_INDICES, SIGNED_INDICES };
    for (const auto& element : elements) {
        const VertexFeedAnswer answer = vertexFeedFor(true, element, NumberKind::NONE, takesAll());
        QCOMPARE(answer.feed, VertexFeed::FORMAT);
        QVERIFY(!answer.refused());
    }
}
