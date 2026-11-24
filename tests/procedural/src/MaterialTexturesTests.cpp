//
//  MaterialTexturesTests.cpp
//  tests/procedural/src
//
//  Created by servers (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "MaterialTexturesTests.h"

#include <DependencyManager.h>
#include <ResourceCache.h>
#include <ResourceRequestObserver.h>
#include <hfm/HFM.h>
#include <material-networking/TextureCache.h>
#include <procedural/ProceduralMaterialCache.h>

QTEST_GUILESS_MAIN(MaterialTexturesTests)

namespace {

const QUrl MODEL_ADDRESS { "http://127.0.0.1/model/model.fbx" };

// a model's material with a picture in every slot a model file can fill
HFMMaterial materialWithPictures() {
    HFMMaterial material;
    material._material = std::make_shared<graphics::Material>();
    material.name = "body";
    material.albedoTexture.filename = "albedo.png";
    material.opacityTexture.filename = "albedo.png";
    material.normalTexture.filename = "normal.png";
    material.roughnessTexture.filename = "roughness.png";
    material.metallicTexture.filename = "metallic.png";
    material.occlusionTexture.filename = "occlusion.png";
    material.emissiveTexture.filename = "emissive.png";
    material.scatteringTexture.filename = "scattering.png";
    material.lightmapTexture.filename = "lightmap.png";
    return material;
}

const std::vector<graphics::Material::MapChannel> CHANNELS {
    graphics::Material::MapChannel::ALBEDO_MAP, graphics::Material::MapChannel::NORMAL_MAP,
    graphics::Material::MapChannel::ROUGHNESS_MAP, graphics::Material::MapChannel::METALLIC_MAP,
    graphics::Material::MapChannel::OCCLUSION_MAP, graphics::Material::MapChannel::EMISSIVE_MAP,
    graphics::Material::MapChannel::SCATTERING_MAP, graphics::Material::MapChannel::LIGHT_MAP
};

}

void MaterialTexturesTests::initTestCase() {
    // the texture cache keeps its files in the app's data folder: this test's own, thrown away after it
    QVERIFY(_folder.isValid());
    qputenv("TIVOLI_APP_DATA_DIR", _folder.path().toLocal8Bit());
}

void MaterialTexturesTests::testWithoutATextureCacheTheMaterialHasNoPictures() {
    QVERIFY(!DependencyManager::isSet<TextureCache>());

    NetworkMaterial material(materialWithPictures(), MODEL_ADDRESS);
    QCOMPARE(material.getName(), std::string("body"));
    for (auto channel : CHANNELS) {
        QVERIFY(!material.getTextureMap(channel));
        QVERIFY(!material.getTextures()[channel].texture);
    }
}

void MaterialTexturesTests::testWithATextureCacheEveryPictureIsAsked() {
    DependencyManager::set<ResourceRequestObserver>();
    DependencyManager::set<ResourceCacheSharedItems>();
    DependencyManager::set<TextureCache>();
    ResourceCache::setRequestLimit(0);   // everything queues, so no request goes out

    {
        NetworkMaterial material(materialWithPictures(), MODEL_ADDRESS);
        for (auto channel : CHANNELS) {
            QVERIFY(material.getTextureMap(channel));
            QVERIFY(material.getTextures()[channel].texture);
        }
        QCOMPARE(material.getTextures()[graphics::Material::MapChannel::ALBEDO_MAP].texture->getURL(),
                 QUrl("http://127.0.0.1/model/albedo.png"));
        QCOMPARE(ResourceCache::getLoadingRequestCount(), (uint32_t)0);
    }

    DependencyManager::destroy<TextureCache>();
    DependencyManager::destroy<ResourceCacheSharedItems>();
    DependencyManager::destroy<ResourceRequestObserver>();
}
