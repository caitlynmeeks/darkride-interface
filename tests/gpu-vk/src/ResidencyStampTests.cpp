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

void ResidencyStampTests::testTheVulkanBindMakesAStoredTextureBySource() {
    // the second cause (#376): the terrain asks for its layers' textures to be made by BINDING them with no draw; the
    // Vulkan backend made a texture only at a draw. The bind now goes through the draw's own make, for a stored
    // texture only, and only when the slot's texture changes (performance's conditions)
    const QByteArray draw = sourceText("libraries/gpu-vk/src/gpu/vk/VKBackendDraw.cpp");
    QVERIFY2(!draw.isEmpty(), "the source tree was not found above the test's folder");
    const QByteArray bind = bodyOf(draw, "bool VKBackend::do_setResourceTexture(const Batch& batch, size_t paramOffset) {");
    QVERIFY2(!bind.isEmpty(), "do_setResourceTexture was not found");
    const int changed = bind.indexOf("if (_resource.textures[slot] != texture) {");
    const int stored = bind.indexOf("texture->getUsageType() == TextureUsageType::RESOURCE");
    const int strict = bind.indexOf("texture->getUsageType() == TextureUsageType::STRICT_RESOURCE");
    const int object = bind.indexOf("Backend::getGPUObject<VKTexture>(*texture)");
    const int wants = bind.indexOf("image->wantsSync(frameNumber())");
    const int made = bind.indexOf("VKTexture::sync(*_context, *texture);");
    QVERIFY(changed > 0);
    QVERIFY(stored > changed && strict > changed);   // inside the changed block, the usage first
    QVERIFY(object > stored && object > strict);     // then the object
    QVERIFY(wants > object && made > wants);         // the draw's own test, then the draw's own make
    QCOMPARE(bind.count("VKTexture::sync("), 1);
    // the control: the draw's make is still there, the backstop (the bind's and the draw's: two in the file)
    QCOMPARE(draw.count("VKTexture::sync(*_context, *texture);"), 2);
    // its log line holds a number only
    QVERIFY(bind.contains("qDebug() << \"VK backend: stored textures made at their bind:\" << madeAtBind;"));
}

void ResidencyStampTests::testTheTerrainBindsAGrowingSourceBySource() {
    // a texture made from a smaller mip is made again by Vulkan only at a bind or a draw: the terrain binds such a
    // source again every GROW_LOOK_FRAMES frames while more of it is stored than is on the GPU
    const QByteArray terrain = sourceText("libraries/entities-renderer/src/RenderableTerrainEntityItem.cpp");
    QVERIFY2(!terrain.isEmpty(), "the source tree was not found above the test's folder");
    const QByteArray due = bodyOf(terrain, "void TerrainLayerSet::drawMapsDue(RenderArgs* args) {");
    QVERIFY2(!due.isEmpty(), "drawMapsDue was not found");
    QVERIFY(due.contains("source->getResidencyStamp() != 0"));
    QVERIFY(due.contains("source->getResidentMip() > source->minAvailableMipLevel()"));
    QVERIFY(due.contains("const bool lookAtGrowing = mapFrames % GROW_LOOK_FRAMES == 0;"));
    const int look = due.indexOf("if (lookAtGrowing) {");
    const int pushed = due.indexOf("toMake.push_back(source);", look);
    QVERIFY(look > 0 && pushed > look);
    const QByteArray all = bodyOf(terrain, "void TerrainLayerSet::drawAllMapsDue(RenderArgs* args) {");
    QVERIFY2(!all.isEmpty(), "drawAllMapsDue was not found");
    QCOMPARE(all.count("++mapFrames;"), 1);   // once a frame, for every set
    QVERIFY(terrain.contains("static const uint32_t GROW_LOOK_FRAMES = 30;"));
}

void ResidencyStampTests::testTheTerrainCountLineBySource() {
    // performance's rows: one line a frame that drew or bound, after the batch, only with TIVOLI_TERRAIN_DEBUG (read
    // once when the library loads), numbers only
    const QByteArray terrain = sourceText("libraries/entities-renderer/src/RenderableTerrainEntityItem.cpp");
    QVERIFY2(!terrain.isEmpty(), "the source tree was not found above the test's folder");
    QCOMPARE(terrain.count("qEnvironmentVariableIsSet(\"TIVOLI_TERRAIN_DEBUG\")"), 1);
    const QByteArray due = bodyOf(terrain, "void TerrainLayerSet::drawMapsDue(RenderArgs* args) {");
    QVERIFY2(!due.isEmpty(), "drawMapsDue was not found");
    const int batch = due.indexOf("gpu::doInBatch(\"TerrainLayerSet::drawMapsDue\"");
    const int gate = due.indexOf("if (terrainDebug) {", batch);
    const int line = due.indexOf("\"Terrain layer maps:\"", gate);
    QVERIFY(batch > 0 && gate > batch && line > gate);   // after the batch, behind the switch
    QCOMPARE(due.count("\"Terrain layer maps:\""), 1);
    const QByteArray said = due.mid(line, due.indexOf("ms\";", line) - line);
    QVERIFY(!said.isEmpty());
    QVERIFY(!said.contains("source()") && !said.contains("getName") && !said.contains("Url") && !said.contains("url"));
}
