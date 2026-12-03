//
//  Material.h
//  libraries/graphics/src/graphics
//
//  Created by Sam Gateau on 12/10/2014.
//  Copyright 2014 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//
#ifndef hifi_model_Material_h
#define hifi_model_Material_h

#include <mutex>
#include <bitset>
#include <map>
#include <unordered_map>
#include <queue>

#include <ColorUtils.h>

#include <gpu/Resource.h>
#include <gpu/TextureTable.h>

#include "MaterialMappingMode.h"

class Transform;

namespace graphics {

class TextureMap;
typedef std::shared_ptr< TextureMap > TextureMapPointer;

// Material Key is a coarse trait description of a material used to classify the materials
class MaterialKey {
public:
   enum FlagBit {
        EMISSIVE_VAL_BIT = 0,
        UNLIT_VAL_BIT,
        ALBEDO_VAL_BIT,
        METALLIC_VAL_BIT,
        GLOSSY_VAL_BIT,
        OPACITY_VAL_BIT,
        OPACITY_MASK_MAP_BIT,           // the albedo map's alpha cuts the surface out below the cutoff; with the translucent
                                        // map bit as well, what is left blends by its alpha (OPACITY_MAP_MASK_BLEND)
        OPACITY_TRANSLUCENT_MAP_BIT,
        OPACITY_MAP_MODE_BIT,           // Opacity map mode bit is set if the value has set explicitely and not deduced from the textures assigned 
        OPACITY_CUTOFF_VAL_BIT,
        SCATTERING_VAL_BIT,

        // THe map bits must be in the same sequence as the enum names for the map channels
        EMISSIVE_MAP_BIT,
        ALBEDO_MAP_BIT,
        METALLIC_MAP_BIT,
        ROUGHNESS_MAP_BIT,
        NORMAL_MAP_BIT,
        OCCLUSION_MAP_BIT,
        LIGHT_MAP_BIT,
        SCATTERING_MAP_BIT,
        LIGHTMAP_DIRECTION_MAP_BIT,     // the lightmap's direction map (Unity's directional lightmap, LIGHTMAPS.md §3.4)

        // how a material's packing reads its maps (see the "packing" of NetworkMaterialResource::parseJSONMaterial);
        // they go with the roughness map and the occlusion map, and need no fallthrough of their own
        ROUGHNESS_FROM_SMOOTHNESS_BIT,  // the roughness map holds 1 - smoothness and the roughness 1 - the smoothness
                                        // scale, combined as Unity's URP/Lit does: 1 - smoothness scale * smoothness map
        OCCLUSION_TEXCOORD0_BIT,        // the occlusion map is read with the first texture coordinates, as the other
                                        // maps are, rather than the second (lightmap) ones
        LIGHTMAP_FULL_BIT,              // the lightmap is a full bake (High Fidelity's): the whole diffuse lighting,
                                        // dimmed by the sun's shadow. Without it the lightmap holds the baked light
                                        // only and replaces the ambient diffuse term, the sun and the local lights
                                        // running as usual (Unity's Baked Indirect; LIGHTMAPS.md). Goes with the map
        KEEP_BACK_FACE_NORMAL_BIT,      // a back face is lit with the normal as it comes, not turned to face the viewer
                                        // (Unity HDRP's double-sided normal mode None): foliage cards whose normals
                                        // point out of the canopy light alike on both sides. Goes with the cull face mode

        TRANSMISSION_VAL_BIT,           // light passes through the surface (glTF's KHR_materials_transmission): the scene
                                        // behind shows through it, tinted by the albedo and blurred by the roughness.
                                        // A transmissive material draws with the translucent ones
        CLEARCOAT_VAL_BIT,              // a clear coat over the surface with a reflection of its own (glTF's
                                        // KHR_materials_clearcoat); its roughness goes with it

        NUM_FLAGS,
    };
    typedef std::bitset<NUM_FLAGS> Flags;

    enum MapChannel {
        EMISSIVE_MAP = 0,
        ALBEDO_MAP,
        METALLIC_MAP,
        ROUGHNESS_MAP,
        NORMAL_MAP,
        OCCLUSION_MAP,
        LIGHT_MAP,
        SCATTERING_MAP,
        LIGHTMAP_DIRECTION_MAP,

        NUM_MAP_CHANNELS,
    };

    enum OpacityMapMode {
        OPACITY_MAP_OPAQUE = 0,
        OPACITY_MAP_MASK,
        OPACITY_MAP_BLEND,
        OPACITY_MAP_MASK_BLEND,     // cut out below the cutoff, then blend what is left by its alpha (Unity's Transparent
                                    // surface with Alpha Clipping)
    };
    static std::string getOpacityMapModeName(OpacityMapMode mode);
    // find the enum value from a string, return true if match found
    static bool getOpacityMapModeFromName(const std::string& modeName, OpacityMapMode& mode);

    enum CullFaceMode {
        CULL_NONE = 0,
        CULL_FRONT,
        CULL_BACK,

