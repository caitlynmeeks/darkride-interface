//
//  ReadBackTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-30.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  A framebuffer's colour picture read back to memory (libraries/gpu-vk VKReadBack.h): the rules that need no device.
//  Which asks are refused before anything is asked of the device, which formats are read and how their channels
//  land in ARGB32's memory, and that the rows' copy writes every byte of the region and nothing outside it.
//  No device is made.
//
#ifndef hifi_ReadBackTests_h
#define hifi_ReadBackTests_h

#include <QtTest/QtTest>

class ReadBackTests : public QObject {
    Q_OBJECT
private slots:
    void testARegionInsideBothIsFine();
    void testAnEmptyOrNegativeRegionIsRefused();
    void testARegionPastTheFramebufferIsRefused();
    void testARegionNearIntMaxDoesNotWrapIntoAPass();
    void testASmallOrWrongFormatDestinationIsRefused();
    void testOnlyEightBitFourChannelFormatsAreRead();
    void testTheBytesAreTightRows();
    void testRgbaLandsAsArgb32Memory();
    void testBgraIsCopiedAsItIs();
    void testEveryByteOfTheRegionIsWrittenAndNothingElse();
    void testRowsKeepTheirOrder();
    void testTheWaitHasAnEndAndItsCountStartsAtZero();
};

#endif // hifi_ReadBackTests_h
