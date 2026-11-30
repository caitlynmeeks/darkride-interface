//
//  ReadBackTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-30.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "ReadBackTests.h"

#include <climits>
#include <vector>

#include <gpu/vk/VKReadBack.h>

QTEST_GUILESS_MAIN(ReadBackTests)

using namespace gpu::vk;

void ReadBackTests::testARegionInsideBothIsFine() {
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 640, 360, 640, 360, true) == nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 10, 20, 100, 50, 100, 50, true) == nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 639, 359, 1, 1, 1, 1, true) == nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 100, 50, 640, 360, true) == nullptr);   // a larger destination
}

void ReadBackTests::testAnEmptyOrNegativeRegionIsRefused() {
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 0, 10, 640, 360, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 10, 0, 640, 360, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, -1, 10, 640, 360, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, -1, 0, 10, 10, 640, 360, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, -1, 10, 10, 640, 360, true) != nullptr);
}

void ReadBackTests::testARegionPastTheFramebufferIsRefused() {
    QVERIFY(readBackSizeProblem(640, 360, 1, 0, 640, 360, 640, 360, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, 1, 640, 360, 640, 360, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 640, 0, 1, 1, 1, 1, true) != nullptr);
    QVERIFY(readBackSizeProblem(0, 0, 0, 0, 1, 1, 1, 1, true) != nullptr);
}

void ReadBackTests::testARegionNearIntMaxDoesNotWrapIntoAPass() {
    QVERIFY(readBackSizeProblem(640, 360, INT_MAX, 0, 2, 1, 2, 1, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, INT_MAX, 1, 2, 1, 2, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 1, 1, INT_MAX, INT_MAX, INT_MAX, INT_MAX, true) != nullptr);
}

void ReadBackTests::testASmallOrWrongFormatDestinationIsRefused() {
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 100, 50, 99, 50, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 100, 50, 100, 49, true) != nullptr);
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 100, 50, 0, 0, true) != nullptr);        // a null picture
    QVERIFY(readBackSizeProblem(640, 360, 0, 0, 100, 50, 100, 50, false) != nullptr);
}

void ReadBackTests::testOnlyEightBitFourChannelFormatsAreRead() {
    bool swap = false;
    QVERIFY(readBackFormat(VK_FORMAT_R8G8B8A8_UNORM, swap) && swap);
    QVERIFY(readBackFormat(VK_FORMAT_R8G8B8A8_SRGB, swap) && swap);
    QVERIFY(readBackFormat(VK_FORMAT_B8G8R8A8_UNORM, swap) && !swap);
    QVERIFY(readBackFormat(VK_FORMAT_B8G8R8A8_SRGB, swap) && !swap);
    // a float, a packed, a two-channel, a depth and no format at all: refused, never guessed at
    const VkFormat refused[] = { VK_FORMAT_UNDEFINED, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_B10G11R11_UFLOAT_PACK32,
                                 VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8_UNORM,
                                 VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_R8G8B8A8_SNORM,
                                 VK_FORMAT_R32G32B32A32_SFLOAT };
    for (VkFormat format : refused) {
        QVERIFY(!readBackFormat(format, swap));
    }
}

void ReadBackTests::testTheBytesAreTightRows() {
    QCOMPARE(readBackBytes(640, 360), uint64_t(640) * 360 * 4);
    QCOMPARE(readBackBytes(1, 1), uint64_t(4));
    QCOMPARE(readBackBytes(0, 10), uint64_t(0));
    QCOMPARE(readBackBytes(10, -1), uint64_t(0));
    QCOMPARE(readBackBytes(16384, 16384), uint64_t(16384) * 16384 * 4);   // over 32 bits' worth: not wrapped
}

void ReadBackTests::testRgbaLandsAsArgb32Memory() {
    // one texel as the device writes an RGBA image: red 0x11, green 0x22, blue 0x33, alpha 0x44
    const uint8_t from[4] = { 0x11, 0x22, 0x33, 0x44 };
    uint8_t to[4] = { 0, 0, 0, 0 };
    readBackRows(from, 1, 1, true, to, 4);
    // ARGB32 in memory: blue, green, red, alpha
    QCOMPARE(to[0], uint8_t(0x33));
    QCOMPARE(to[1], uint8_t(0x22));
    QCOMPARE(to[2], uint8_t(0x11));
    QCOMPARE(to[3], uint8_t(0x44));
}

void ReadBackTests::testBgraIsCopiedAsItIs() {
    const uint8_t from[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    uint8_t to[8] = {};
    readBackRows(from, 2, 1, false, to, 8);
    for (int i = 0; i < 8; ++i) {
        QCOMPARE(to[i], uint8_t(from[i]));
    }
}

void ReadBackTests::testEveryByteOfTheRegionIsWrittenAndNothingElse() {
    // a region 3 x 2 into a destination 5 texels wide and 4 rows high, both ways round the channels
    const int width = 3, height = 2, destinationWidth = 5, destinationHeight = 4;
    const size_t stride = destinationWidth * 4;
    for (int swap = 0; swap < 2; ++swap) {
        std::vector<uint8_t> from(readBackBytes(width, height));
        for (size_t i = 0; i < from.size(); ++i) {
            from[i] = uint8_t(1 + i);          // never 0xEE below
        }
        std::vector<uint8_t> to(stride * destinationHeight, 0xEE);
        readBackRows(from.data(), width, height, swap != 0, to.data(), stride);
        for (int row = 0; row < destinationHeight; ++row) {
            for (int texel = 0; texel < destinationWidth; ++texel) {
                const uint8_t* out = &to[row * stride + texel * 4];
                if (row < height && texel < width) {
                    const uint8_t* in = &from[(row * width + texel) * 4];
                    QCOMPARE(out[0], uint8_t(swap ? in[2] : in[0]));
                    QCOMPARE(out[1], uint8_t(in[1]));
                    QCOMPARE(out[2], uint8_t(swap ? in[0] : in[2]));
                    QCOMPARE(out[3], uint8_t(in[3]));
                } else {
                    for (int channel = 0; channel < 4; ++channel) {
                        QCOMPARE(out[channel], uint8_t(0xEE));   // outside the region: as it was
                    }
                }
            }
        }
    }
}

void ReadBackTests::testRowsKeepTheirOrder() {
    // two rows of one texel: the device's first row is the destination's first row (nothing is flipped here)
    const uint8_t from[8] = { 10, 11, 12, 13, 20, 21, 22, 23 };
    uint8_t to[8] = {};
    readBackRows(from, 1, 2, false, to, 4);
    QCOMPARE(to[0], uint8_t(10));
    QCOMPARE(to[4], uint8_t(20));
}

void ReadBackTests::testTheWaitHasAnEndAndItsCountStartsAtZero() {
    // the bound on a read-back's wait is a real one: above nothing, and not the "wait without end" value
    QVERIFY(READ_BACK_WAIT_NS > 0);
    QVERIFY(READ_BACK_WAIT_NS <= uint64_t(2000000000));
    QVERIFY(READ_BACK_WAIT_NS != UINT64_MAX);
    const ReadBackCounts counts;
    QCOMPARE(counts.timedOut, uint64_t(0));
    QCOMPARE(counts.failed, uint64_t(0));
}