        NUM_CULL_FACE_MODES
    };
    static std::string getCullFaceModeName(CullFaceMode mode);
    static bool getCullFaceModeFromName(const std::string& modeName, CullFaceMode& mode);

    // what the lightmap holds (see LIGHTMAP_FULL_BIT): "indirect" is Unity's Baked Indirect, "full" the legacy bake
    enum LightmapMode {
        LIGHTMAP_INDIRECT = 0,
        LIGHTMAP_FULL,

        NUM_LIGHTMAP_MODES
    };
    static std::string getLightmapModeName(LightmapMode mode);
    static bool getLightmapModeFromName(const std::string& modeName, LightmapMode& mode);

    // The signature is the Flags
    Flags _flags;

    MaterialKey() : _flags(0) {}
    MaterialKey(const Flags& flags) : _flags(flags) {}

    class Builder {
        Flags _flags{ 0 };
    public:
        Builder() {}

        MaterialKey build() const { return MaterialKey(_flags); }

        Builder& withEmissive() { _flags.set(EMISSIVE_VAL_BIT); return (*this); }
        Builder& withUnlit() { _flags.set(UNLIT_VAL_BIT); return (*this); }

        Builder& withAlbedo() { _flags.set(ALBEDO_VAL_BIT); return (*this); }
        Builder& withMetallic() { _flags.set(METALLIC_VAL_BIT); return (*this); }
        Builder& withGlossy() { _flags.set(GLOSSY_VAL_BIT); return (*this); }

        Builder& withTranslucentFactor() { _flags.set(OPACITY_VAL_BIT); return (*this); }
        Builder& withTranslucentMap() { _flags.set(OPACITY_TRANSLUCENT_MAP_BIT); return (*this); }
        Builder& withMaskMap() { _flags.set(OPACITY_MASK_MAP_BIT); return (*this); }
        Builder& withOpacityMapMode(OpacityMapMode mode) {
            switch (mode) {
            case OPACITY_MAP_OPAQUE:
                _flags.reset(OPACITY_TRANSLUCENT_MAP_BIT);
                _flags.reset(OPACITY_MASK_MAP_BIT);
                break;
            case OPACITY_MAP_MASK:
                _flags.reset(OPACITY_TRANSLUCENT_MAP_BIT);
                _flags.set(OPACITY_MASK_MAP_BIT);
                break;
            case OPACITY_MAP_BLEND:
                _flags.set(OPACITY_TRANSLUCENT_MAP_BIT);
                _flags.reset(OPACITY_MASK_MAP_BIT);
                break;
            case OPACITY_MAP_MASK_BLEND:
                _flags.set(OPACITY_TRANSLUCENT_MAP_BIT);
                _flags.set(OPACITY_MASK_MAP_BIT);
                break;
            };
            _flags.set(OPACITY_MAP_MODE_BIT); // Intentionally set the mode!
            return (*this);
        }
        Builder& withOpacityCutoff() { _flags.set(OPACITY_CUTOFF_VAL_BIT); return (*this); }

        Builder& withScattering() { _flags.set(SCATTERING_VAL_BIT); return (*this); }

        Builder& withEmissiveMap() { _flags.set(EMISSIVE_MAP_BIT); return (*this); }
        Builder& withAlbedoMap() { _flags.set(ALBEDO_MAP_BIT); return (*this); }
        Builder& withMetallicMap() { _flags.set(METALLIC_MAP_BIT); return (*this); }
        Builder& withRoughnessMap() { _flags.set(ROUGHNESS_MAP_BIT); return (*this); }

        Builder& withNormalMap() { _flags.set(NORMAL_MAP_BIT); return (*this); }
        Builder& withOcclusionMap() { _flags.set(OCCLUSION_MAP_BIT); return (*this); }
        Builder& withLightMap() { _flags.set(LIGHT_MAP_BIT); return (*this); }
        Builder& withScatteringMap() { _flags.set(SCATTERING_MAP_BIT); return (*this); }
        Builder& withLightmapDirectionMap() { _flags.set(LIGHTMAP_DIRECTION_MAP_BIT); return (*this); }

        // Convenient standard keys that we will keep on using all over the place
        static MaterialKey opaqueAlbedo() { return Builder().withAlbedo().build(); }
    };

    void setEmissive(bool value) { _flags.set(EMISSIVE_VAL_BIT, value); }
    bool isEmissive() const { return _flags[EMISSIVE_VAL_BIT]; }

    void setUnlit(bool value) { _flags.set(UNLIT_VAL_BIT, value); }
    bool isUnlit() const { return _flags[UNLIT_VAL_BIT]; }

    void setEmissiveMap(bool value) { _flags.set(EMISSIVE_MAP_BIT, value); }
    bool isEmissiveMap() const { return _flags[EMISSIVE_MAP_BIT]; }
 
    void setAlbedo(bool value) { _flags.set(ALBEDO_VAL_BIT, value); }
    bool isAlbedo() const { return _flags[ALBEDO_VAL_BIT]; }

