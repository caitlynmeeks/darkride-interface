//
//  VulkanSettingTests.cpp
//  tests/vulkan-setting/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "VulkanSettingTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QSettings>
#include <QtCore/QThread>
#include <QtTest/QSignalSpy>

#include <BuildInfo.h>
#include <SettingHandle.h>
#include <DependencyManager.h>
#include <SettingInterface.h>
#include <SettingManager.h>

#include <graphics/VulkanSetting.h>
#include <scripting/SettingsScriptingInterface.h>

QTEST_GUILESS_MAIN(VulkanSettingTests)

namespace {

// The key as VulkanSetting.cpp stores it. The header keeps it from the menu, so the test names it itself, and
// testTheTickIsStoredWithTheVersion proves this is the key the setter writes.
const QString TICK_KEY = QStringLiteral("private/graphicsVulkanTickedForVersion");

QString storedTick() {
    return Setting::Handle<QString>(TICK_KEY, QString()).get();
}

void spellings() {
    QTest::addColumn<QString>("key");
    QTest::newRow("as stored") << QStringLiteral("private/graphicsVulkanTickedForVersion");
    QTest::newRow("another case") << QStringLiteral("PRIVATE/GraphicsVulkanTickedForVersion");
    QTest::newRow("backslashes and extra slashes") << QStringLiteral("\\private\\\\graphicsVulkanTickedForVersion/");
}

}   // namespace

// The settings go to a temporary folder of the test's own, under names that are not the app's. If that cannot be
// shown, no test writes anything.
void VulkanSettingTests::initTestCase() {
    QVERIFY(_settingsFolder.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("DarkrideTests"));
    QCoreApplication::setApplicationName(QStringLiteral("vulkan-setting-tests"));
    qunsetenv("XDG_CONFIG_HOME");
    qputenv("TIVOLI_APP_DATA_DIR", _settingsFolder.path().toLocal8Bit());
    Setting::init();
    const QString file = QSettings().fileName();
    _walled = file.startsWith(_settingsFolder.path());
    QVERIFY2(_walled, qPrintable(QStringLiteral("the settings file is outside the test's folder: ") + file));
}

void VulkanSettingTests::init() {
    if (!_walled) {
        QSKIP("the settings are not in the test's own folder");
    }
    Setting::Handle<QString>(TICK_KEY, QString()).set(QString());
    QVERIFY(storedTick().isEmpty());
}

void VulkanSettingTests::testOfferedOnThisPlatform() {
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // the Mac with Qt 6: its panels step is in (master plan entry 61), so the item is offered. Pinned BY VALUE.
    QVERIFY(graphics::PANELS_DRAWN_IN_VULKAN);
    QVERIFY(graphics::vulkanSettingOffered());
#elif defined(Q_OS_MAC) || defined(Q_OS_WIN)
    // offered only where the panels and menus are drawn in Vulkan. Pinned BY VALUE until a platform's lift (the
    // lift's commit changes these two lines and adds the row for the platform lifted): Windows until its step
    // (entry 63), and the Mac with Qt 5, which has none.
    QVERIFY(!graphics::PANELS_DRAWN_IN_VULKAN);
    QVERIFY(!graphics::vulkanSettingOffered());
#else
    QVERIFY(!graphics::vulkanSettingOffered());
#endif
}

void VulkanSettingTests::testTheTickIsStoredWithTheVersion() {
    QVERIFY(!BuildInfo::VERSION.isEmpty());
    QVERIFY(!graphics::vulkanSettingTicked());

    graphics::setVulkanSettingTicked(true);
    QVERIFY(graphics::vulkanSettingTicked());
    QCOMPARE(storedTick(), BuildInfo::VERSION);     // the key named above is the one the setter writes

    graphics::setVulkanSettingTicked(false);
    QVERIFY(!graphics::vulkanSettingTicked());
    QVERIFY(storedTick().isEmpty());
}

