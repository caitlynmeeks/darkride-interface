//
//  VulkanStartMarkTests.h
//  tests/vulkan-start-mark/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_VulkanStartMarkTests_h
#define hifi_VulkanStartMarkTests_h

#include <QtTest/QtTest>

class VulkanStartMarkTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void testWrittenBeforeTheApplicationObject();      // M3, first half
    void testTheMarkIsInTheFileWhenTheWriteReturns();  // M1, and M3's second half
    void testEachStageWritesItsWord();
    void testAWriteThatCannotReachTheDiskSaysSo();     // M2
    void testAFailedLaterWriteKeepsTheEarlierMark();   // security's MUST before any lift
    void testAfterAFailedViewWriteTheClearLeavesNoMarkAndTheTick();   // qa: the launch that goes on with OpenGL
    void testTheReadChecksEveryField_data();           // M4
    void testTheReadChecksEveryField();
    void testAScriptCannotWriteTheMark_data();         // M5
    void testAScriptCannotWriteTheMark();
    void testTheMarkKeyIsProtected_data();
    void testTheMarkKeyIsProtected();
    void testAScriptCannotClearTheMark_data();
    void testAScriptCannotClearTheMark();
    void testTheClearIsInTheFile();                    // M6
    void testTheUntickAndTheClearAreOneSavedWrite();   // D6's file half
    void testTheUnwaitedClearReadsEmptyAtOnce();
    void testWhetherTheWriterStillRuns();              // M9
    void testTheWriteIsQuickOnALargeSettingsFile();    // M8 (last: it leaves a large file)
};

#endif // hifi_VulkanStartMarkTests_h