    void setAlbedoMap(bool value) { _flags.set(ALBEDO_MAP_BIT, value); }
    bool isAlbedoMap() const { return _flags[ALBEDO_MAP_BIT]; }

    void setMetallic(bool value) { _flags.set(METALLIC_VAL_BIT, value); }
    bool isMetallic() const { return _flags[METALLIC_VAL_BIT]; }

    void setMetallicMap(bool value) { _flags.set(METALLIC_MAP_BIT, value); }
    bool isMetallicMap() const { return _flags[METALLIC_MAP_BIT]; }

    void setGlossy(bool value) { _flags.set(GLOSSY_VAL_BIT, value); }
    bool isGlossy() const { return _flags[GLOSSY_VAL_BIT]; }
    bool isRough() const { return !_flags[GLOSSY_VAL_BIT]; }

    void setRoughnessMap(bool value) { _flags.set(ROUGHNESS_MAP_BIT, value); }
    bool isRoughnessMap() const { return _flags[ROUGHNESS_MAP_BIT]; }

    void setTranslucentFactor(bool value) { _flags.set(OPACITY_VAL_BIT, value); }
    bool isTranslucentFactor() const { return _flags[OPACITY_VAL_BIT]; }

    void setTranslucentMap(bool value) { _flags.set(OPACITY_TRANSLUCENT_MAP_BIT, value); }
    bool isTranslucentMap() const { return _flags[OPACITY_TRANSLUCENT_MAP_BIT]; }

    void setOpacityMaskMap(bool value) { _flags.set(OPACITY_MASK_MAP_BIT, value); }
    bool isOpacityMaskMap() const { return _flags[OPACITY_MASK_MAP_BIT]; }

    void setOpacityCutoff(bool value) { _flags.set(OPACITY_CUTOFF_VAL_BIT, value); }
    bool isOpacityCutoff() const { return _flags[OPACITY_CUTOFF_VAL_BIT]; }

    void setNormalMap(bool value) { _flags.set(NORMAL_MAP_BIT, value); }
    bool isNormalMap() const { return _flags[NORMAL_MAP_BIT]; }

    void setOcclusionMap(bool value) { _flags.set(OCCLUSION_MAP_BIT, value); }
    bool isOcclusionMap() const { return _flags[OCCLUSION_MAP_BIT]; }

    void setLightMap(bool value) { _flags.set(LIGHT_MAP_BIT, value); }
    bool isLightMap() const { return _flags[LIGHT_MAP_BIT]; }

    void setScattering(bool value) { _flags.set(SCATTERING_VAL_BIT, value); }
    bool isScattering() const { return _flags[SCATTERING_VAL_BIT]; }

    void setScatteringMap(bool value) { _flags.set(SCATTERING_MAP_BIT, value); }
    bool isScatteringMap() const { return _flags[SCATTERING_MAP_BIT]; }

    void setLightmapDirectionMap(bool value) { _flags.set(LIGHTMAP_DIRECTION_MAP_BIT, value); }
    bool isLightmapDirectionMap() const { return _flags[LIGHTMAP_DIRECTION_MAP_BIT]; }

    void setRoughnessFromSmoothness(bool value) { _flags.set(ROUGHNESS_FROM_SMOOTHNESS_BIT, value); }
    bool isRoughnessFromSmoothness() const { return _flags[ROUGHNESS_FROM_SMOOTHNESS_BIT]; }

    void setOcclusionTexcoord0(bool value) { _flags.set(OCCLUSION_TEXCOORD0_BIT, value); }
    bool isOcclusionTexcoord0() const { return _flags[OCCLUSION_TEXCOORD0_BIT]; }

    void setLightmapFull(bool value) { _flags.set(LIGHTMAP_FULL_BIT, value); }
    bool isLightmapFull() const { return _flags[LIGHTMAP_FULL_BIT]; }

    void setKeepBackFaceNormal(bool value) { _flags.set(KEEP_BACK_FACE_NORMAL_BIT, value); }
    bool isKeepBackFaceNormal() const { return _flags[KEEP_BACK_FACE_NORMAL_BIT]; }

    void setTransmission(bool value) { _flags.set(TRANSMISSION_VAL_BIT, value); }
    bool isTransmission() const { return _flags[TRANSMISSION_VAL_BIT]; }

    void setClearcoat(bool value) { _flags.set(CLEARCOAT_VAL_BIT, value); }
    bool isClearcoat() const { return _flags[CLEARCOAT_VAL_BIT]; }

    void setMapChannel(MapChannel channel, bool value) { _flags.set(EMISSIVE_MAP_BIT + channel, value); }
    bool isMapChannel(MapChannel channel) const { return _flags[EMISSIVE_MAP_BIT + channel]; }


