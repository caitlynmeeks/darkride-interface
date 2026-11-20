//
//  VulkanNoticeTests.cpp
//  tests/vulkan-notices/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VulkanNoticeTests.h"

#include <QtTest/QtTest>

#include "graphics/VulkanSetting.h"
#include "ui/VulkanNoticeText.h"

QTEST_MAIN(VulkanNoticeTests)

using Kind = graphics::BackendStartNotice::Kind;

// each failed start has its own title, a sentence and the one button; the other two kinds have no dialog
void VulkanNoticeTests::testStartDialogs() {
    QStringList titles;
    for (Kind kind : { Kind::NoVulkanHere, Kind::CouldNotStart, Kind::HungLastTime }) {
        vulkannotice::Dialog dialog;
        QVERIFY(vulkannotice::startDialogFor(kind, dialog));
        QVERIFY(!dialog.title.isEmpty());
        QVERIFY(dialog.body.contains("usual graphics (OpenGL)"));
        QVERIFY(dialog.body.contains("the Vulkan setting is off"));
        QCOMPARE(dialog.button, QString("Continue"));
        QVERIFY(!titles.contains(dialog.title));
        titles.append(dialog.title);
    }
    vulkannotice::Dialog untouched { "t", "b", "k" };
    QVERIFY(!vulkannotice::startDialogFor(Kind::None, untouched));
    QVERIFY(!vulkannotice::startDialogFor(Kind::RunningWithoutPanels, untouched));
    QCOMPARE(untouched.title, QString("t"));

    const vulkannotice::Dialog lost = vulkannotice::gpuLostDialog();
    QCOMPARE(lost.button, QString("Close Darkride"));
    QVERIFY(!lost.body.contains("setting"));   // this sentence names no setting: it may exist in a build without one
}

void VulkanNoticeTests::testDetailsAreCappedPlainLines() {
    QCOMPARE(vulkannotice::detailsText({}), QString());
    QCOMPARE(vulkannotice::detailsText({ "step: surface", "card: Example GPU" }),
             QString("step: surface\ncard: Example GPU"));

    // a line from outside can't bring a line break or a control character, and stays one capped line
    const QString text = vulkannotice::detailsText({ QString("driver: a\nb\tc") + QChar(0x1b) + "[31m",
                                                     QString(1000, 'x'), "   ", "<b>bold</b>" });
    const QStringList lines = text.split('\n');
    QCOMPARE(lines.size(), 3);                                  // the blank line is dropped
    QCOMPARE(lines[0], QString("driver: a b c [31m"));
    QCOMPARE(lines[1].size(), vulkannotice::MAX_DETAIL_LINE_LENGTH);
    QCOMPARE(lines[2], QString("<b>bold</b>"));                 // kept as written: shown as plain text

    QStringList many;
    for (int i = 0; i < 50; i++) {
        many.append(QString("line %1").arg(i));
    }
    QCOMPARE(vulkannotice::detailsText(many).split('\n').size(), vulkannotice::MAX_DETAIL_LINES);
}

// a world can make the signal come again and again (shaders changed, a second world): the fixed sentence, once
void VulkanNoticeTests::testShadersLineOnceASession() {
    QStringList shown;
    int lost = 0;
    vulkannotice::Listener listener([&](const QString& line) { shown.append(line); },
                                    [&](const vulkannotice::Dialog&, const QString&) { lost++; });
    graphics::VulkanNotices notices;
    listener.listenTo(&notices);

    notices.noteShadersDrawnPlain(3);
    QCOMPARE(shown, QStringList({ vulkannotice::shadersPlainLine() }));
    QCOMPARE(notices.shadersDrawnPlainCount(), 3);

    // positive control for the next row: the signal really is sent again after a new arrival
    QSignalSpy again(&notices, &graphics::VulkanNotices::shadersDrewPlain);
    notices.noteShadersDrawnPlain(0);
    notices.noteShadersDrawnPlain(7);
    QCOMPARE(again.count(), 1);
    QCOMPARE(shown.size(), 1);          // ... and the line is not shown a second time
    QVERIFY(!shown[0].contains("7"));   // nothing of the world's own, no count
    QCOMPARE(lost, 0);
}

void VulkanNoticeTests::testGpuLostOnce() {
    int lines = 0;
    QList<QPair<vulkannotice::Dialog, QString>> lost;
    vulkannotice::Listener listener([&](const QString&) { lines++; },
                                    [&](const vulkannotice::Dialog& dialog, const QString& details) {
                                        lost.append({ dialog, details });
                                    });
    graphics::VulkanNotices notices;
    listener.listenTo(&notices);

    notices.noteGpuLost({ "step: present", "card: Example GPU\nsecond line" });
    QCOMPARE(lost.size(), 1);
    QCOMPARE(lost[0].first.title, vulkannotice::gpuLostDialog().title);
    QCOMPARE(lost[0].second, QString("step: present\ncard: Example GPU second line"));

    // sent by hand a second time (the class itself sends it once): still one dialog
    emit notices.gpuLost({ "again" });
    QCOMPARE(lost.size(), 1);
    QCOMPARE(lines, 0);
}

void VulkanNoticeTests::testNothingWithoutASignal() {
    int calls = 0;
    vulkannotice::Listener listener([&](const QString&) { calls++; },
                                    [&](const vulkannotice::Dialog&, const QString&) { calls++; });
    listener.listenTo(nullptr);     // no notices object: nothing to listen to, no crash
    graphics::VulkanNotices notices;
    listener.listenTo(&notices);
    notices.noteShadersDrawnPlain(0);
    QCOMPARE(calls, 0);
}
