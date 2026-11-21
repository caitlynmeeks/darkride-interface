//
//  VertexFeedTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  What feeds one input of a vertex shader on Vulkan (gpu::vk::vertexFeedFor, libraries/gpu-vk VKPipeline.cpp):
//  an input the vertex format does not feed reads the constants, as on OpenGL; an input fed with data that cannot
//  be named exactly is refused (the pipeline is not made), never converted and never given the constants instead.
//
#ifndef hifi_VertexFeedTests_h
#define hifi_VertexFeedTests_h

#include <QtTest/QtTest>

class VertexFeedTests : public QObject {
    Q_OBJECT
private slots:
    void testTheListNamesEachFormatOnce();
    void testNotFedIsTheConstants();
    void testFedAndTakenIsTheFormat();
    void testFedWithAnElementWithoutAFormatIsRefused();
    void testADeviceThatTakesNoneRefusesEveryFedInput();
    void testADeviceWithoutOneFormatRefusesOnlyThatOne();
    void testAnotherKindOfNumberIsRefused();
    void testAnInputTheModuleDoesNotReadTakesAnyData();
};

#endif // hifi_VertexFeedTests_h