    // Translucency and Opacity Heuristics are combining several flags:
    void setOpacityMapMode(OpacityMapMode mode) {
        switch (mode) {
        case OPACITY_MAP_OPAQUE:
            _flags.reset(OPACITY_TRANSLUCENT_MAP_BIT);
            _flags.reset(OPACITY_MASK_MAP_BIT);
            break;
        case OPACITY_MAP_MASK:
            _flags.reset(OPACITY_TRANSLUCENT_MAP_BIT);
            _flags.set(OPACITY_MASK_MAP_BIT);
            break;
        case OPACITY_MAP_BLEND:
            _flags.set(OPACITY_TRANSLUCENT_MAP_BIT);
            _flags.reset(OPACITY_MASK_MAP_BIT);
            break;
        case OPACITY_MAP_MASK_BLEND:
            _flags.set(OPACITY_TRANSLUCENT_MAP_BIT);
            _flags.set(OPACITY_MASK_MAP_BIT);
            break;
        };
        _flags.set(OPACITY_MAP_MODE_BIT); // Intentionally set the mode!
    }
    bool isOpacityMapMode() const { return _flags[OPACITY_MAP_MODE_BIT]; }
    OpacityMapMode getOpacityMapMode() const {
        if (isOpacityMaskMap()) {
            return isTranslucentMap() ? OPACITY_MAP_MASK_BLEND : OPACITY_MAP_MASK;
        }
        return isTranslucentMap() ? OPACITY_MAP_BLEND : OPACITY_MAP_OPAQUE;
    }

    // a transmissive surface draws after the opaque ones too: what it shows through is the scene drawn before it
    bool isTranslucent() const { return isTranslucentFactor() || isTranslucentMap() || isTransmission(); }
    bool isOpaque() const { return !isTranslucent(); }
    bool isSurfaceOpaque() const { return isOpaque() && !isOpacityMaskMap(); }
    bool isTexelOpaque() const { return isOpaque() && isOpacityMaskMap(); }
};

class MaterialFilter {
public:
    MaterialKey::Flags _value{ 0 };
    MaterialKey::Flags _mask{ 0 };


    MaterialFilter(const MaterialKey::Flags& value = MaterialKey::Flags(0), const MaterialKey::Flags& mask = MaterialKey::Flags(0)) : _value(value), _mask(mask) {}

    class Builder {
        MaterialKey::Flags _value{ 0 };
        MaterialKey::Flags _mask{ 0 };
    public:
        Builder() {}

        MaterialFilter build() const { return MaterialFilter(_value, _mask); }

        Builder& withoutEmissive()       { _value.reset(MaterialKey::EMISSIVE_VAL_BIT); _mask.set(MaterialKey::EMISSIVE_VAL_BIT); return (*this); }
        Builder& withEmissive()        { _value.set(MaterialKey::EMISSIVE_VAL_BIT);  _mask.set(MaterialKey::EMISSIVE_VAL_BIT); return (*this); }

        Builder& withoutEmissiveMap()       { _value.reset(MaterialKey::EMISSIVE_MAP_BIT); _mask.set(MaterialKey::EMISSIVE_MAP_BIT); return (*this); }
        Builder& withEmissiveMap()        { _value.set(MaterialKey::EMISSIVE_MAP_BIT);  _mask.set(MaterialKey::EMISSIVE_MAP_BIT); return (*this); }

        Builder& withoutUnlit()       { _value.reset(MaterialKey::UNLIT_VAL_BIT); _mask.set(MaterialKey::UNLIT_VAL_BIT); return (*this); }
        Builder& withUnlit()        { _value.set(MaterialKey::UNLIT_VAL_BIT);  _mask.set(MaterialKey::UNLIT_VAL_BIT); return (*this); }

        Builder& withoutAlbedo()       { _value.reset(MaterialKey::ALBEDO_VAL_BIT); _mask.set(MaterialKey::ALBEDO_VAL_BIT); return (*this); }
        Builder& withAlbedo()        { _value.set(MaterialKey::ALBEDO_VAL_BIT);  _mask.set(MaterialKey::ALBEDO_VAL_BIT); return (*this); }

        Builder& withoutAlbedoMap()       { _value.reset(MaterialKey::ALBEDO_MAP_BIT); _mask.set(MaterialKey::ALBEDO_MAP_BIT); return (*this); }
        Builder& withAlbedoMap()        { _value.set(MaterialKey::ALBEDO_MAP_BIT);  _mask.set(MaterialKey::ALBEDO_MAP_BIT); return (*this); }

        Builder& withoutMetallic()       { _value.reset(MaterialKey::METALLIC_VAL_BIT); _mask.set(MaterialKey::METALLIC_VAL_BIT); return (*this); }
        Builder& withMetallic()        { _value.set(MaterialKey::METALLIC_VAL_BIT);  _mask.set(MaterialKey::METALLIC_VAL_BIT); return (*this); }

        Builder& withoutMetallicMap()       { _value.reset(MaterialKey::METALLIC_MAP_BIT); _mask.set(MaterialKey::METALLIC_MAP_BIT); return (*this); }
        Builder& withMetallicMap()        { _value.set(MaterialKey::METALLIC_MAP_BIT);  _mask.set(MaterialKey::METALLIC_MAP_BIT); return (*this); }

