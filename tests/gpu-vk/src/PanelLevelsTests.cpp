//
//  PanelLevelsTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-12-01.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "PanelLevelsTests.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <gpu/vk/VKPanelLevels.h>

QTEST_GUILESS_MAIN(PanelLevelsTests)

using namespace gpu::vk;

namespace {

// the sizes a page's picture really has, and the edges: even, odd at level 0, odd further down, one texel
const uint32_t SIZES[][2] = {
    { 818, 460 }, { 800, 600 }, { 720, 600 }, { 100, 100 }, { 1023, 767 }, { 1920, 1080 }, { 409, 3 },
    { 1, 1 }, { 2, 1 }, { 1, 7 }, { 4096, 4096 }, { 8192, 1 },
};

uint32_t levelsOf(uint32_t width, uint32_t height) {
    uint32_t levels = 1;   // as VKTexture::ensurePanelImage counts them
    for (uint32_t side = std::max(width, height); side > 1; side >>= 1) {
        ++levels;
    }
    return levels;
}

// One axis of a blit with a linear filter, as Vulkan defines it: the centre of written texel x reads at
// (x + 0.5) * read / written in the level above, and the two texels around that point are weighed by its distance
// to their centres (clamped at the edges).
std::vector<double> linearBlit(const std::vector<double>& above, int32_t read, int32_t written) {
    std::vector<double> made((size_t)written);
    for (int32_t x = 0; x < written; ++x) {
        const double at = ((double)x + 0.5) * (double)read / (double)written - 0.5;
        const double low = std::floor(at);
        const double weight = at - low;
        const int32_t first = std::min(std::max((int32_t)low, 0), read - 1);
        const int32_t second = std::min(std::max((int32_t)low + 1, 0), read - 1);
        made[(size_t)x] = above[(size_t)first] * (1.0 - weight) + above[(size_t)second] * weight;
    }
    return made;
}

// level 0: stripes two texels on, two off, across `width`
std::vector<double> stripes(uint32_t width) {
    std::vector<double> line(width);
    for (uint32_t x = 0; x < width; ++x) {
        line[x] = (x / 2) % 2 == 0 ? 1.0 : 0.0;
    }
    return line;
}

double spread(const std::vector<double>& line) {
    const auto ends = std::minmax_element(line.begin(), line.end());
    return *ends.second - *ends.first;
}

}

void PanelLevelsTests::testReadIsTwiceWrittenAtEveryLevel() {
    for (const auto& size : SIZES) {
        for (uint32_t level = 1; level < levelsOf(size[0], size[1]); ++level) {
            const PanelLevelRegions regions = panelLevelRegions(size[0], size[1], level);
            const int32_t aboveWidth = (int32_t)std::max<uint32_t>(1, size[0] >> (level - 1));
            const int32_t aboveHeight = (int32_t)std::max<uint32_t>(1, size[1] >> (level - 1));
            QVERIFY(regions.readWidth == 2 * regions.writtenWidth || aboveWidth == 1);
            QVERIFY(regions.readHeight == 2 * regions.writtenHeight || aboveHeight == 1);
            // never past the level above: a blit that reads outside its image is not valid
            QVERIFY(regions.readWidth >= 1 && regions.readWidth <= aboveWidth);
            QVERIFY(regions.readHeight >= 1 && regions.readHeight <= aboveHeight);
        }
    }
}

void PanelLevelsTests::testAnOddLevelLeavesOneTexelOut() {
    // 818 -> 409 -> 204: level 1 is read whole, level 2 reads 408 of level 1's 409 columns
    QCOMPARE(panelLevelRegions(818, 460, 1).readWidth, 818);
    QCOMPARE(panelLevelRegions(818, 460, 1).writtenWidth, 409);
    QCOMPARE(panelLevelRegions(818, 460, 2).readWidth, 408);
    QCOMPARE(panelLevelRegions(818, 460, 2).writtenWidth, 204);
    // 460 -> 230 -> 115 -> 57: level 3 reads 114 of level 2's 115 rows
    QCOMPARE(panelLevelRegions(818, 460, 3).readHeight, 114);
    QCOMPARE(panelLevelRegions(818, 460, 3).writtenHeight, 57);
    // and never more than one, at any level of any size
    for (const auto& size : SIZES) {
        for (uint32_t level = 1; level < levelsOf(size[0], size[1]); ++level) {
            const PanelLevelRegions regions = panelLevelRegions(size[0], size[1], level);
            QVERIFY((int32_t)std::max<uint32_t>(1, size[0] >> (level - 1)) - regions.readWidth <= 1);
            QVERIFY((int32_t)std::max<uint32_t>(1, size[1] >> (level - 1)) - regions.readHeight <= 1);
        }
    }
}

