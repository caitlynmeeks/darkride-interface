//
//  GraphicsBackendChoice.cpp
//  interface/src/graphics
//
//  Created by rendering (Darkride) on 2026-11-17.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  See GraphicsBackendChoice.h.
//
#include "GraphicsBackendChoice.h"

#ifndef DARKRIDE_VULKAN_BACKEND
#error "DARKRIDE_VULKAN_BACKEND is defined as 0 or 1 by interface/CMakeLists.txt"
#endif

#include <QtCore/QDebug>
#include <QtCore/QElapsedTimer>
#include <QtCore/QStringList>

#if DARKRIDE_VULKAN_BACKEND
#include <vk/Loader.h>
#include <gpu/vk/VKCompiledIn.h>
#else
#include <cstdio>
#endif

// The build option "this build can run Vulkan", written into the program file in BOTH states (as VulkanSetting.cpp
// does for the setting's option), so the package step reads a positive answer either way and refuses a program that
// shows neither. Nothing reads it while the app runs.
extern "C" {
#if defined(_MSC_VER)
#pragma comment(linker, "/include:darkrideBuildSwitchVulkanBackend")
extern const char darkrideBuildSwitchVulkanBackend[];
#if DARKRIDE_VULKAN_BACKEND
const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=1";
#else
const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=0";
#endif
#else
extern const char darkrideBuildSwitchVulkanBackend[];
#if DARKRIDE_VULKAN_BACKEND
__attribute__((used)) const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=1";
#else
__attribute__((used)) const char darkrideBuildSwitchVulkanBackend[] = "DARKRIDE-BUILD-SWITCH VULKAN_BACKEND=0";
#endif
#endif
}

namespace {

QString& choiceLine() {
    static QString line = QStringLiteral("Graphics backend: OpenGL");   // made at the first call, never at launch
    return line;
}

}   // namespace

QString graphics::backendChoiceLine() {
    return choiceLine();
}

void graphics::backendCouldNotStart() {
    choiceLine() = choiceLine() + QStringLiteral("; it could not start for the view: OpenGL");
    qWarning().noquote() << choiceLine();
}

void graphics::chooseBackend(const QString& asked) {
    if (asked.isEmpty()) {
        return;   // nothing asked: OpenGL, and nothing of Vulkan is touched
    }
    if (asked.compare(QLatin1String("opengl"), Qt::CaseInsensitive) == 0) {
        return;
    }
    if (asked.compare(QLatin1String("vulkan"), Qt::CaseInsensitive) != 0) {
        choiceLine() = QStringLiteral("Graphics backend: OpenGL (the backend asked for is not one this client knows: opengl or vulkan)");
        qInfo().noquote() << choiceLine();
        return;
    }

#if !DARKRIDE_VULKAN_BACKEND
    // Vulkan asked of a build that cannot run it: refused here, the one place the asking is read (the start option
    // and the DARKRIDE_GRAPHICS_BACKEND variable both arrive as "asked"). One fixed sentence, to the terminal and
    // the log, never a dialog; no Vulkan library is looked for.
    static const char* const REFUSAL = "Vulkan isn't part of this build, so Darkride is using its usual graphics (OpenGL).";
    fprintf(stderr, "%s\n", REFUSAL);
    choiceLine() = QStringLiteral("Graphics backend: OpenGL (Vulkan asked; not part of this build)");
    qInfo().noquote() << REFUSAL;
    qInfo().noquote() << choiceLine();
#else
    // Vulkan asked. This step's whole answer: is there a Vulkan library, and which GPU would it be. No device is
    // created and no window is touched; the instance is destroyed again inside the probe.
    QElapsedTimer timer;
    timer.start();
    const vkutil::ProbeResult found = vkutil::probeVulkan("Darkride");
    const QString took = QString::number(timer.nsecsElapsed() / 1.0e6, 'f', 1);

    QString line;
    if (!found.library) {
        line = QStringLiteral("Graphics backend: Vulkan asked, no Vulkan library, probe %1 ms; OpenGL").arg(took);
    } else {
        QStringList layers;
        for (const std::string& layer : found.layers) {
            layers << QString::fromStdString(layer);
        }
        const QString layerNames = layers.isEmpty() ? QStringLiteral("none") : layers.join(QLatin1Char(' '));
        if (!found.instance || found.gpuName.empty()) {
            line = QStringLiteral("Graphics backend: Vulkan asked, a Vulkan library and no usable GPU (%1), layers %2, probe %3 ms; OpenGL")
                .arg(QString::fromStdString(found.error), layerNames, took);
        } else {
            // naming the backend here is also what keeps it in the app where our libraries are static (VKCompiledIn.h)
            line = QStringLiteral("Graphics backend: Vulkan asked, %1, driver %2, layers %3, probe %4 ms; backend \"%5\" in this build, not yet drawable, OpenGL")
                .arg(QString::fromStdString(found.gpuName), QString::fromStdString(found.driverVersion), layerNames, took,
                     QLatin1String(gpu::vk::compiledInName()));
        }
    }
    choiceLine() = line;
    qInfo().noquote() << line;
#endif
}