void VulkanSettingTests::testATickFromAnotherVersionIsNoTick() {
    Setting::Handle<QString>(TICK_KEY, QString()).set(BuildInfo::VERSION + QStringLiteral("-another"));
    QVERIFY(!storedTick().isEmpty());
    QVERIFY(!graphics::vulkanSettingTicked());
}

void VulkanSettingTests::testAScriptCannotTick_data() {
    spellings();
}

void VulkanSettingTests::testAScriptCannotTick() {
    QFETCH(QString, key);
    SettingsScriptingInterface::getInstance()->setValue(key, BuildInfo::VERSION);
    QVERIFY(storedTick().isEmpty());
    QVERIFY(!graphics::vulkanSettingTicked());
}

void VulkanSettingTests::testAScriptCannotUntick_data() {
    spellings();
}

void VulkanSettingTests::testAScriptCannotUntick() {
    QFETCH(QString, key);
    graphics::setVulkanSettingTicked(true);
    SettingsScriptingInterface::getInstance()->setValue(key, QString());
    SettingsScriptingInterface::getInstance()->setValue(key, QStringLiteral("0"));
    QCOMPARE(storedTick(), BuildInfo::VERSION);
    QVERIFY(graphics::vulkanSettingTicked());
}

void VulkanSettingTests::testTheStartNoticeIsNone() {
    const graphics::BackendStartNotice notice = graphics::backendStartNotice();
    QVERIFY(notice.kind == graphics::BackendStartNotice::Kind::None);
    QVERIFY(notice.details.isEmpty());
    // what the start's decision sets is what the menu is answered, kind and details, until it is set again
    graphics::setBackendStartNotice(graphics::BackendStartNotice::Kind::HungLastTime, { QStringLiteral("Step: view") });
    QVERIFY(graphics::backendStartNotice().kind == graphics::BackendStartNotice::Kind::HungLastTime);
    QCOMPARE(graphics::backendStartNotice().details, QStringList({ QStringLiteral("Step: view") }));
    graphics::setBackendStartNotice(graphics::BackendStartNotice::Kind::None, QStringList());
    QVERIFY(graphics::backendStartNotice().kind == graphics::BackendStartNotice::Kind::None);
    QVERIFY(graphics::backendStartNotice().details.isEmpty());
}

void VulkanSettingTests::testNoticesShadersDrawnPlain() {
    graphics::VulkanNotices notices;
    QSignalSpy spy(&notices, &graphics::VulkanNotices::shadersDrewPlain);
    QCOMPARE(notices.shadersDrawnPlainCount(), 0);

    notices.noteShadersDrawnPlain(2);
    QCOMPARE(notices.shadersDrawnPlainCount(), 2);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toInt(), 2);

    notices.noteShadersDrawnPlain(5);       // still above zero: the count moves, no second signal
    QCOMPARE(notices.shadersDrawnPlainCount(), 5);
    QCOMPARE(spy.count(), 1);

    notices.noteShadersDrawnPlain(0);       // an arrival: back to zero arms it again
    QCOMPARE(notices.shadersDrawnPlainCount(), 0);
    notices.noteShadersDrawnPlain(1);
    QCOMPARE(spy.count(), 2);
}

void VulkanSettingTests::testNoticesGpuLostOnce() {
    graphics::VulkanNotices notices;
    QSignalSpy spy(&notices, &graphics::VulkanNotices::gpuLost);
    notices.noteGpuLost({ QStringLiteral("a card"), QStringLiteral("a driver") });
    notices.noteGpuLost({ QStringLiteral("again") });
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toStringList().size(), 2);
}

void VulkanSettingTests::testNoticesPictureLostOnce() {
    graphics::VulkanNotices notices;
    QSignalSpy spy(&notices, &graphics::VulkanNotices::pictureLost);
    notices.notePictureLost({ QStringLiteral("a place") });
    notices.notePictureLost({ QStringLiteral("again") });
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toStringList().size(), 1);
}

