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

#if DARKRIDE_VULKAN_SETTING
#include <QtCore/QDebug>
#include <QtCore/QString>

#include <BuildInfo.h>
#include <SettingHandle.h>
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
const char* const TICK_KEY = "private/graphicsVulkanTickedForVersion";

// A fixed sentence: nothing from a driver or a device goes into it.
const char* const TICKED_IN_THIS_BUILD_LINE =
    "Use Vulkan (experimental) was ticked and stored. This build has no Vulkan backend yet: the next start still "
    "draws with OpenGL.";

}   // namespace

bool graphics::vulkanSettingOffered() {
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    return true;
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
        qWarning().noquote() << TICKED_IN_THIS_BUILD_LINE;
    } else {
        // An empty value, not a removed key: for a few seconds after a removal a new handle still reads the value
        // last written to the settings file, and the menu would show the box ticked again.
        tick.set(QString());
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

#endif

graphics::BackendStartNotice graphics::backendStartNotice() {
    return BackendStartNotice();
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
    if (_gpuLostSent) {
        return;
    }
    _gpuLostSent = true;
    emit gpuLost(details);
}