        Builder& withoutGlossy()       { _value.reset(MaterialKey::GLOSSY_VAL_BIT); _mask.set(MaterialKey::GLOSSY_VAL_BIT); return (*this); }
        Builder& withGlossy()        { _value.set(MaterialKey::GLOSSY_VAL_BIT);  _mask.set(MaterialKey::GLOSSY_VAL_BIT); return (*this); }

        Builder& withoutRoughnessMap()       { _value.reset(MaterialKey::ROUGHNESS_MAP_BIT); _mask.set(MaterialKey::ROUGHNESS_MAP_BIT); return (*this); }
        Builder& withRoughnessMap()        { _value.set(MaterialKey::ROUGHNESS_MAP_BIT);  _mask.set(MaterialKey::ROUGHNESS_MAP_BIT); return (*this); }

        Builder& withoutTranslucentFactor()       { _value.reset(MaterialKey::OPACITY_VAL_BIT); _mask.set(MaterialKey::OPACITY_VAL_BIT); return (*this); }
        Builder& withTranslucentFactor()        { _value.set(MaterialKey::OPACITY_VAL_BIT);  _mask.set(MaterialKey::OPACITY_VAL_BIT); return (*this); }

        Builder& withoutTranslucentMap()       { _value.reset(MaterialKey::OPACITY_TRANSLUCENT_MAP_BIT); _mask.set(MaterialKey::OPACITY_TRANSLUCENT_MAP_BIT); return (*this); }
        Builder& withTranslucentMap()        { _value.set(MaterialKey::OPACITY_TRANSLUCENT_MAP_BIT);  _mask.set(MaterialKey::OPACITY_TRANSLUCENT_MAP_BIT); return (*this); }

        Builder& withoutMaskMap()       { _value.reset(MaterialKey::OPACITY_MASK_MAP_BIT); _mask.set(MaterialKey::OPACITY_MASK_MAP_BIT); return (*this); }
        Builder& withMaskMap()        { _value.set(MaterialKey::OPACITY_MASK_MAP_BIT);  _mask.set(MaterialKey::OPACITY_MASK_MAP_BIT); return (*this); }

        Builder& withoutOpacityMapMode() { _value.reset(MaterialKey::OPACITY_MAP_MODE_BIT); _mask.set(MaterialKey::OPACITY_MAP_MODE_BIT); return (*this); }
        Builder& withOpacityMapMode() { _value.set(MaterialKey::OPACITY_MAP_MODE_BIT);  _mask.set(MaterialKey::OPACITY_MAP_MODE_BIT); return (*this); }

        Builder& withoutOpacityCutoff() { _value.reset(MaterialKey::OPACITY_CUTOFF_VAL_BIT); _mask.set(MaterialKey::OPACITY_CUTOFF_VAL_BIT); return (*this); }
        Builder& withOpacityCutoff() { _value.set(MaterialKey::OPACITY_CUTOFF_VAL_BIT);  _mask.set(MaterialKey::OPACITY_CUTOFF_VAL_BIT); return (*this); }

        Builder& withoutNormalMap()       { _value.reset(MaterialKey::NORMAL_MAP_BIT); _mask.set(MaterialKey::NORMAL_MAP_BIT); return (*this); }
        Builder& withNormalMap()        { _value.set(MaterialKey::NORMAL_MAP_BIT);  _mask.set(MaterialKey::NORMAL_MAP_BIT); return (*this); }

        Builder& withoutOcclusionMap()       { _value.reset(MaterialKey::OCCLUSION_MAP_BIT); _mask.set(MaterialKey::OCCLUSION_MAP_BIT); return (*this); }
        Builder& withOcclusionMap()        { _value.set(MaterialKey::OCCLUSION_MAP_BIT);  _mask.set(MaterialKey::OCCLUSION_MAP_BIT); return (*this); }

        Builder& withoutLightMap()       { _value.reset(MaterialKey::LIGHT_MAP_BIT); _mask.set(MaterialKey::LIGHT_MAP_BIT); return (*this); }
        Builder& withLightMap()        { _value.set(MaterialKey::LIGHT_MAP_BIT);  _mask.set(MaterialKey::LIGHT_MAP_BIT); return (*this); }

        Builder& withoutScattering()       { _value.reset(MaterialKey::SCATTERING_VAL_BIT); _mask.set(MaterialKey::SCATTERING_VAL_BIT); return (*this); }
        Builder& withScattering()        { _value.set(MaterialKey::SCATTERING_VAL_BIT);  _mask.set(MaterialKey::SCATTERING_VAL_BIT); return (*this); }

        Builder& withoutScatteringMap()       { _value.reset(MaterialKey::SCATTERING_MAP_BIT); _mask.set(MaterialKey::SCATTERING_MAP_BIT); return (*this); }
        Builder& withScatteringMap()        { _value.set(MaterialKey::SCATTERING_MAP_BIT);  _mask.set(MaterialKey::SCATTERING_MAP_BIT); return (*this); }


