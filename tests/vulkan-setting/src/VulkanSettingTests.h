//
//  VulkanSettingTests.h
//  tests/vulkan-setting/src
//
//  The "Use Vulkan (experimental)" setting's interface, with the setting compiled in: the tick is stored with the
//  app's version under the settings' private group, a tick from another version is no tick, and no script can write
//  the tick's key, however it spells it.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_VulkanSettingTests_h
#define hifi_VulkanSettingTests_h

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

class VulkanSettingTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void testOfferedOnThisPlatform();
    void testTheTickIsStoredWithTheVersion();
    void testATickFromAnotherVersionIsNoTick();
    void testAScriptCannotTick_data();
    void testAScriptCannotTick();
    void testAScriptCannotUntick_data();
    void testAScriptCannotUntick();
    void testTheStartNoticeIsNone();
    void testNoticesShadersDrawnPlain();
    void testNoticesGpuLostOnce();
    void testNoticesPictureLostOnce();
    void testOneLossOfEitherKindInARun();
    void testStartCannotGoOnIsAClosingKind();
    void testPanelCouldNotStartOnceASession();
    void testALossHasAReceiverOnlyWhenConnected();
    void testTheMicrophoneFactIsSetOnlyByItsNote();
    void testLossDetailsAreCappedAndPlain();
    void testTheUntickIsSavedAtOnce();
    void testAHandleThatOutlivesTheUntickStoresTheTickAgain();
    void testTheExitCodeAfterALoss();

private:
    QTemporaryDir _settingsFolder;
    bool _walled { false };
};

#endif // hifi_VulkanSettingTests_h
