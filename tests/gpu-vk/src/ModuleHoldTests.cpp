//
//  ModuleHoldTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-12-01.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "ModuleHoldTests.h"

#include <gpu/vk/VKLive.h>
#include <gpu/vk/VKShader.h>

#include <cstdint>
#include <memory>

QTEST_GUILESS_MAIN(ModuleHoldTests)

using namespace gpu::vk;

namespace {
int destroys = 0;
VkShaderModule lastDestroyed = VK_NULL_HANDLE;
// stands where the driver's function would (every Vulkan function is a pointer in volk's table, null in a test)
VKAPI_ATTR void VKAPI_CALL countingDestroy(VkDevice, VkShaderModule module, const VkAllocationCallbacks*) {
    ++destroys;
    lastDestroyed = module;
}
// handles that are never followed: the counting function only compares them
const VkDevice A_DEVICE = (VkDevice)(uintptr_t)0x1000;
VkShaderModule moduleNumber(uintptr_t number) {
    return (VkShaderModule)number;
}
}

void ModuleHoldTests::testAModuleIsDestroyedOnceUntilTheDeviceIsLostAndNeverAfter() {
    vkDestroyShaderModule = countingDestroy;
    QVERIFY(!deviceIsLost());

    // THE CONTROL, before any loss: the last count's end destroys the module, once
    {
        auto hold = std::make_shared<ModuleHold>(A_DEVICE, moduleNumber(0x10));
        const std::shared_ptr<ModuleHold> second = hold;
        hold.reset();
        QCOMPARE(destroys, 0);   // a count is left
    }
    QCOMPARE(destroys, 1);
    QVERIFY(lastDestroyed == moduleNumber(0x10));
    // destroyNow, then the hold's end: still once, and the handle reads none
    {
        ModuleHold hold(A_DEVICE, moduleNumber(0x20));
        hold.destroyNow();
        QCOMPARE(destroys, 2);
        QVERIFY(hold.module == VK_NULL_HANDLE);
    }
    QCOMPARE(destroys, 2);

    // made BEFORE the loss, ended AFTER it: the device is asked nothing
    auto heldOverTheLoss = std::make_shared<ModuleHold>(A_DEVICE, moduleNumber(0x30));
    QVERIFY(noteDeviceLost());
    QVERIFY(deviceIsLost());
    heldOverTheLoss.reset();
    QCOMPARE(destroys, 2);
    // destroyNow after the loss: nothing asked, and the handle still reads none (nobody tries again)
    {
        ModuleHold hold(A_DEVICE, moduleNumber(0x40));
        hold.destroyNow();
        QCOMPARE(destroys, 2);
        QVERIFY(hold.module == VK_NULL_HANDLE);
    }
    QCOMPARE(destroys, 2);
    QVERIFY(lastDestroyed == moduleNumber(0x20));
}