        // Convenient standard keys that we will keep on using all over the place
        static MaterialFilter opaqueAlbedo() { return Builder().withAlbedo().withoutTranslucentFactor().build(); }
    };

    // Item Filter operator testing if a key pass the filter
    bool test(const MaterialKey& key) const { return (key._flags & _mask) == (_value & _mask); }

    class Less {
    public:
        bool operator() (const MaterialFilter& left, const MaterialFilter& right) const {
            if (left._value.to_ulong() == right._value.to_ulong()) {
                return left._mask.to_ulong() < right._mask.to_ulong();
            } else {
                return left._value.to_ulong() < right._value.to_ulong();
            }
        }
    };
};

class Material {
public:
    typedef MaterialKey::MapChannel MapChannel;
    typedef std::map<MapChannel, TextureMapPointer> TextureMaps;

    Material();
    Material(const Material& material);
    virtual ~Material() = default;
    Material& operator= (const Material& material);

    const MaterialKey& getKey() const { return _key; }

    static const float DEFAULT_EMISSIVE;
    void setEmissive(const glm::vec3& emissive, bool isSRGB = true);
    glm::vec3 getEmissive(bool SRGB = true) const { return (SRGB ? ColorUtils::tosRGBVec3(_emissive) : _emissive); }

    static const float DEFAULT_OPACITY;
    void setOpacity(float opacity);
    float getOpacity() const { return _opacity; }

    static const MaterialKey::OpacityMapMode DEFAULT_OPACITY_MAP_MODE;
    void setOpacityMapMode(MaterialKey::OpacityMapMode opacityMapMode);
    MaterialKey::OpacityMapMode getOpacityMapMode() const;

    static const float DEFAULT_OPACITY_CUTOFF;
    void setOpacityCutoff(float opacityCutoff);
    float getOpacityCutoff() const { return _opacityCutoff; }

    static const MaterialKey::CullFaceMode DEFAULT_CULL_FACE_MODE;
    void setCullFaceMode(MaterialKey::CullFaceMode cullFaceMode) { _cullFaceMode = cullFaceMode; }
    MaterialKey::CullFaceMode getCullFaceMode() const { return _cullFaceMode; }

    // whether back faces keep the normal or flip it (MaterialKey::KEEP_BACK_FACE_NORMAL_BIT); a key bit that goes with
    // the cull face mode. Material JSON and glTF material extras call it doubleSidedNormals: "flip" or "keep"
    void setKeepBackFaceNormal(bool value) { _key.setKeepBackFaceNormal(value); }
    bool isKeepBackFaceNormal() const { return _key.isKeepBackFaceNormal(); }

    // how the lightmap lights the surface (MaterialKey::LIGHTMAP_FULL_BIT); a key bit, so it travels with the map
    static const MaterialKey::LightmapMode DEFAULT_LIGHTMAP_MODE;
    void setLightmapMode(MaterialKey::LightmapMode mode) { _key.setLightmapFull(mode == MaterialKey::LIGHTMAP_FULL); }
    MaterialKey::LightmapMode getLightmapMode() const {
        return _key.isLightmapFull() ? MaterialKey::LIGHTMAP_FULL : MaterialKey::LIGHTMAP_INDIRECT;
    }
    // the lightmap's offset and scale: light = offset + scale * the map's value
    void setLightmapParams(const glm::vec2& params);

    void setUnlit(bool value);
    bool isUnlit() const { return _key.isUnlit(); }

    static const float DEFAULT_ALBEDO;
    void setAlbedo(const glm::vec3& albedo, bool isSRGB = true);
    glm::vec3 getAlbedo(bool SRGB = true) const { return (SRGB ? ColorUtils::tosRGBVec3(_albedo) : _albedo); }

    static const float DEFAULT_METALLIC;
    void setMetallic(float metallic);
    float getMetallic() const { return _metallic; }

    static const float DEFAULT_ROUGHNESS;
    void setRoughness(float roughness);
    float getRoughness() const { return _roughness; }

    static const float DEFAULT_SCATTERING;
    void setScattering(float scattering);
    float getScattering() const { return _scattering; }

    // how much the occlusion map darkens: 0 not at all, 1 fully (glTF's occlusion strength, URP/Lit's Occlusion)
    static const float DEFAULT_OCCLUSION_STRENGTH;
    void setOcclusionStrength(float occlusionStrength);
    float getOcclusionStrength() const { return _occlusionStrength; }

    // how far the normal map tilts the normal: 0 not at all, 1 as drawn, more steeper (glTF's normal scale, URP/Lit's
    // Normal Map strength)
    static const float DEFAULT_NORMAL_SCALE;
    void setNormalScale(float normalScale);
    float getNormalScale() const { return _normalScale; }

