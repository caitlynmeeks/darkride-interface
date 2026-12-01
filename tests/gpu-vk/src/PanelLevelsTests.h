//
//  PanelLevelsTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-12-01.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The regions of the blit that makes a panel picture's lower levels (libraries/gpu-vk VKPanelLevels.h): what is read
//  is exactly twice what is written, at every level of every size. The last rows halve a striped line the way a
//  linear blit reads it, in plain arithmetic: with these regions the level below is one even grey, and with the
//  whole level read (the control: the arithmetic before) it is not. No device, no image.
//
#ifndef hifi_PanelLevelsTests_h
#define hifi_PanelLevelsTests_h

#include <QtTest/QtTest>

class PanelLevelsTests : public QObject {
    Q_OBJECT
private slots:
    void testReadIsTwiceWrittenAtEveryLevel();
    void testAnOddLevelLeavesOneTexelOut();
    void testAnAxisOfOneTexelStaysOneToOne();
    void testTheWrittenRegionIsTheWholeLevel();
    void testALevelPastTheLastIsOneTexel();
    // a linear blit in plain arithmetic, one axis
    void testStripesHalveToAnEvenGrey();
    void testControlTheWholeLevelReadDrifts();
};

#endif // hifi_PanelLevelsTests_h