// after a loss of one kind, a loss of the other kind sends nothing either: one closing dialog in a run
void VulkanSettingTests::testOneLossOfEitherKindInARun() {
    {
        graphics::VulkanNotices notices;
        QSignalSpy gpu(&notices, &graphics::VulkanNotices::gpuLost);
        QSignalSpy picture(&notices, &graphics::VulkanNotices::pictureLost);
        notices.noteGpuLost({});
        notices.notePictureLost({});
        QCOMPARE(gpu.count(), 1);
        QCOMPARE(picture.count(), 0);
    }
    {
        graphics::VulkanNotices notices;
        QSignalSpy gpu(&notices, &graphics::VulkanNotices::gpuLost);
        QSignalSpy picture(&notices, &graphics::VulkanNotices::pictureLost);
        notices.notePictureLost({});
        notices.noteGpuLost({});
        QCOMPARE(picture.count(), 1);
        QCOMPARE(gpu.count(), 0);
    }
}

void VulkanSettingTests::testALossHasAReceiverOnlyWhenConnected() {
    graphics::VulkanNotices notices;
    QVERIFY(!notices.gpuLostHasReceiver());
    QVERIFY(!notices.pictureLostHasReceiver());
    QObject receiver;
    connect(&notices, &graphics::VulkanNotices::gpuLost, &receiver, [](const QStringList&) {});
    QVERIFY(notices.gpuLostHasReceiver());
    QVERIFY(!notices.pictureLostHasReceiver());
    connect(&notices, &graphics::VulkanNotices::pictureLost, &receiver, [](const QStringList&) {});
    QVERIFY(notices.pictureLostHasReceiver());
    // the start that cannot go on: its own signal's receiver, not the losses'
    QVERIFY(!notices.startCannotGoOnHasReceiver());
    connect(&notices, &graphics::VulkanNotices::startCannotGoOn, &receiver, [](const QStringList&) {});
    QVERIFY(notices.startCannotGoOnHasReceiver());
}

// false in a new object and after either loss was noted; true only once its own note was called
void VulkanSettingTests::testTheMicrophoneFactIsSetOnlyByItsNote() {
    graphics::VulkanNotices notices;
    QVERIFY(!notices.microphoneMutedForThisRun());
    notices.noteGpuLost({});
    notices.notePictureLost({});
    notices.noteShadersDrawnPlain(3);
    QVERIFY(!notices.microphoneMutedForThisRun());
    notices.noteMicrophoneMutedForThisRun();
    QVERIFY(notices.microphoneMutedForThisRun());
}

void VulkanSettingTests::testLossDetailsAreCappedAndPlain() {
    const QString longName = QString(500, QLatin1Char('x'));
    const QString dirty = QStringLiteral("a card\nwith a second line\tand a tab") + QChar(0x1b) + QStringLiteral("[31m") + QChar(0x202e);
    const QStringList details = graphics::lossDetails(QStringLiteral("the frame's hand-over to the GPU"), -4, dirty, longName);
    QCOMPARE(details.size(), 4);
    for (const QString& line : details) {
        QVERIFY(line.size() <= 120);
        for (const QChar character : line) {
            QVERIFY2(character.isPrint(), qPrintable(line));
        }
        QVERIFY(!line.contains(QLatin1Char('\n')));
    }
    QCOMPARE(details.at(0), QStringLiteral("Where: the frame's hand-over to the GPU"));
    QCOMPARE(details.at(1), QStringLiteral("Result: -4"));
    QVERIFY(details.at(2).startsWith(QStringLiteral("Graphics card: a card with a second line and a tab")));
    QCOMPARE(details.at(3).size(), 120);
    // no card and no driver known: their lines are left out, never empty
    QCOMPARE(graphics::lossDetails(QStringLiteral("a place"), 0, QString(), QStringLiteral("  ")).size(), 2);
}