    // how much light passes through the surface, 0 none to 1 all (glTF's KHR_materials_transmission, thin-walled)
    static const float DEFAULT_TRANSMISSION;
    void setTransmission(float transmission);
    float getTransmission() const { return _transmission; }

    // the strength of a clear coat over the surface, 0 none to 1 full, and its roughness (KHR_materials_clearcoat)
    static const float DEFAULT_CLEARCOAT;
    void setClearcoat(float clearcoat);
    float getClearcoat() const { return _clearcoat; }
    static const float DEFAULT_CLEARCOAT_ROUGHNESS;
    void setClearcoatRoughness(float clearcoatRoughness);
    float getClearcoatRoughness() const { return _clearcoatRoughness; }

    // see MaterialKey::ROUGHNESS_FROM_SMOOTHNESS_BIT and OCCLUSION_TEXCOORD0_BIT
    void setRoughnessFromSmoothness(bool value) { _key.setRoughnessFromSmoothness(value); }
    void setOcclusionTexcoord0(bool value) { _key.setOcclusionTexcoord0(value); }

    // The texture map to channel association
    static const int NUM_TEXCOORD_TRANSFORMS { 2 };
    void setTextureMap(MapChannel channel, const TextureMapPointer& textureMap);
    const TextureMaps& getTextureMaps() const { return _textureMaps; } // FIXME - not thread safe... 
    const TextureMapPointer getTextureMap(MapChannel channel) const;

    // Albedo maps cannot have opacity detected until they are loaded
    // This method allows const changing of the key/schemaBuffer without touching the map
    // return true if the opacity changed, flase otherwise
    bool resetOpacityMap() const;

    // conversion from legacy material properties to PBR equivalent
    static float shininessToRoughness(float shininess) { return 1.0f - shininess / 100.0f; }

    void setTextureTransforms(const Transform& transform, MaterialMappingMode mode, bool repeat);

    const std::string& getName() const { return _name; }
    void setName(const std::string& name) { _name = name; }

    const std::string& getModel() const { return _model; }
    void setModel(const std::string& model) { _model = model; }

    glm::mat4 getTexCoordTransform(uint i) const { return _texcoordTransforms[i]; }
    void setTexCoordTransform(uint i, const glm::mat4& mat4) { _texcoordTransforms[i] = mat4; }
    glm::vec2 getLightmapParams() const { return _lightmapParams; }
    glm::vec2 getMaterialParams() const { return _materialParams; }

    bool getDefaultFallthrough() const { return _defaultFallthrough; }
    void setDefaultFallthrough(bool defaultFallthrough) { _defaultFallthrough = defaultFallthrough; }

    enum ExtraFlagBit {
        TEXCOORDTRANSFORM0 = MaterialKey::NUM_FLAGS,
        TEXCOORDTRANSFORM1,
        LIGHTMAP_PARAMS,
        MATERIAL_PARAMS,
        CULL_FACE_MODE,

        NUM_TOTAL_FLAGS
    };
    std::unordered_map<uint, bool> getPropertyFallthroughs() { return _propertyFallthroughs; }
    bool getPropertyFallthrough(uint property) { return _propertyFallthroughs[property]; }
    void setPropertyDoesFallthrough(uint property) { _propertyFallthroughs[property] = true; }

    virtual bool isProcedural() const { return false; }
    virtual bool isEnabled() const { return true; }
    virtual bool isReady() const { return true; }
    virtual QString getProceduralString() const { return QString(); }

    static const std::string HIFI_PBR;
    static const std::string HIFI_SHADER_SIMPLE;

protected:
    std::string _name { "" };

private:
    std::string _model { HIFI_PBR };
    mutable MaterialKey _key { 0 };

    // Material properties
    glm::vec3 _emissive { DEFAULT_EMISSIVE };
    float _opacity { DEFAULT_OPACITY };
    glm::vec3 _albedo { DEFAULT_ALBEDO };
    float _roughness { DEFAULT_ROUGHNESS };
    float _metallic { DEFAULT_METALLIC };
    float _scattering { DEFAULT_SCATTERING };
    float _opacityCutoff { DEFAULT_OPACITY_CUTOFF };
    float _occlusionStrength { DEFAULT_OCCLUSION_STRENGTH };
    float _normalScale { DEFAULT_NORMAL_SCALE };
    float _transmission { DEFAULT_TRANSMISSION };
    float _clearcoat { DEFAULT_CLEARCOAT };
    float _clearcoatRoughness { DEFAULT_CLEARCOAT_ROUGHNESS };
    std::array<glm::mat4, NUM_TEXCOORD_TRANSFORMS> _texcoordTransforms;
    glm::vec2 _lightmapParams { 0.0, 1.0 };
    glm::vec2 _materialParams { 0.0, 1.0 };
    MaterialKey::CullFaceMode _cullFaceMode { DEFAULT_CULL_FACE_MODE };
    TextureMaps _textureMaps;

    bool _defaultFallthrough { false };
    std::unordered_map<uint, bool> _propertyFallthroughs { NUM_TOTAL_FLAGS };

