//
//  VulkanEnvironmentTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "VulkanEnvironmentTests.h"

#include <cstring>

#include <vk/Environment.h>
#include <vk/Loader.h>

QTEST_GUILESS_MAIN(VulkanEnvironmentTests)

using namespace vkutil;

namespace {
bool isName(const char* name, bool caseBlind) {
    return isVulkanVariableName(name, strlen(name), caseBlind);
}
}

void VulkanEnvironmentTests::testWhichNamesAreVulkanNames() {
    for (bool caseBlind : { false, true }) {
        QVERIFY(isName("VK_ICD_FILENAMES", caseBlind));
        QVERIFY(isName("VK_INSTANCE_LAYERS", caseBlind));
        QVERIFY(isName("MVK_CONFIG_LOG_LEVEL", caseBlind));
        QVERIFY(isName("VK_", caseBlind));
        QVERIFY(isName("MVK_", caseBlind));
        QVERIFY(!isName("XVK_X", caseBlind));
        QVERIFY(!isName("VKX", caseBlind));
        QVERIFY(!isName("VK", caseBlind));
        QVERIFY(!isName("MVK", caseBlind));
        QVERIFY(!isName("", caseBlind));
        QVERIFY(!isName("PATH", caseBlind));
        QVERIFY(!isName("TIVOLI_VULKAN_DIAG", caseBlind));
        QVERIFY(!isName("QT_VK_X", caseBlind));
    }
    // a lower-case name is one of them only where the environment is case-blind (Windows)
    QVERIFY(!isName("vk_x", false));
    QVERIFY(!isName("Mvk_X", false));
    QVERIFY(isName("vk_x", true));
    QVERIFY(isName("Mvk_x", true));
    // only the name's own length is read
    QVERIFY(!isVulkanVariableName("VK_X", 2, false));
    QVERIFY(!isVulkanVariableName(nullptr, 0, false));
}

void VulkanEnvironmentTests::testTheClearing() {
    QVERIFY(!vulkanEnvironmentCleared());   // nothing has called it in this process
    QCOMPARE(vulkanVariablesRemoved(), 0);
    QCOMPARE(threadsAtClearing(), -1);

    const int before = countVulkanVariables();
    QVERIFY(before >= 0);
    qputenv("VK_DARKRIDE_TEST_A", "1");
    qputenv("MVK_DARKRIDE_TEST_B", "2");
    qputenv("VK_DARKRIDE_TEST_EMPTY", "");
    qputenv("XVK_DARKRIDE_TEST_LEFT", "3");
    qputenv("VKX_DARKRIDE_TEST_LEFT", "4");
    qputenv("vk_darkride_test_lower", "5");
#if defined(Q_OS_WIN)
    const int ours = 4;   // the lower-case name is one of them on Windows (an empty value removes a name there:
                          // VK_DARKRIDE_TEST_EMPTY may not exist, so it is not counted on)
    QVERIFY(countVulkanVariables() >= before + 3);
#else
    const int ours = 3;
    QCOMPARE(countVulkanVariables(), before + ours);
#endif

    clearVulkanEnvironment();

    QVERIFY(vulkanEnvironmentCleared());
#if defined(Q_OS_MACOS)
    QVERIFY(threadsAtClearing() >= 1);   // read on the Mac (this test's own count is not the app's at main())
    qInfo() << "threads in this test process at the clearing:" << threadsAtClearing();
#else
    QCOMPARE(threadsAtClearing(), -1);
#endif
    if (sdkLoaderBuild()) {
        // the test shape: nothing is removed
        QCOMPARE(vulkanVariablesRemoved(), 0);
        QCOMPARE(qgetenv("VK_DARKRIDE_TEST_A"), QByteArray("1"));
        QCOMPARE(qgetenv("MVK_DARKRIDE_TEST_B"), QByteArray("2"));
    } else {
        QCOMPARE(countVulkanVariables(), 0);
#if defined(Q_OS_WIN)
        QVERIFY(vulkanVariablesRemoved() >= before + 3 && vulkanVariablesRemoved() <= before + ours);
        QVERIFY(!qEnvironmentVariableIsSet("vk_darkride_test_lower"));
#else
        QCOMPARE(vulkanVariablesRemoved(), before + ours);
        QCOMPARE(qgetenv("vk_darkride_test_lower"), QByteArray("5"));
#endif
        QVERIFY(!qEnvironmentVariableIsSet("VK_DARKRIDE_TEST_A"));
        QVERIFY(!qEnvironmentVariableIsSet("MVK_DARKRIDE_TEST_B"));
        QVERIFY(!qEnvironmentVariableIsSet("VK_DARKRIDE_TEST_EMPTY"));
    }
    QCOMPARE(qgetenv("XVK_DARKRIDE_TEST_LEFT"), QByteArray("3"));
    QCOMPARE(qgetenv("VKX_DARKRIDE_TEST_LEFT"), QByteArray("4"));

    // a second call does nothing: a name set afterwards stays, and the count is not changed
    const int removed = vulkanVariablesRemoved();
    qputenv("VK_DARKRIDE_TEST_LATER", "6");
    clearVulkanEnvironment();
    QCOMPARE(qgetenv("VK_DARKRIDE_TEST_LATER"), QByteArray("6"));
    QCOMPARE(vulkanVariablesRemoved(), removed);
    qunsetenv("VK_DARKRIDE_TEST_LATER");
}

void VulkanEnvironmentTests::testTheMacLibraryName() {
    QCOMPARE(QByteArray(macLibraryName()), sdkLoaderBuild() ? QByteArray("libvulkan.1.dylib") : QByteArray("libMoltenVK.dylib"));
}

// The library's own file says which shape it was compiled in, and sdkLoaderBuild() answers from that text.
void VulkanEnvironmentTests::testTheLibraryNamesItsShape() {
    const QByteArray marker(sdkLoaderMarker());
    QCOMPARE(marker, sdkLoaderBuild() ? QByteArray("DARKRIDE-BUILD-SWITCH VK_LIBRARY_SDK_LOADER=1")
                                      : QByteArray("DARKRIDE-BUILD-SWITCH VK_LIBRARY_SDK_LOADER=0"));
    // not the program's own line: a search for that one must not find this one
    QVERIFY(!marker.contains("VULKAN_SDK_LOADER"));
}

