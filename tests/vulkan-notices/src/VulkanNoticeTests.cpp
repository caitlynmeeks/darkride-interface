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
#include "ui/ShownName.h"
#include "ui/VulkanNoticeText.h"

QTEST_MAIN(VulkanNoticeTests)

using Kind = graphics::BackendStartNotice::Kind;
using PanelKind = graphics::VulkanNotices::PanelKind;

// each failed start has its own title, a sentence and the one button; the other two kinds have no dialog
void VulkanNoticeTests::testStartDialogs() {
    QStringList titles;
    for (Kind kind : { Kind::NoVulkanHere, Kind::CouldNotStart, Kind::HungLastTime }) {
        vulkannotice::Dialog dialog;
        QVERIFY(vulkannotice::startDialogFor(kind, dialog));
        QVERIFY(!dialog.title.isEmpty());
        QVERIFY(dialog.body.contains("turned Vulkan off"));
        QVERIFY(dialog.body.contains("OpenGL"));
        QVERIFY(!dialog.body.contains("usual graphics"));   // Caity 11-28: OpenGL is named, never "the usual graphics"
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
    // the setting is off before the dialog shows, and the body says so in one sentence
    QCOMPARE(lost.body, QString("Darkride turned Vulkan off and needs to close."));

    const vulkannotice::Dialog picture = vulkannotice::pictureLostDialog();
    QCOMPARE(picture.title, QString("Vulkan couldn't redraw the window"));
    QCOMPARE(picture.body, lost.body);   // the same sentence; the title says which
    QCOMPARE(picture.button, lost.button);
    QVERIFY(picture.title != lost.title);
}

// the three start dialogs whole and the lost GPU's title, word for word as the words file's dialog table has them
// (team/mary/brand/vulkan/VULKAN-WORDS.md): pinned, so a change of wording is a change of this test too
void VulkanNoticeTests::testStartDialogWords() {
    struct Words {
        Kind kind;
        const char* title;
        const char* body;
    };
    const Words rows[] = {
        { Kind::NoVulkanHere, "Vulkan isn't available on this computer",
          "Darkride turned Vulkan off and reverted to OpenGL." },
        { Kind::CouldNotStart, "Vulkan couldn't start",
          "Darkride turned Vulkan off and reverted to OpenGL." },
        { Kind::HungLastTime, "Vulkan couldn't start last time",
          "Darkride turned Vulkan off and reverted to OpenGL." },
    };
    for (const Words& row : rows) {
        vulkannotice::Dialog shown;
        QVERIFY(vulkannotice::startDialogFor(row.kind, shown));
        QCOMPARE(shown.title, QString(row.title));
        QCOMPARE(shown.body, QString(row.body));
        QCOMPARE(shown.button, QString("Continue"));
    }
    // the lost GPU's title (its body and button are pinned in testStartDialogs above)
    QCOMPARE(vulkannotice::gpuLostDialog().title, QString("Graphics stopped working"));
}

// a late start failure: the launch that goes on says so with Continue; the one that can't go on closes, in the
// closing dialogs' own words and with nothing added (no microphone, no scripts: it comes before the first picture)
void VulkanNoticeTests::testLateStartDialogs() {
    const vulkannotice::Dialog again = vulkannotice::startedAgainDialog();
    QCOMPARE(again.title, QString("Vulkan couldn't start"));
    QCOMPARE(again.body, QString("Darkride turned Vulkan off and started again with OpenGL."));
    QCOMPARE(again.button, QString("Continue"));

    // the start notice's kind gives that dialog
    vulkannotice::Dialog forKind;
    QVERIFY(vulkannotice::startDialogFor(graphics::BackendStartNotice::Kind::StartedAgainAfterFailure, forKind));
    QCOMPARE(forKind.title, again.title);
    QCOMPARE(forKind.body, again.body);
    QCOMPARE(forKind.button, again.button);

    // the settings could not be saved, so Vulkan was not tried: the launch goes on, and the dialog does NOT say the
    // setting is off (it was left as it was), unlike every other start dialog
    vulkannotice::Dialog notSaved;
    QVERIFY(vulkannotice::startDialogFor(graphics::BackendStartNotice::Kind::SettingsNotSaved, notSaved));
    QCOMPARE(notSaved.title, QString("Darkride couldn't save its settings"));
    QCOMPARE(notSaved.body, QString("Check that your disk isn't full, then restart Darkride."));
    QCOMPARE(notSaved.button, QString("Continue"));
    QVERIFY(!notSaved.body.contains("turned Vulkan off"));
    QVERIFY(!notSaved.title.contains("Vulkan"));

    // the next start after a silent end (mary's VULKAN-WORDS): what happened, then what Darkride will do (once: it
    // promises the untick the build has) or has done ("again"); "already off" claims neither who turned it off
    vulkannotice::Dialog once;
    QVERIFY(vulkannotice::startDialogFor(graphics::BackendStartNotice::Kind::SilentEndLastTime, once));
    QCOMPARE(once.title, QString("Darkride closed unexpectedly"));
    QCOMPARE(once.body, QString("The graphics stopped responding. If it happens again, Darkride will turn Vulkan off."));
    QCOMPARE(once.button, QString("Continue"));
    QVERIFY(!once.body.contains("turned Vulkan off"));
    vulkannotice::Dialog twice;
    QVERIFY(vulkannotice::startDialogFor(graphics::BackendStartNotice::Kind::SilentEndAgain, twice));
    QCOMPARE(twice.title, QString("Darkride closed unexpectedly again"));
    QCOMPARE(twice.body, QString("The graphics stopped responding, so Darkride turned Vulkan off."));
    QCOMPARE(twice.button, QString("Continue"));
    vulkannotice::Dialog offAlready;
    QVERIFY(vulkannotice::startDialogFor(graphics::BackendStartNotice::Kind::SilentEndLastTimeNowOff, offAlready));
    QCOMPARE(offAlready.title, once.title);
    // off already: by that run's saved untick or by the person's own; the sentence claims neither
    QCOMPARE(offAlready.body, QString("The graphics stopped responding. Vulkan is off now."));
    QVERIFY(!offAlready.body.contains("Darkride turned"));
    QCOMPARE(offAlready.button, QString("Continue"));

    const vulkannotice::Dialog cannot = vulkannotice::startCannotGoOnDialog();
    QCOMPARE(cannot.title, QString("Vulkan couldn't start"));
    QCOMPARE(cannot.body, vulkannotice::gpuLostDialog().body);
    QCOMPARE(cannot.button, QString("Close Darkride"));
    QVERIFY(!cannot.body.contains("microphone"));
    QVERIFY(!cannot.body.contains("\n"));          // one paragraph: the second one is the closing dialogs' additions
    QVERIFY(!cannot.body.contains("script"));
}

void VulkanNoticeTests::testClosingDialogSaysTheMicrophone() {
    const vulkannotice::Dialog lost = vulkannotice::gpuLostDialog();
    const vulkannotice::Dialog on = vulkannotice::withMicrophone(lost, false);
    const vulkannotice::Dialog muted = vulkannotice::withMicrophone(lost, true);
    QCOMPARE(on.body, lost.body + "\n\nYour microphone is on: people nearby can hear you.");   // its own paragraph
    QCOMPARE(muted.body, lost.body + "\n\nYour microphone is muted.");
    QCOMPARE(on.title, lost.title);
    QCOMPARE(on.button, lost.button);
    // the order: the dialog's own sentences, the microphone, the unsaved scripts last
    const vulkannotice::Dialog all = vulkannotice::withUnsavedScripts(
        vulkannotice::withMicrophone(vulkannotice::pictureLostDialog(), false), { "seat.js", "door.js" });
    QCOMPARE(all.body, QString("Darkride turned Vulkan off and needs to close.\n\nYour microphone is on: people nearby "
                               "can hear you. Unsaved changes to 2 scripts will be lost."));
}

// the crash-safe start's sentence joins a start's dialog as a paragraph of its own (graphics::joinStartNotice): the
// notice's words verbatim first, the title and the one button (Continue) unchanged; nothing joined, nothing changes
void VulkanNoticeTests::testStartDialogTakesTheCrashStartSentence() {
    using Kind = graphics::BackendStartNotice::Kind;
    for (Kind kind : { Kind::HungLastTime, Kind::CouldNotStart, Kind::SilentEndLastTime }) {
        vulkannotice::Dialog start;
        QVERIFY(vulkannotice::startDialogFor(kind, start));
        const vulkannotice::Dialog home = vulkannotice::withJoinedParagraph(start, "Darkride is opening Home, to be safe.");
        QCOMPARE(home.body, start.body + "\n\nDarkride is opening Home, to be safe.");
        QCOMPARE(home.title, start.title);
        QCOMPARE(home.button, start.button);
        QCOMPARE(vulkannotice::withJoinedParagraph(start, QString()).body, start.body);
    }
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
    // the app's caller holds its count back while nothing listens (GraphicsBackendChoice.cpp's timer)
    QVERIFY(!notices.shadersDrewPlainHasReceiver());
    listener.listenTo(&notices);
    QVERIFY(notices.shadersDrewPlainHasReceiver());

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

// the card's and the corner's sentences, as the words file has them (team/mary, rows "One panel in the world" and
// "The first panel of a session"): pinned, so a change of wording is a change of this test too
void VulkanNoticeTests::testPanelWords() {
    QCOMPARE(vulkannotice::panelCardTitle(), QString("Vulkan couldn't show this panel"));
    QCOMPARE(vulkannotice::panelCardLine(),
             QString("To see it, untick Developer > Render > Use Vulkan (experimental) and restart Darkride."));
    QCOMPARE(vulkannotice::panelCouldNotShowLine(PanelKind::DockedPanel),
             QString("Vulkan couldn't show a panel. To see it, turn off Vulkan."));
    QCOMPARE(vulkannotice::panelCouldNotShowLine(PanelKind::WebEntity),
             QString("Vulkan couldn't show a page. To see it, turn off Vulkan."));
}

// told again and again (a second panel, a dock after a world's panel): the corner's line once
void VulkanNoticeTests::testPanelLineOnceASession() {
    QStringList shown;
    int lost = 0;
    vulkannotice::Listener listener([&](const QString& line) { shown.append(line); },
                                    [&](const vulkannotice::Dialog&, const QString&) { lost++; });
    listener.loadingEnded();                 // nothing held: nothing shown
    QCOMPARE(shown.size(), 0);
    listener.panelCouldNotStart(PanelKind::DockedPanel);           // no loading check set: never held
    QCOMPARE(shown, QStringList({ vulkannotice::panelCouldNotShowLine(PanelKind::DockedPanel) }));
    listener.panelCouldNotStart(PanelKind::DockedPanel);
    listener.loadingEnded();
    QCOMPARE(shown.size(), 1);
    QCOMPARE(lost, 0);
}

// while a world loads the line is held, and shown when the loading ends; a second load that began meanwhile holds it on
void VulkanNoticeTests::testPanelLineWaitsForLoading() {
    QStringList shown;
    bool loading = true;
    int asked = 0;
    vulkannotice::Listener listener([&](const QString& line) { shown.append(line); },
                                    [](const vulkannotice::Dialog&, const QString&) {});
    listener.setLoadingCheck([&]() { asked++; return loading; });

    listener.panelCouldNotStart(PanelKind::WebEntity);
    QCOMPARE(asked, 1);                      // positive control: the check really was asked
    QCOMPARE(shown.size(), 0);
    listener.panelCouldNotStart(PanelKind::DockedPanel);   // told twice while held: still one line later, the first's
    listener.loadingEnded();                 // the screen went, but another load is up already
    QCOMPARE(shown.size(), 0);

    loading = false;
    listener.loadingEnded();
    QCOMPARE(shown, QStringList({ vulkannotice::panelCouldNotShowLine(PanelKind::WebEntity) }));   // the kind held
    listener.loadingEnded();
    listener.panelCouldNotStart(PanelKind::DockedPanel);
    QCOMPARE(shown.size(), 1);

    // not loading when told: at once
    QStringList other;
    vulkannotice::Listener second([&](const QString& line) { other.append(line); },
                                  [](const vulkannotice::Dialog&, const QString&) {});
    second.setLoadingCheck([]() { return false; });
    second.panelCouldNotStart(PanelKind::DockedPanel);
    QCOMPARE(other.size(), 1);
}

// the app is closing after a loss: no corner line over the closing dialog, held or new
void VulkanNoticeTests::testPanelLineNotAfterClosing() {
    QStringList shown;
    int lost = 0;
    bool loading = true;
    vulkannotice::Listener listener([&](const QString& line) { shown.append(line); },
                                    [&](const vulkannotice::Dialog&, const QString&) { lost++; });
    listener.setLoadingCheck([&]() { return loading; });
    graphics::VulkanNotices notices;
    listener.listenTo(&notices);

    listener.panelCouldNotStart(PanelKind::DockedPanel);           // held
    notices.noteGpuLost({ "step: present" });
    QCOMPARE(lost, 1);                       // positive control: the closing dialog was asked for
    loading = false;
    listener.loadingEnded();
    listener.panelCouldNotStart(PanelKind::DockedPanel);
    QCOMPARE(shown.size(), 0);
}

// the notices' own signal, sent once a session by the notices object whoever calls it: the corner's line, once
void VulkanNoticeTests::testPanelSignalShowsTheLine() {
    QStringList shown;
    vulkannotice::Listener listener([&](const QString& line) { shown.append(line); },
                                    [](const vulkannotice::Dialog&, const QString&) {});
    graphics::VulkanNotices notices;
    listener.listenTo(&notices);
    // Qt 5's QSignalSpy keeps the kind only when its type is registered under the signal's own spelling (Qt 6 finds a
    // Q_ENUM by itself); this spy only counts, but an unregistered argument writes a warning that reads like a fault
    qRegisterMetaType<graphics::VulkanNotices::PanelKind>("graphics::VulkanNotices::PanelKind");
    QSignalSpy sent(&notices, &graphics::VulkanNotices::panelCouldNotStart);

    notices.notePanelCouldNotStart(PanelKind::WebEntity);     // a Web entity
    notices.notePanelCouldNotStart(PanelKind::DockedPanel);   // a docked panel after it
    QCOMPARE(sent.count(), 1);               // positive control: sent, and once
    QCOMPARE(shown, QStringList({ vulkannotice::panelCouldNotShowLine(PanelKind::WebEntity) }));   // "a page": the first
    QVERIFY(shown[0] != vulkannotice::panelCouldNotShowLine(PanelKind::DockedPanel));   // the two lines do differ
    emit notices.panelCouldNotStart(PanelKind::DockedPanel);   // sent by hand again: the listener keeps its own once
    QCOMPARE(shown.size(), 1);

    // the other order, in a session of its own: a docked panel first, so "a panel"
    QStringList other;
    vulkannotice::Listener second([&](const QString& line) { other.append(line); },
                                  [](const vulkannotice::Dialog&, const QString&) {});
    graphics::VulkanNotices otherNotices;
    second.listenTo(&otherNotices);
    otherNotices.notePanelCouldNotStart(PanelKind::DockedPanel);
    otherNotices.notePanelCouldNotStart(PanelKind::WebEntity);
    QCOMPARE(other, QStringList({ vulkannotice::panelCouldNotShowLine(PanelKind::DockedPanel) }));
}

// a start that cannot go on: its dialog as it is, through its own way of showing, and it is the run's one closing dialog
void VulkanNoticeTests::testStartCannotGoOnOnce() {
    int lines = 0;
    int losses = 0;
    QList<QPair<vulkannotice::Dialog, QString>> cannot;
    vulkannotice::Listener listener([&](const QString&) { lines++; },
                                    [&](const vulkannotice::Dialog&, const QString&) { losses++; });
    listener.setShowStartCannotGoOn([&](const vulkannotice::Dialog& dialog, const QString& details) {
        cannot.append({ dialog, details });
    });
    graphics::VulkanNotices notices;
    listener.listenTo(&notices);

    notices.noteStartCannotGoOn({ "step: panels", "card: Example GPU\nsecond line" });
    QCOMPARE(cannot.size(), 1);
    QCOMPARE(cannot[0].first.title, vulkannotice::startCannotGoOnDialog().title);
    QCOMPARE(cannot[0].first.body, vulkannotice::startCannotGoOnDialog().body);   // nothing added
    QCOMPARE(cannot[0].first.button, QString("Close Darkride"));
    QCOMPARE(cannot[0].second, QString("step: panels\ncard: Example GPU second line"));
    QCOMPARE(losses, 0);                     // not through the losses' way, which adds the microphone's sentence

    // nothing after it: no second closing dialog, no corner line
    emit notices.startCannotGoOn({ "again" });
    emit notices.gpuLost({ "later" });
    notices.notePanelCouldNotStart(PanelKind::DockedPanel);
    emit notices.panelCouldNotStart(PanelKind::DockedPanel);
    QCOMPARE(cannot.size(), 1);
    QCOMPARE(losses, 0);
    QCOMPARE(lines, 0);

    // with no way of its own set, there is still a dialog: the losses' way
    int fallback = 0;
    vulkannotice::Listener plain([](const QString&) {},
                                 [&](const vulkannotice::Dialog& dialog, const QString&) {
                                     fallback++;
                                     QCOMPARE(dialog.title, vulkannotice::startCannotGoOnDialog().title);
                                 });
    graphics::VulkanNotices others;
    plain.listenTo(&others);
    others.noteStartCannotGoOn({});
    QCOMPARE(fallback, 1);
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
    // ... and the other closing signal after it shows nothing either: one closing dialog in a run
    emit notices.pictureLost({ "later" });
    QCOMPARE(lost.size(), 1);
    QCOMPARE(lines, 0);
}

void VulkanNoticeTests::testPanelStoppedWords() {
    const vulkannotice::Dialog stopped = vulkannotice::panelStoppedDialog();
    QCOMPARE(stopped.title, QString("A panel stopped responding"));
    QCOMPARE(stopped.body, QString("Darkride needs to close. If this happens again, turn off Vulkan in Developer > "
                                   "Render."));
    QCOMPARE(stopped.button, QString("Close Darkride"));
    // the ONE closing dialog whose setting stays on: it shares no sentence with the others (their body says the
    // setting was turned off, in whatever words VulkanNoticeText.cpp has for it) and never names OpenGL
    const QString othersBody = vulkannotice::gpuLostDialog().body;
    QVERIFY(othersBody.contains("off"));
    QVERIFY(stopped.body != othersBody && !stopped.body.contains(othersBody) && !othersBody.contains(stopped.body));
    QVERIFY(!stopped.body.contains("Darkride turned"));
    QVERIFY(!stopped.body.contains("setting is now off"));
    QVERIFY(!stopped.body.contains("OpenGL"));
    QVERIFY(vulkannotice::pictureLostDialog().body.contains(othersBody));
    QVERIFY(vulkannotice::startCannotGoOnDialog().body.contains(othersBody));
    QVERIFY(!stopped.body.contains("\n"));   // one paragraph of its own; the second is the additions'
    // as it is shown: the microphone's sentence, then the unsaved scripts, in a second paragraph
    const vulkannotice::Dialog shown = vulkannotice::withUnsavedScripts(vulkannotice::withMicrophone(stopped, true),
                                                                        { "seat.js", "door.js" });
    QCOMPARE(shown.body, stopped.body + "\n\nYour microphone is muted. "
                             + vulkannotice::unsavedScriptsLine({ "seat.js", "door.js" }));
    QCOMPARE(shown.title, stopped.title);
    QCOMPARE(shown.button, stopped.button);
}

void VulkanNoticeTests::testPanelStoppedOnce() {
    int lines = 0;
    int cannot = 0;
    QList<QPair<vulkannotice::Dialog, QString>> closing;
    vulkannotice::Listener listener([&](const QString&) { lines++; },
                                    [&](const vulkannotice::Dialog& dialog, const QString& details) {
                                        closing.append({ dialog, details });
                                    });
    listener.setShowStartCannotGoOn([&](const vulkannotice::Dialog&, const QString&) { cannot++; });
    graphics::VulkanNotices notices;
    QVERIFY(!notices.panelStoppedRespondingHasReceiver());   // nothing listening: the app would close with no dialog
    listener.listenTo(&notices);
    QVERIFY(notices.panelStoppedRespondingHasReceiver());

    notices.notePanelStoppedResponding({ "panel: Example", "version: 1.1.5\tbuild" });
    QCOMPARE(closing.size(), 1);
    // through the losses' way of showing (the one that adds the microphone's sentence), with its own words
    QCOMPARE(closing[0].first.title, vulkannotice::panelStoppedDialog().title);
    QCOMPARE(closing[0].first.body, vulkannotice::panelStoppedDialog().body);
    QCOMPARE(closing[0].first.button, QString("Close Darkride"));
    QCOMPARE(closing[0].second, QString("panel: Example\nversion: 1.1.5 build"));

    // nothing after it: the class sends one closing kind, once; sent by hand, still one dialog and no corner line
    notices.notePanelStoppedResponding({ "again" });
    notices.noteGpuLost({ "after" });
    notices.notePictureLost({ "after" });
    notices.noteStartCannotGoOn({ "after" });
    emit notices.panelStoppedResponding({ "by hand" });
    emit notices.gpuLost({ "by hand" });
    notices.notePanelCouldNotStart(PanelKind::DockedPanel);
    emit notices.panelCouldNotStart(PanelKind::WebEntity);
    QCOMPARE(closing.size(), 1);
    QCOMPARE(cannot, 0);
    QCOMPARE(lines, 0);

    // ... and it is not shown after another closing kind either
    QList<QString> titles;
    vulkannotice::Listener second([](const QString&) {},
                                  [&](const vulkannotice::Dialog& dialog, const QString&) { titles.append(dialog.title); });
    graphics::VulkanNotices lostFirst;
    second.listenTo(&lostFirst);
    lostFirst.noteGpuLost({ "first" });
    lostFirst.notePanelStoppedResponding({ "second" });
    emit lostFirst.panelStoppedResponding({ "by hand" });
    QCOMPARE(titles.size(), 1);
    QCOMPARE(titles[0], vulkannotice::gpuLostDialog().title);
}

void VulkanNoticeTests::testPictureLostOnce() {
    QList<QPair<vulkannotice::Dialog, QString>> closing;
    vulkannotice::Listener listener([](const QString&) {},
                                    [&](const vulkannotice::Dialog& dialog, const QString& details) {
                                        closing.append({ dialog, details });
                                    });
    graphics::VulkanNotices notices;
    QVERIFY(!notices.pictureLostHasReceiver());       // nothing listening: the app would close with no dialog
    QVERIFY(!notices.microphoneMutedForThisRun());    // false until the loss's handler says so
    listener.listenTo(&notices);
    QVERIFY(notices.pictureLostHasReceiver());
    QVERIFY(notices.gpuLostHasReceiver());

    notices.notePictureLost({ "step: new window", "card: Example GPU\tname" });
    QCOMPARE(closing.size(), 1);
    QCOMPARE(closing[0].first.title, vulkannotice::pictureLostDialog().title);
    QCOMPARE(closing[0].first.body, vulkannotice::pictureLostDialog().body);
    QCOMPARE(closing[0].second, QString("step: new window\ncard: Example GPU name"));

    notices.noteGpuLost({ "after" });                 // the class sends one of the two, once
    emit notices.gpuLost({ "by hand" });              // ... and by hand the listener still shows one
    emit notices.pictureLost({ "again" });
    QCOMPARE(closing.size(), 1);
}

// A panel that stopped answering (entry 63): a closing kind like the other three. The notices object sends AT MOST
// ONE of the four, ONCE, in a run, whichever is noted first; the details go out as they were given. The object's own
// signals are read here, with no listener: what a dialog does with the signal is the listener's commit.
void VulkanNoticeTests::testPanelStoppedRespondingIsAClosingKind() {
    graphics::VulkanNotices notices;
    QVERIFY(!notices.panelStoppedRespondingHasReceiver());   // nothing listening: the app would close with no dialog
    QList<QStringList> stopped;
    int others = 0;
    int panelLines = 0;
    QObject::connect(&notices, &graphics::VulkanNotices::panelStoppedResponding, &notices,
                     [&](const QStringList& details) { stopped.append(details); });
    QVERIFY(notices.panelStoppedRespondingHasReceiver());
    QVERIFY(!notices.gpuLostHasReceiver());                  // its own signal: the other kinds are still unheard
    QVERIFY(!notices.pictureLostHasReceiver());
    QVERIFY(!notices.startCannotGoOnHasReceiver());
    QObject::connect(&notices, &graphics::VulkanNotices::gpuLost, &notices, [&](const QStringList&) { others++; });
    QObject::connect(&notices, &graphics::VulkanNotices::pictureLost, &notices, [&](const QStringList&) { others++; });
    QObject::connect(&notices, &graphics::VulkanNotices::startCannotGoOn, &notices, [&](const QStringList&) { others++; });
    QObject::connect(&notices, &graphics::VulkanNotices::panelCouldNotStart, &notices, [&](PanelKind) { panelLines++; });

    const QStringList given { "step: a panel's frame", "panel: a Web entity's" };
    notices.notePanelStoppedResponding(given);
    QCOMPARE(stopped.size(), 1);
    QCOMPARE(stopped[0], given);

    // once: not a second time, and no other closing kind and no panel line after it
    notices.notePanelStoppedResponding({ "again" });
    notices.noteGpuLost({ "after" });
    notices.notePictureLost({ "after" });
    notices.noteStartCannotGoOn({ "after" });
    notices.notePanelCouldNotStart(PanelKind::WebEntity);
    QCOMPARE(stopped.size(), 1);
    QCOMPARE(others, 0);
    QCOMPARE(panelLines, 0);

    // the other way round: after another closing kind it is not sent (positive control: that kind was)
    graphics::VulkanNotices second;
    int lost = 0;
    int late = 0;
    QObject::connect(&second, &graphics::VulkanNotices::gpuLost, &second, [&](const QStringList&) { lost++; });
    QObject::connect(&second, &graphics::VulkanNotices::panelStoppedResponding, &second, [&](const QStringList&) { late++; });
    second.noteGpuLost({ "first" });
    second.notePanelStoppedResponding({ "late" });
    QCOMPARE(lost, 1);
    QCOMPARE(late, 0);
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

// a name from a world is shown as one short plain line in quotes
void VulkanNoticeTests::testShownName() {
    const QChar open(0x201C), close(0x201D), ellipsis(0x2026);
    QCOMPARE(shownname::plain("seat.js"), QString("seat.js"));
    QCOMPARE(shownname::quoted("seat.js"), open + QString("seat.js") + close);
    QCOMPARE(shownname::quoted(""), QString());
    QCOMPARE(shownname::quoted(QString(" \n") + QChar(0x200B)), QString());   // nothing left to show

    // a tag stays as written (the label is plain text); a line break and a tab part words; a direction override, a
    // zero-width joiner and an escape character leave nothing behind
    const QString odd = QString("<b>a</b>\nb\tc") + QChar(0x202E) + "d" + QChar(0x200D) + "e" + QChar(0x1b) + "[1m";
    QCOMPARE(shownname::plain(odd), QString("<b>a</b> b cde [1m"));

    // 300 characters with all of that: one line, capped, start and end kept around one ellipsis
    const QString longName = odd + QString(300, 'x') + "name.js";
    const QString cut = shownname::plain(longName);
    QCOMPARE(cut.size(), shownname::MAX_LENGTH);
    QCOMPARE(cut.count(ellipsis), 1);
    QVERIFY(cut.startsWith("<b>a</b> b cde [1m"));
    QVERIFY(cut.endsWith("name.js"));
    for (const QChar c : cut) {
        QVERIFY(c.isPrint());
    }
    QCOMPARE(shownname::plain(QString(shownname::MAX_LENGTH, 'y')), QString(shownname::MAX_LENGTH, 'y'));   // fits

    // characters outside the first plane count as one each and are never cut in half
    const QString face = QString(QChar(0xD83D)) + QChar(0xDE00);
    QString faces;
    for (int i = 0; i < 60; i++) {
        faces += face;
    }
    const QString cutFaces = shownname::plain(faces);
    QCOMPARE(int(cutFaces.toUcs4().size()), shownname::MAX_LENGTH);
    QCOMPARE(cutFaces.count(face), shownname::MAX_LENGTH - 1);

    // a name's own double quotes can't close the quotes it stands in
    QCOMPARE(shownname::quoted(QString("a") + close + " was saved. " + open + "b\"c"),
             open + QString("a' was saved. 'b'c") + close);

    QCOMPARE(shownname::plain(QString("a") + QChar(0x201E) + QChar(0x201F) + QChar(0x2033) + QChar(0xFF02) + "b"),
             QString("a''''b"));   // the look-alikes too

    // a script in a thing's own field: only the thing's name is inside the quotes
    QCOMPARE(shownname::scriptIn("Cube", false), QString("the script in ") + open + "Cube" + close);
    QCOMPARE(shownname::scriptIn("Cube", true), QString("the server script in ") + open + "Cube" + close);
    QCOMPARE(shownname::scriptIn(QString(QChar(0x202E)), false), QString("a script"));
    const QString inLong = shownname::scriptIn(longName, true);
    QVERIFY(inLong.startsWith(QString("the server script in ") + open));
    QCOMPARE(inLong.size(), int(QString("the server script in ").size()) + shownname::MAX_LENGTH + 2);
}

// the closing dialogs' last sentence: one script named, several counted, none = the dialog as it was
void VulkanNoticeTests::testUnsavedScriptsLine() {
    const QChar open(0x201C), close(0x201D);
    QCOMPARE(vulkannotice::unsavedScriptsLine({}), QString());
    // the names come worded by the Code panel (shownname::quoted or scriptIn)
    QCOMPARE(vulkannotice::unsavedScriptsLine({ shownname::quoted("seat.js") }),
             QString("Unsaved changes to ") + open + "seat.js" + close + " will be lost.");
    QCOMPARE(vulkannotice::unsavedScriptsLine({ shownname::scriptIn("Cube", false) }),
             QString("Unsaved changes to the script in ") + open + "Cube" + close + " will be lost.");
    QCOMPARE(vulkannotice::unsavedScriptsLine({ "seat.js", "door.js", "" }),
             QString("Unsaved changes to 3 scripts will be lost."));
    QCOMPARE(vulkannotice::unsavedScriptsLine({ "" }),
             QString("Unsaved changes to 1 script will be lost."));   // a name with nothing to show

    const vulkannotice::Dialog lost = vulkannotice::gpuLostDialog();
    const vulkannotice::Dialog same = vulkannotice::withUnsavedScripts(lost, {});
    QCOMPARE(same.body, lost.body);
    const vulkannotice::Dialog told = vulkannotice::withUnsavedScripts(lost, { shownname::quoted("a\nb") });
    QCOMPARE(told.title, lost.title);
    QCOMPARE(told.button, lost.button);
    QVERIFY(told.body.startsWith(lost.body + "\n\nUnsaved changes to "));   // last, never first; a paragraph of its own
    QCOMPARE(told.body.count('\n'), 2);   // the paragraph break and nothing a name brought
    // after the microphone's sentence it goes on in the same paragraph: one break in the body
    const vulkannotice::Dialog both = vulkannotice::withUnsavedScripts(vulkannotice::withMicrophone(lost, true),
                                                                       { shownname::quoted("seat.js") });
    QVERIFY(both.body.contains("Your microphone is muted. Unsaved changes to "));
    QCOMPARE(both.body.count('\n'), 2);
}
