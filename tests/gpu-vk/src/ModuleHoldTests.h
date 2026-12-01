//
//  ModuleHoldTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-12-01.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  A counted shader module's end (gpu::vk::ModuleHold, libraries/gpu-vk VKShader.h) and the lost flag (VKLive.h):
//  a device seen lost is asked nothing more, not even a destroy. No device and no Vulkan library: the one device
//  function the hold calls is pointed at a counting function of this file. ONE row, in one order: the process's
//  lost flag is never cleared, so everything after the loss comes last. This file is a test program of its own.
//
#ifndef hifi_ModuleHoldTests_h
#define hifi_ModuleHoldTests_h

#include <QtTest/QtTest>

class ModuleHoldTests : public QObject {
    Q_OBJECT
private slots:
    void testAModuleIsDestroyedOnceUntilTheDeviceIsLostAndNeverAfter();
};

#endif // hifi_ModuleHoldTests_h
