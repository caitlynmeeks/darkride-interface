//
//  ResidencyStampTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-29.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "ResidencyStampTests.h"

#include <gpu/Texture.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>

QTEST_GUILESS_MAIN(ResidencyStampTests)

namespace {

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/gpu-vk/src/ResidencyStampTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    return (there && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
}

// from `opening` to the first line that is a lone closing brace: a function's whole text
QByteArray bodyOf(const QByteArray& text, const char* opening) {
    const int from = text.indexOf(opening);
    if (from < 0) {
        return QByteArray();
    }
    const int to = text.indexOf("\n}\n", from);
    return to < 0 ? QByteArray() : text.mid(from, to - from);
}

}

void ResidencyStampTests::testTheStampIsZeroUntilAMipIsSaidResident() {
    // a stored texture as a world's picture is made: nothing of it is on a GPU yet
    const gpu::TexturePointer texture = gpu::Texture::create2D(gpu::Element::COLOR_RGBA_32, 8, 8, 4);
    QVERIFY(texture);
    QCOMPARE(texture->getResidencyStamp(), (gpu::Stamp)0);
}

void ResidencyStampTests::testEachResidentMipSaidIsANewStamp() {
    const gpu::TexturePointer texture = gpu::Texture::create2D(gpu::Element::COLOR_RGBA_32, 8, 8, 4);
    QVERIFY(texture);
    // made from its smallest mips first, then again from a larger one, then whole: three makes, three stamps
    texture->setResidentMip(2);
    QCOMPARE(texture->getResidentMip(), (gpu::uint16)2);
    const gpu::Stamp first = texture->getResidencyStamp();
    QVERIFY(first != 0);
    texture->setResidentMip(1);
    const gpu::Stamp second = texture->getResidencyStamp();
    QVERIFY(second != first);
    texture->setResidentMip(0);
    QCOMPARE(texture->getResidentMip(), (gpu::uint16)0);
    QVERIFY(texture->getResidencyStamp() != second);
    // the same mip said again is still a new stamp: a texture made again from the same mip is copied again
    const gpu::Stamp whole = texture->getResidencyStamp();
    texture->setResidentMip(0);
    QVERIFY(texture->getResidencyStamp() != whole);
}

void ResidencyStampTests::testTheVulkanMakeSaysItsMipOnceItsCopyIsDoneBySource() {
    const QByteArray textures = sourceText("libraries/gpu-vk/src/gpu/vk/VKTexture.cpp");
    QVERIFY2(!textures.isEmpty(), "the source tree was not found above the test's folder");
    // the one place in the Vulkan backend that says how much of a texture is on the GPU: the stored texture's make
    QCOMPARE(textures.count("setResidentMip("), 1);
    const QByteArray make = bodyOf(textures, "VKTexture* VKTexture::syncStored(const vkutil::Context& context, const Texture& texture) {");
    QVERIFY2(!make.isEmpty(), "syncStored was not found");
    // said with the mip the image was made from, after the copy is known to be carried out (every refusal and
    // not-yet return comes before), and before the made object takes its place and is handed back
    const int said = make.indexOf("texture.setResidentMip(first);");
    const int copyRefused = make.indexOf("return refuse(\"the copy was not carried out\");");
    const int written = make.indexOf("made->written.markAll();");
    const int placed = make.lastIndexOf("Backend::setGPUObject(texture, made);");
    QVERIFY(said > 0);
    QVERIFY(copyRefused > 0 && said > copyRefused);
    QVERIFY(written > 0 && said > written);
    QVERIFY(placed > said);
    // the made object keeps the same mip: the larger-mip check that makes it again reads firstMip
    QVERIFY(make.contains("made->firstMip = first;"));
}

void ResidencyStampTests::testTheTerrainWaitsForTheStampBySource() {
    // the reader this answers: a terrain draws a layer's map into its arrays only once every stored source has a
    // stamp, and draws it again when a stamp changes. If that rule changes, this test and the fix are read again.
    const QByteArray terrain = sourceText("libraries/entities-renderer/src/RenderableTerrainEntityItem.cpp");
    QVERIFY2(!terrain.isEmpty(), "the source tree was not found above the test's folder");
    const QByteArray due = bodyOf(terrain, "void TerrainLayerSet::drawMapsDue(RenderArgs* args) {");
    QVERIFY2(!due.isEmpty(), "drawMapsDue was not found");
    QVERIFY(due.contains("source->getUsageType() == gpu::TextureUsageType::RESOURCE && source->getResidencyStamp() == 0"));
    QVERIFY(due.contains("slice.stamps != stamps"));
    QVERIFY(terrain.contains("stamps[i] = sources[i] ? sources[i]->getResidencyStamp() : 0;"));
}
