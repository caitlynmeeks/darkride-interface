//
//  VulkanNoticeTests.h
//  tests/vulkan-notices/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_VulkanNoticeTests_h
#define hifi_VulkanNoticeTests_h

#include <QtCore/QObject>

class VulkanNoticeTests : public QObject {
    Q_OBJECT
private slots:
    void testStartDialogs();
    void testStartDialogWords();
    void testLateStartDialogs();
    void testDetailsAreCappedPlainLines();
    void testShadersLineOnceASession();
    void testPanelWords();
    void testPanelLineOnceASession();
    void testPanelLineWaitsForLoading();
    void testPanelLineNotAfterClosing();
    void testPanelSignalShowsTheLine();
    void testStartCannotGoOnOnce();
    void testGpuLostOnce();
    void testPictureLostOnce();
    void testPanelStoppedRespondingIsAClosingKind();
    void testPanelStoppedOnce();
    void testPanelStoppedWords();
    void testClosingDialogSaysTheMicrophone();
    void testStartDialogTakesTheCrashStartSentence();
    void testNothingWithoutASignal();
    void testShownName();
    void testUnsavedScriptsLine();
};

#endif // hifi_VulkanNoticeTests_h
