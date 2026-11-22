//
//  VulkanEnvironmentTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The VK_ and MVK_ environment variables are removed at start (vkutil::clearVulkanEnvironment, libraries/vk
//  Environment.h), and which library file the Mac opens (vkutil::macLibraryName, Loader.h). The test follows the
//  shape the library was built in: the product removes the names, the test shape (DARKRIDE_VULKAN_SDK_LOADER) keeps
//  them. No Vulkan library is opened.
//
#ifndef hifi_VulkanEnvironmentTests_h
#define hifi_VulkanEnvironmentTests_h

#include <QtTest/QtTest>

class VulkanEnvironmentTests : public QObject {
    Q_OBJECT
private slots:
    void testWhichNamesAreVulkanNames();
    void testTheClearing();
    void testTheMacLibraryName();
    void testTheLibraryNamesItsShape();
};

#endif // hifi_VulkanEnvironmentTests_h
