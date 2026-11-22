//
//  TextShaderTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "TextShaderTests.h"

#include <gpu/vk/VKShader.h>

QTEST_GUILESS_MAIN(TextShaderTests)

using namespace gpu;
using namespace gpu::vk;

namespace {
const std::string VERSION_KEY { "//PROCEDURAL_VERSION" };
const std::string BLOCK_KEY { "//PROCEDURAL_BLOCK" };

// what a source with these replacements is (a Source is not copied: it is made and asked about here)
TextShader kindWith(std::initializer_list<std::pair<std::string, std::string>> replacements) {
    Shader::Source source;
    for (const auto& one : replacements) {
        source.replacements[one.first] = one.second;
    }
    return textShaderKind(source);
}
}

void TextShaderTests::testNothingPutInIsTheBuildShader() {
    QCOMPARE(textShaderKind(Shader::Source()), TextShader::BUILD);
}

void TextShaderTests::testTheEnginesVersionLineAloneIsTheBuildShader() {
    for (const char* line : { "#define PROCEDURAL_V1", "#define PROCEDURAL_V2", "#define PROCEDURAL_V3", "#define PROCEDURAL_V4" }) {
        QCOMPARE(kindWith({ { VERSION_KEY, line } }), TextShader::BUILD);
    }
}

// the version key with any value that is not one of the engine's four lines, exactly
void TextShaderTests::testAnotherVersionLineIsText() {
    for (const char* line : { "#define PROCEDURAL_V5", "#define PROCEDURAL_V0", "", "#define PROCEDURAL_V1 ",
                              "#define PROCEDURAL_V1\nvoid more() {}", "#define procedural_v1" }) {
        QCOMPARE(kindWith({ { VERSION_KEY, line } }), TextShader::OTHER_TEXT);
    }
}

void TextShaderTests::testABuildersCodeIsBuilderText() {
    QCOMPARE(kindWith({ { BLOCK_KEY, "vec3 getProceduralColor() { return vec3(1.0); }" } }), TextShader::BUILDER_TEXT);
    QCOMPARE(kindWith({ { VERSION_KEY, "#define PROCEDURAL_V3" }, { BLOCK_KEY, "float f() { return 1.0; }" } }),
             TextShader::BUILDER_TEXT);
    QCOMPARE(kindWith({ { BLOCK_KEY, "" } }), TextShader::BUILDER_TEXT);   // the key is what counts, not its length
}

void TextShaderTests::testAnotherKeyIsOtherText() {
    QCOMPARE(kindWith({ { "//SOURCE_PLACEHOLDER", "vec4 getFragmentColor() { return vec4(1.0); }" } }), TextShader::OTHER_TEXT);
    QCOMPARE(kindWith({ { VERSION_KEY, "#define PROCEDURAL_V2" }, { "//ANOTHER_KEY", "x" } }), TextShader::OTHER_TEXT);
    QCOMPARE(kindWith({ { "//procedural_version", "#define PROCEDURAL_V1" } }), TextShader::OTHER_TEXT);   // the key in small letters
    QCOMPARE(kindWith({ { "//procedural_block", "x" } }), TextShader::OTHER_TEXT);
}

// asking what a source is makes no shader: the counts move only where a module is made
void TextShaderTests::testNothingIsCountedByAsking() {
    const TextShaderCounts counts = textShaderCounts();
    QCOMPARE(counts.builderText, 0u);
    QCOMPARE(counts.otherText, 0u);
}
