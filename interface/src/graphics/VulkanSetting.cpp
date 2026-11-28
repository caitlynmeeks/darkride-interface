//
//  VulkanSetting.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-20.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See VulkanSetting.h. No object with a constructor lives at file scope here: a start that never asks runs nothing
//  of this file.
//
#include "VulkanSetting.h"

#include <QtCore/QMetaMethod>

#if DARKRIDE_VULKAN_SETTING
#include <QtCore/QDebug>
#include <QtCore/QString>
#include <QtCore/QThread>

#include <BuildInfo.h>
#include <DependencyManager.h>
#include <SettingHandle.h>
#include <SettingManager.h>
#endif

// The build option, written into the program file in BOTH states, so the package step reads a positive answer either
// way and refuses a program that shows neither. Kept by the linker although nothing refers to it: "used" (on macOS it
// also stops dead-stripping) and, for MSVC's /OPT:REF in release builds, the /include line. Nothing reads it while
// the app runs.
extern "C" {
#if defined(_MSC_VER)
#pragma comment(linker, "/include:darkrideBuildSwitchVulkanSetting")
extern const char darkrideBuildSwitchVulkanSetting[];
#if DARKRIDE_VULKAN_SETTING
const char darkrideBuildSwitchVulkanSetting[] = "DARKRIDE-BUILD-SWITCH VULKAN_SETTING=1";
#else
const char darkrideBuildSwitchVulkanSetting[] = "DARKRIDE-BUILD-SWITCH VULKAN_SETTING=0";
#endif
#else
extern const char darkrideBuildSwitchVulkanSetting[];
#if DARKRIDE_VULKAN_SETTING
__attribute__((used)) const char darkrideBuildSwitchVulkanSetting[] = "DARKRIDE-BUILD-SWITCH VULKAN_SETTING=1";
#else
__attribute__((used)) const char darkrideBuildSwitchVulkanSetting[] = "DARKRIDE-BUILD-SWITCH VULKAN_SETTING=0";
#endif
#endif
}

#if DARKRIDE_VULKAN_SETTING

namespace {

// Under the settings' private group, which no script may write (SettingsScriptingInterface::setValue). The value is
// the version of the app that stored the tick; no value, an empty one, or another version's, is no tick.
// NO HANDLE ON THIS KEY MAY OUTLIVE THE CALL THAT MADE IT: a settings handle answers from a copy of its own and
// saves that copy again when it ends (Setting::Interface::deinit), so one kept across an untick would store the
// tick again. Every handle below is a local of one function; this file alone names the key
// (tests/vulkan-start-decision, testNoHandleOnTheTickOrTheMarkOutlivesItsCall).
const char* const TICK_KEY = "private/graphicsVulkanTickedForVersion";

}   // namespace

bool graphics::vulkanSettingOffered() {
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    return PANELS_DRAWN_IN_VULKAN;
#else
    return false;
#endif
}

bool graphics::vulkanSettingTicked() {
    const QString storedFor = Setting::Handle<QString>(QString::fromLatin1(TICK_KEY), QString()).get();
    return !storedFor.isEmpty() && storedFor == BuildInfo::VERSION;
}

void graphics::setVulkanSettingTicked(bool ticked) {
    Setting::Handle<QString> tick(QString::fromLatin1(TICK_KEY), QString());
    if (ticked) {
        tick.set(BuildInfo::VERSION);
    } else {
        // An empty value, not a removed key: for a few seconds after a removal a new handle still reads the value
        // last written to the settings file, and the menu would show the box ticked again.
        tick.set(QString());
    }
}

void graphics::untickVulkanSettingAndSave() {
    Setting::Handle<QString> tick(QString::fromLatin1(TICK_KEY), QString());
    tick.set(QString());   // an empty value, as setVulkanSettingTicked(false) stores (see there)
    // SAVED NOW: the settings' writer keeps changes for up to five seconds before it writes the file. Its own
    // "write what is waiting" step is run now, on its own thread, and waited for (a slot run by name: nothing in the
    // settings library changes). Where the writer lives on this thread (a test), it runs in line.
    auto manager = DependencyManager::get<Setting::Manager>();
    if (manager) {
        const Qt::ConnectionType how = manager->thread() == QThread::currentThread() ? Qt::DirectConnection
                                                                                       : Qt::BlockingQueuedConnection;
        if (!QMetaObject::invokeMethod(manager.data(), "saveAll", how)) {
            qWarning() << "Use Vulkan (experimental): the untick could not be saved at once; it is saved with the settings' next write";
        }
    }
}