    mutable std::recursive_mutex _textureMapsMutex;
};
typedef std::shared_ptr<Material> MaterialPointer;

class MaterialLayer {
public:
    MaterialLayer(MaterialPointer material, quint16 priority) : material(material), priority(priority) {}

    MaterialPointer material { nullptr };
    quint16 priority { 0 };
};

class MaterialLayerCompare {
public:
    bool operator() (MaterialLayer left, MaterialLayer right) {
        return left.priority < right.priority;
    }
};
typedef std::priority_queue<MaterialLayer, std::vector<MaterialLayer>, MaterialLayerCompare> MaterialLayerQueue;

class MultiMaterial : public MaterialLayerQueue {
public:
    MultiMaterial();

    void push(const MaterialLayer& value) {
        MaterialLayerQueue::push(value);
        _hasCalculatedTextureInfo = false;
        _needsUpdate = true;
    }

    bool remove(const MaterialPointer& value) {
        auto it = c.begin();
        while (it != c.end()) {
            if (it->material == value) {
                break;
            }
            it++;
        }
        if (it != c.end()) {
            c.erase(it);
            std::make_heap(c.begin(), c.end(), comp);
            _hasCalculatedTextureInfo = false;
            _needsUpdate = true;
            return true;
        } else {
            return false;
        }
    }

    // Schema to access the attribute values of the material
    class Schema {
    public:
        glm::vec3 _emissive { Material::DEFAULT_EMISSIVE }; // No Emissive
        float _opacity { Material::DEFAULT_OPACITY }; // Opacity = 1 => Not Transparent

        glm::vec3 _albedo { Material::DEFAULT_ALBEDO }; // Grey albedo => isAlbedo
        float _roughness { Material::DEFAULT_ROUGHNESS }; // Roughness = 1 => Not Glossy

        float _metallic { Material::DEFAULT_METALLIC }; // Not Metallic
        float _scattering { Material::DEFAULT_SCATTERING }; // Scattering info
        float _opacityCutoff { Material::DEFAULT_OPACITY_CUTOFF }; // Opacity cutoff applyed when using opacityMap as Mask 
        uint32_t _key { 0 }; // a copy of the materialKey

        // Texture Coord Transform Array
        glm::mat4 _texcoordTransforms[Material::NUM_TEXCOORD_TRANSFORMS];

        glm::vec2 _lightmapParams { 0.0, 1.0 };

        // x: material mode (0 for UV, 1 for PROJECTED)
        // y: 1 for texture repeat, 0 for discard outside of 0 - 1
        glm::vec2 _materialParams { 0.0, 1.0 };

        float _occlusionStrength { Material::DEFAULT_OCCLUSION_STRENGTH };
        float _transmission { Material::DEFAULT_TRANSMISSION };
        float _clearcoat { Material::DEFAULT_CLEARCOAT };
        float _clearcoatRoughness { Material::DEFAULT_CLEARCOAT_ROUGHNESS };

        float _normalScale { Material::DEFAULT_NORMAL_SCALE };
        glm::vec3 _spare { 0.0f };

        Schema() {
            for (auto& transform : _texcoordTransforms) {
                transform = glm::mat4();
            }
        }
    };

    gpu::BufferView& getSchemaBuffer() { return _schemaBuffer; }
    graphics::MaterialKey getMaterialKey() const { return graphics::MaterialKey(_schemaBuffer.get<graphics::MultiMaterial::Schema>()._key); }
    const gpu::TextureTablePointer& getTextureTable() const { return _textureTable; }

    void setCullFaceMode(graphics::MaterialKey::CullFaceMode cullFaceMode) { _cullFaceMode = cullFaceMode; }
    graphics::MaterialKey::CullFaceMode getCullFaceMode() const { return _cullFaceMode; }

    void setNeedsUpdate(bool needsUpdate) { _needsUpdate = needsUpdate; }
    void setTexturesLoading(bool value) { _texturesLoading = value; }
    void setInitialized() { _initialized = true; }

    bool shouldUpdate() const { return !_initialized || _needsUpdate || _texturesLoading; }

    int getTextureCount() const { calculateMaterialInfo(); return _textureCount; }
    size_t getTextureSize()  const { calculateMaterialInfo(); return _textureSize; }
    bool hasTextureInfo() const { return _hasCalculatedTextureInfo; }

private:
    gpu::BufferView _schemaBuffer;
    graphics::MaterialKey::CullFaceMode _cullFaceMode { graphics::Material::DEFAULT_CULL_FACE_MODE };
    gpu::TextureTablePointer _textureTable { std::make_shared<gpu::TextureTable>() };
    bool _needsUpdate { false };
    bool _texturesLoading { false };
    bool _initialized { false };

    mutable size_t _textureSize { 0 };
    mutable int _textureCount { 0 };
    mutable bool _hasCalculatedTextureInfo { false };
    void calculateMaterialInfo() const;
};

};

#endif