// the untick is in the settings FILE when the function returns: read as bytes, not through the settings' own cache
void VulkanSettingTests::testTheUntickIsSavedAtOnce() {
    const QByteArray version = BuildInfo::VERSION.toUtf8();
    const auto fileBytes = [] {
        QFile file(QSettings().fileName());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    graphics::setVulkanSettingTicked(true);
    QVERIFY(graphics::vulkanSettingTicked());
    // the tick itself on disk first (the settings' writer run now, as the function under test runs it), so the
    // second reading below shows a change of the file and not a tick that never reached it
    auto manager = DependencyManager::get<Setting::Manager>();
    QVERIFY(manager);
    QVERIFY(QMetaObject::invokeMethod(manager.data(), "saveAll", manager->thread() == QThread::currentThread()
                                                                      ? Qt::DirectConnection : Qt::BlockingQueuedConnection));
    const QByteArray ticked = fileBytes();
    QVERIFY2(ticked.contains("graphicsVulkanTickedForVersion"), ticked.constData());
    QVERIFY2(ticked.contains(version), ticked.constData());

    graphics::untickVulkanSettingAndSave();
    QVERIFY(!graphics::vulkanSettingTicked());
    const QByteArray unticked = fileBytes();
    QVERIFY2(!unticked.contains(version), unticked.constData());
}

// A SECOND HANDLE on the tick's key, as the settings library is: the untick is read by a fresh handle and is in the
// file; a handle that stored the tick before the untick still answers from a copy of its own, and SAVES THAT COPY
// AGAIN WHEN IT ENDS (Setting::Interface::deinit): after the settings' next write the tick is back in the file.
// The library has no "the untick beats a second writer". So the app keeps no handle on this key past the call
// that made it: tests/vulkan-start-decision, testNoHandleOnTheTickOrTheMarkOutlivesItsCall, pins that.
void VulkanSettingTests::testAHandleThatOutlivesTheUntickStoresTheTickAgain() {
    const QByteArray version = BuildInfo::VERSION.toUtf8();
    const auto fileBytes = [] {
        QFile file(QSettings().fileName());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const auto saveAll = [] {
        auto manager = DependencyManager::get<Setting::Manager>();
        return manager && QMetaObject::invokeMethod(manager.data(), "saveAll", manager->thread() == QThread::currentThread()
                                                                                 ? Qt::DirectConnection : Qt::BlockingQueuedConnection);
    };
    QVERIFY(!graphics::vulkanSettingTicked());                         // the first read: off
    {
        Setting::Handle<QString> another(TICK_KEY, QString());
        another.set(BuildInfo::VERSION);                               // stored behind the first reader's back
        QVERIFY(graphics::vulkanSettingTicked());                      // control: the other handle's value counts
        QVERIFY(saveAll());
        QVERIFY(fileBytes().contains(version));                        // control: the tick is on disk before the untick
        graphics::untickVulkanSettingAndSave();
        QVERIFY(Setting::Handle<QString>(TICK_KEY, QString()).get().isEmpty());   // a fresh handle
        QVERIFY(!graphics::vulkanSettingTicked());
        QVERIFY(!fileBytes().contains(version));                       // the untick is in the file
        QCOMPARE(another.get(), BuildInfo::VERSION);                   // the old handle: its own copy still
    }                                                                  // the old handle ends here and saves its copy
    QVERIFY(saveAll());                                                // the settings' next write
    QVERIFY(fileBytes().contains(version));                            // THE TICK IS BACK IN THE FILE
    QVERIFY(graphics::vulkanSettingTicked());
    graphics::untickVulkanSettingAndSave();                            // the rows after this one start unticked
    QVERIFY(!fileBytes().contains(version));
    QVERIFY(!graphics::vulkanSettingTicked());
}

void VulkanSettingTests::testTheExitCodeAfterALoss() {
    QCOMPARE(graphics::EXIT_CODE_AFTER_LOSS, 44);
}

// a start that cannot go on is a closing kind: once, never after a loss, and no loss after it
void VulkanSettingTests::testStartCannotGoOnIsAClosingKind() {
    {
        graphics::VulkanNotices notices;
        QSignalSpy cannotGoOn(&notices, &graphics::VulkanNotices::startCannotGoOn);
        QSignalSpy gpuLost(&notices, &graphics::VulkanNotices::gpuLost);
        QSignalSpy pictureLost(&notices, &graphics::VulkanNotices::pictureLost);
        notices.noteStartCannotGoOn({ "step: panels" });
        notices.noteStartCannotGoOn({ "again" });
        notices.noteGpuLost({ "later" });
        notices.notePictureLost({ "later" });
        QCOMPARE(cannotGoOn.count(), 1);
        QCOMPARE(cannotGoOn[0][0].toStringList(), QStringList({ "step: panels" }));
        QCOMPARE(gpuLost.count(), 0);
        QCOMPARE(pictureLost.count(), 0);
    }
    {
        graphics::VulkanNotices notices;
        QSignalSpy cannotGoOn(&notices, &graphics::VulkanNotices::startCannotGoOn);
        notices.noteGpuLost({ "first" });
        notices.noteStartCannotGoOn({ "after a loss" });
        QCOMPARE(cannotGoOn.count(), 0);
    }
}

// many failed panels, many callers: one signal in a session, with the first one's kind, and none after a closing signal
void VulkanSettingTests::testPanelCouldNotStartOnceASession() {
    // Qt 5's QSignalSpy keeps a signal's argument only when its type is registered under the spelling the signal
    // uses (Qt 6 finds a Q_ENUM by itself): without this line the spy holds an empty value on Qt 5 and the kind reads
    // as the enum's first, DockedPanel. Test code only: the app's one connection to this signal is direct, on the
    // main thread (ui/VulkanNoticeText.cpp), and needs no registration.
    qRegisterMetaType<graphics::VulkanNotices::PanelKind>("graphics::VulkanNotices::PanelKind");
    {
        graphics::VulkanNotices notices;
        QSignalSpy panel(&notices, &graphics::VulkanNotices::panelCouldNotStart);
        using PanelKind = graphics::VulkanNotices::PanelKind;
        for (int i = 0; i < 20; ++i) {
            notices.notePanelCouldNotStart(i == 0 ? PanelKind::WebEntity : PanelKind::DockedPanel);
        }
        QCOMPARE(panel.count(), 1);
        QCOMPARE(panel[0].size(), 1);        // the kind, and nothing else
        QCOMPARE(panel[0][0].value<PanelKind>(), PanelKind::WebEntity);   // the first that failed
        // it is not a closing kind: a loss after it is still told
        QSignalSpy gpuLost(&notices, &graphics::VulkanNotices::gpuLost);
        notices.noteGpuLost({ "later" });
        QCOMPARE(gpuLost.count(), 1);
    }
    {
        // the other order: a docked panel first, a Web entity after it
        using PanelKind = graphics::VulkanNotices::PanelKind;
        graphics::VulkanNotices notices;
        QSignalSpy panel(&notices, &graphics::VulkanNotices::panelCouldNotStart);
        notices.notePanelCouldNotStart(PanelKind::DockedPanel);
        notices.notePanelCouldNotStart(PanelKind::WebEntity);
        QCOMPARE(panel.count(), 1);
        QCOMPARE(panel[0][0].value<PanelKind>(), PanelKind::DockedPanel);
    }
    {
        graphics::VulkanNotices notices;
        QSignalSpy panel(&notices, &graphics::VulkanNotices::panelCouldNotStart);
        notices.notePictureLost({ "first" });
        notices.notePanelCouldNotStart(graphics::VulkanNotices::PanelKind::DockedPanel);
        QCOMPARE(panel.count(), 0);
    }
}