#else   // the setting is not in this build: nothing is named, read or stored

bool graphics::vulkanSettingOffered() {
    return false;
}

bool graphics::vulkanSettingTicked() {
    return false;
}

void graphics::setVulkanSettingTicked(bool) {
}

void graphics::untickVulkanSettingAndSave() {
}

#endif

QStringList graphics::lossDetails(const QString& place, int result, const QString& card, const QString& driver) {
    static const int MAX_CHARACTERS = 120;
    const auto plainLine = [](const QString& label, const QString& text) {
        QString line = label;
        for (const QChar character : text) {
            line += character.isPrint() ? character : QLatin1Char(' ');
        }
        return line.simplified().left(MAX_CHARACTERS);
    };
    QStringList details;
    details << plainLine(QStringLiteral("Where: "), place);
    details << plainLine(QStringLiteral("Result: "), QString::number(result));
    if (!card.trimmed().isEmpty()) {
        details << plainLine(QStringLiteral("Graphics card: "), card);
    }
    if (!driver.trimmed().isEmpty()) {
        details << plainLine(QStringLiteral("Driver: "), driver);
    }
    return details;   // four lines at most, by construction
}

namespace {
// the start's one notice: made at the first call, never at launch; the main thread's alone
graphics::BackendStartNotice& startNotice() {
    static graphics::BackendStartNotice notice;
    return notice;
}
}

graphics::BackendStartNotice graphics::backendStartNotice() {
    return startNotice();
}

void graphics::setBackendStartNotice(BackendStartNotice::Kind kind, const QStringList& details) {
    startNotice().kind = kind;
    startNotice().details = details;
}

graphics::VulkanNotices::VulkanNotices(QObject* parent) : QObject(parent) {
}

void graphics::VulkanNotices::noteShadersDrawnPlain(int count) {
    const bool leftZero = (_shadersDrawnPlain == 0 && count > 0);
    _shadersDrawnPlain = count > 0 ? count : 0;
    if (leftZero) {
        emit shadersDrewPlain(_shadersDrawnPlain);
    }
}

void graphics::VulkanNotices::noteGpuLost(const QStringList& details) {
    if (_lossSent) {
        return;
    }
    _lossSent = true;
    emit gpuLost(details);
}

void graphics::VulkanNotices::notePictureLost(const QStringList& details) {
    if (_lossSent) {
        return;
    }
    _lossSent = true;
    emit pictureLost(details);
}

void graphics::VulkanNotices::noteStartCannotGoOn(const QStringList& details) {
    if (_lossSent) {
        return;
    }
    _lossSent = true;
    emit startCannotGoOn(details);
}

void graphics::VulkanNotices::notePanelStoppedResponding(const QStringList& details) {
    if (_lossSent) {
        return;
    }
    _lossSent = true;
    emit panelStoppedResponding(details);
}

void graphics::VulkanNotices::notePanelCouldNotStart(PanelKind kind) {
    if (_lossSent || _panelCouldNotStartSent) {
        return;
    }
    _panelCouldNotStartSent = true;
    emit panelCouldNotStart(kind);
}

bool graphics::VulkanNotices::shadersDrewPlainHasReceiver() const {
    return isSignalConnected(QMetaMethod::fromSignal(&VulkanNotices::shadersDrewPlain));
}

bool graphics::VulkanNotices::gpuLostHasReceiver() const {
    return isSignalConnected(QMetaMethod::fromSignal(&VulkanNotices::gpuLost));
}

bool graphics::VulkanNotices::pictureLostHasReceiver() const {
    return isSignalConnected(QMetaMethod::fromSignal(&VulkanNotices::pictureLost));
}

bool graphics::VulkanNotices::startCannotGoOnHasReceiver() const {
    return isSignalConnected(QMetaMethod::fromSignal(&VulkanNotices::startCannotGoOn));
}

bool graphics::VulkanNotices::panelStoppedRespondingHasReceiver() const {
    return isSignalConnected(QMetaMethod::fromSignal(&VulkanNotices::panelStoppedResponding));
}

graphics::VulkanNotices* graphics::vulkanNotices() {
    static VulkanNotices* const notices = new VulkanNotices();   // made at the first call, never at launch
    return notices;
}
