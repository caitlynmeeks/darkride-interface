//
//  ResidencyStampTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-29.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  How much of a texture is on the GPU (gpu::Texture's resident mip and its residency stamp), as the Vulkan backend
//  sets it (#376: with Vulkan on, every textured terrain showed its layers' plain colours, because the terrain waits
//  for the stamp of each layer's map and the Vulkan backend never set one). The stamp's own rule, then the Vulkan
//  make that sets it and the terrain that waits for it, read from the source; then the second cause (the terrain only
//  BINDS its sources, and the Vulkan backend made a texture only at a draw): the bind's make, the terrain's re-bind of a
//  texture still growing, and its debug count line, read from the source. No device is made.
//

#pragma once

#include <QtTest/QtTest>

class ResidencyStampTests : public QObject {
    Q_OBJECT
private slots:
    void testTheStampIsZeroUntilAMipIsSaidResident();
    void testEachResidentMipSaidIsANewStamp();
    void testTheVulkanMakeSaysItsMipOnceItsCopyIsDoneBySource();
    void testTheTerrainWaitsForTheStampBySource();
    void testTheVulkanBindMakesAStoredTextureBySource();
    void testTheTerrainBindsAGrowingSourceBySource();
    void testTheTerrainCountLineBySource();
};
