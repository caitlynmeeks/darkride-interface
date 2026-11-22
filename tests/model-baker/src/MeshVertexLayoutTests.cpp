//
//  MeshVertexLayoutTests.cpp
//  tests/model-baker/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "MeshVertexLayoutTests.h"

#include <graphics/Geometry.h>
#include <model-baker/BuildGraphicsMeshTask.h>
#include <model-baker/MeshVertexLayout.h>

QTEST_GUILESS_MAIN(MeshVertexLayoutTests)

namespace {

// one triangle through the task that builds every model's meshes
graphics::MeshPointer builtTriangle(bool normals, bool texCoords, bool colors, bool texCoords1) {
    hfm::Mesh mesh;
    mesh.vertices = { glm::vec3(0.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f) };
    if (texCoords) {
        mesh.texCoords = { glm::vec2(0.0f), glm::vec2(1.0f, 0.0f), glm::vec2(0.0f, 1.0f) };
    }
    if (texCoords1) {
        mesh.texCoords1 = { glm::vec2(0.0f), glm::vec2(1.0f, 0.0f), glm::vec2(0.0f, 1.0f) };
    }
    if (colors) {
        mesh.colors = { glm::vec3(1.0f), glm::vec3(1.0f), glm::vec3(1.0f) };
    }
    hfm::MeshPart part;
    part.triangleIndices = { 0, 1, 2 };
    mesh.parts.push_back(part);

    BuildGraphicsMeshTask::Input input;
    input.edit0() = { mesh };
    if (normals) {
        input.edit3() = { { glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f) } };
    }
    BuildGraphicsMeshTask::Output output;
    BuildGraphicsMeshTask().run(baker::BakeContextPointer(), input, output);
    return output.empty() ? graphics::MeshPointer() : output[0];
}

}

void MeshVertexLayoutTests::testThePlainStaticFormatIsWhatABuiltMeshHas() {
    const graphics::MeshPointer mesh = builtTriangle(true, true, false, false);
    QVERIFY(mesh);
    QVERIFY(mesh->getVertexFormat());
    gpu::Offset stride = 0;
    const gpu::Stream::FormatPointer plain = baker::plainStaticMeshFormat(stride);
    // by content: the format's key is made from every attribute's slot, channel, element and offset
    QVERIFY(!plain->getKey().empty());
    QCOMPARE(mesh->getVertexFormat()->getKey(), plain->getKey());
    QCOMPARE(mesh->getVertexFormat()->getAttributes().size(), plain->getAttributes().size());
    for (const auto& one : plain->getAttributes()) {
        const gpu::Stream::Attribute built = mesh->getVertexFormat()->getAttribute(one.first);
        QCOMPARE((int)built._slot, (int)one.second._slot);
        QCOMPARE((int)built._channel, (int)one.second._channel);
        QVERIFY(built._element == one.second._element);
        QCOMPARE((size_t)built._offset, (size_t)one.second._offset);
    }
    // one buffer, and its stride is the one the function says
    const gpu::BufferStream::Strides& strides = mesh->getVertexStream().getStrides();
    QCOMPARE(strides.size(), size_t(1));
    QCOMPARE((size_t)strides[0], (size_t)stride);
}

void MeshVertexLayoutTests::testThePlainStaticFormatByItsValues() {
    gpu::Offset stride = 0;
    const gpu::Stream::FormatPointer plain = baker::plainStaticMeshFormat(stride);
    const size_t normalSize = baker::meshNormalElement().getSize();
    QCOMPARE(plain->getAttributes().size(), size_t(5));   // position, normal, tangent, texture coordinates 0 and 1
    QCOMPARE((size_t)plain->getAttribute(gpu::Stream::POSITION)._offset, size_t(0));
    QCOMPARE((size_t)plain->getAttribute(gpu::Stream::NORMAL)._offset, size_t(12));
    QCOMPARE((size_t)plain->getAttribute(gpu::Stream::TANGENT)._offset, size_t(12) + normalSize);
    QCOMPARE((size_t)plain->getAttribute(gpu::Stream::TEXCOORD)._offset, size_t(12) + 2 * normalSize);
    // no second set: TEXCOORD1 reads the first
    QCOMPARE((size_t)plain->getAttribute(gpu::Stream::TEXCOORD1)._offset, size_t(12) + 2 * normalSize);
    QCOMPARE((size_t)stride, size_t(12) + 2 * normalSize + 4);
    QVERIFY(plain->getAttributes().count(gpu::Stream::COLOR) == 0);
    QVERIFY(plain->getAttributes().count(gpu::Stream::SKIN_CLUSTER_INDEX) == 0);
}

void MeshVertexLayoutTests::testAMeshWithColoursOrASecondSetHasAnotherFormat() {
    // what the fixed format does NOT cover: such a mesh asks its own pairs when its parts are made
    gpu::Offset stride = 0;
    const std::string plain = baker::plainStaticMeshFormat(stride)->getKey();
    const graphics::MeshPointer coloured = builtTriangle(true, true, true, false);
    const graphics::MeshPointer twoSets = builtTriangle(true, true, false, true);
    QVERIFY(coloured && twoSets);
    QVERIFY(coloured->getVertexFormat()->getKey() != plain);
    QVERIFY(twoSets->getVertexFormat()->getKey() != plain);
}