void PanelLevelsTests::testAnAxisOfOneTexelStaysOneToOne() {
    // 409 x 3: the height is one texel from level 1 on (3 -> 1 -> 1 ...)
    QCOMPARE(panelLevelRegions(409, 3, 1).readHeight, 2);
    QCOMPARE(panelLevelRegions(409, 3, 1).writtenHeight, 1);
    QCOMPARE(panelLevelRegions(409, 3, 2).readHeight, 1);
    QCOMPARE(panelLevelRegions(409, 3, 2).writtenHeight, 1);
    QCOMPARE(panelLevelRegions(8192, 1, 5).readHeight, 1);
    QCOMPARE(panelLevelRegions(8192, 1, 5).writtenHeight, 1);
    QCOMPARE(panelLevelRegions(8192, 1, 5).readWidth, 512);
    QCOMPARE(panelLevelRegions(8192, 1, 5).writtenWidth, 256);
}

void PanelLevelsTests::testTheWrittenRegionIsTheWholeLevel() {
    for (const auto& size : SIZES) {
        for (uint32_t level = 1; level < levelsOf(size[0], size[1]); ++level) {
            const PanelLevelRegions regions = panelLevelRegions(size[0], size[1], level);
            QCOMPARE(regions.writtenWidth, (int32_t)std::max<uint32_t>(1, size[0] >> level));
            QCOMPARE(regions.writtenHeight, (int32_t)std::max<uint32_t>(1, size[1] >> level));
        }
    }
}

void PanelLevelsTests::testALevelPastTheLastIsOneTexel() {
    // not asked by the copy (its loop ends at the image's levels); a shift of 32 or more must still be defined
    for (const uint32_t level : { 13u, 31u, 32u, 33u, 64u, 4000000000u }) {
        const PanelLevelRegions regions = panelLevelRegions(818, 460, level);
        QCOMPARE(regions.readWidth, 1);
        QCOMPARE(regions.readHeight, 1);
        QCOMPARE(regions.writtenWidth, 1);
        QCOMPARE(regions.writtenHeight, 1);
    }
}

void PanelLevelsTests::testStripesHalveToAnEvenGrey() {
    // 818 wide, stripes two on / two off: level 1 (409) is one on / one off, level 2 (204) must be one grey
    const std::vector<double> level0 = stripes(818);
    const PanelLevelRegions first = panelLevelRegions(818, 460, 1);
    const std::vector<double> level1 = linearBlit(level0, first.readWidth, first.writtenWidth);
    QCOMPARE((int)level1.size(), 409);
    QVERIFY(spread(level1) > 0.99);   // still stripes: the pattern is there to be lost
    const PanelLevelRegions second = panelLevelRegions(818, 460, 2);
    const std::vector<double> level2 = linearBlit(level1, second.readWidth, second.writtenWidth);
    QCOMPARE((int)level2.size(), 204);
    QVERIFY(spread(level2) < 1.0e-9);
    QVERIFY(std::abs(level2.front() - 0.5) < 1.0e-9);
    QVERIFY(std::abs(level2.back() - 0.5) < 1.0e-9);
}

void PanelLevelsTests::testControlTheWholeLevelReadDrifts() {
    // THE CONTROL: the same stripes with the whole of level 1 read into level 2 (409 into 204, the arithmetic
    // before): the level is NOT one grey. It starts as the average and runs to one stripe's value alone part of
    // the way across. If this row ever reads even, the row above proves nothing.
    const std::vector<double> level0 = stripes(818);
    const std::vector<double> level1 = linearBlit(level0, 818, 409);
    const std::vector<double> level2 = linearBlit(level1, 409, 204);
    QVERIFY(std::abs(level2.front() - 0.5) < 0.01);
    QVERIFY(spread(level2) > 0.45);
}
