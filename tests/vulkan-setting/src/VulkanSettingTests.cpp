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
#include <QtCore/QSettings>
#include <QtTest/QSignalSpy>

#include <BuildInfo.h>
#include <SettingHandle.h>
#include <SettingInterface.h>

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
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    QVERIFY(graphics::vulkanSettingOffered());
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
