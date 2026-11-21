//
//  TextShaderTests.h
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  Which shader sources count as "made from text" in the Vulkan view (gpu::vk::textShaderKind, libraries/gpu-vk
//  VKShader.cpp): only a source with nothing put in, or with the engine's own version line alone, is its build's shader.
//
#ifndef hifi_TextShaderTests_h
#define hifi_TextShaderTests_h

#include <QtTest/QtTest>

class TextShaderTests : public QObject {
    Q_OBJECT
private slots:
    void testNothingPutInIsTheBuildShader();
    void testTheEnginesVersionLineAloneIsTheBuildShader();
    void testAnotherVersionLineIsText();
    void testABuildersCodeIsBuilderText();
    void testAnotherKeyIsOtherText();
    void testNothingIsCountedByAsking();
};

#endif // hifi_TextShaderTests_h
