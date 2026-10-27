//
//  Created by Bradley Austin Davis on 2015/09/05
//  Copyright 2013-2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#pragma once

#include <atomic>

#include <QtCore/qglobal.h>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonArray>

#include <gpu/Shader.h>
#include <gpu/Pipeline.h>
#include <gpu/Batch.h>
#include <material-networking/ShaderCache.h>
#include <material-networking/TextureCache.h>
#include "ProceduralMaterialCache.h"

using UniformLambdas = std::list<std::function<void(gpu::Batch& batch)>>;
const size_t MAX_PROCEDURAL_TEXTURE_CHANNELS{ 4 };

/**jsdoc
 * An object containing user-defined uniforms for communicating data to shaders.
 * @typedef {object} ProceduralUniforms
 */

/**jsdoc
 * The data used to define a Procedural shader material.
 * @typedef {object} ProceduralData
 * @property {number} version=1 - The version of the procedural shader.
 * @property {string} vertexShaderURL - A link to a vertex shader.  Currently, only GLSL shaders are supported.  The shader must implement a different method depending on the version.
 *     If a procedural material contains a vertex shader, the bounding box of the material entity is used to cull the object to which the material is applied
 *     (a Material entity applied by tag leaves each model its own).
 * @property {string} fragmentShaderURL - A link to a fragment shader.  Currently, only GLSL shaders are supported.  The shader must implement a different method depending on the version.
 *     <code>shaderUrl</code> is an alias.
 * @property {string[]} channels=[] - An array of input texture URLs.  Currently, up to 4 are supported.
 *     <p>On a model, the fragment shader can also read the material beneath it (the model's own, or the layers below):
 *     <code>getUnderlyingAlbedo(uv)</code> (colour and opacity), <code>getUnderlyingNormal(uv)</code> (world space, with
 *     its normal map), <code>isUnderlyingMasked()</code>, <code>getUnderlyingOpacityCutoff()</code>,
 *     <code>getUnderlyingRoughness(uv)</code>, <code>getUnderlyingMetallic(uv)</code>, <code>getUnderlyingOcclusion(uv)</code>
 *     (an ORM texture gives all three) and <code>getUnderlyingEmissive()</code> (its factor),
 *     with <code>uv</code> the mesh's first texture coordinates, <code>_texCoord0</code>.</p>
 * @property {ProceduralUniforms} uniforms={} - A {@link ProceduralUniforms} object containing all the custom uniforms to be passed to the shader.
 * @property {string} cullFaceMode="CULL_NONE" - Which faces it draws: <code>"CULL_NONE"</code> (both, the default),
 *     <code>"CULL_BACK"</code>, <code>"CULL_FRONT"</code>, or <code>"underlying"</code>: as the material beneath it on a
 *     model (a glTF model's single-sided parts without their backs, its double-sided ones whole).
 */

struct ProceduralData {
    static QJsonValue getProceduralData(const QString& proceduralJson);
    static ProceduralData parse(const QString& userDataJson);
    void parse(const QJsonObject&);

    // Rendering object descriptions, from userData
    uint8_t version{ 0 };
    QUrl fragmentShaderUrl;
    QUrl vertexShaderUrl;
    QJsonObject uniforms;
    QJsonArray channels;
    // which faces it draws: both (CULL_NONE, the default), CULL_BACK or CULL_FRONT, or as the material beneath it on a
    // model part (cullFaceModeUnderlying: a glTF model's single-sided parts lose their backs, its double-sided keep them)
    graphics::MaterialKey::CullFaceMode cullFaceMode { graphics::MaterialKey::CULL_NONE };
    bool cullFaceModeUnderlying { false };
};

class ProceduralProgramKey {
public:
    enum FlagBit
    {
        IS_TRANSPARENT = 0,
        IS_SKINNED,
        IS_SKINNED_DQ,
        IS_FORWARD,
        IS_CULL_FRONT,
        IS_CULL_BACK,

        NUM_FLAGS
    };
    typedef std::bitset<NUM_FLAGS> Flags;

    Flags _flags;

    bool isTransparent() const { return _flags[IS_TRANSPARENT]; }
    bool isSkinned() const { return _flags[IS_SKINNED]; }
    bool isSkinnedDQ() const { return _flags[IS_SKINNED_DQ]; }
    bool isForward() const { return _flags[IS_FORWARD]; }
    graphics::MaterialKey::CullFaceMode getCullFaceMode() const {
        return _flags[IS_CULL_BACK] ? graphics::MaterialKey::CULL_BACK
             : _flags[IS_CULL_FRONT] ? graphics::MaterialKey::CULL_FRONT : graphics::MaterialKey::CULL_NONE;
    }
    void setCullFaceMode(graphics::MaterialKey::CullFaceMode mode) {
        _flags.set(IS_CULL_FRONT, mode == graphics::MaterialKey::CULL_FRONT);
        _flags.set(IS_CULL_BACK, mode == graphics::MaterialKey::CULL_BACK);
    }

    // forward: the view lights in place (the forward path), so an opaque procedural draws the variant that lights itself;
    // a transparent one lights itself in either path. underlyingCull: the cull face mode of the material beneath (a
    // model part's), which a procedural asking for it draws with (ProceduralData::cullFaceModeUnderlying)
    ProceduralProgramKey(bool transparent = false, bool isSkinned = false, bool isSkinnedDQ = false, bool forward = false,
                         graphics::MaterialKey::CullFaceMode underlyingCull = graphics::MaterialKey::CULL_NONE) {
        _flags.set(IS_TRANSPARENT, transparent);
        _flags.set(IS_SKINNED, isSkinned);
        _flags.set(IS_SKINNED_DQ, isSkinnedDQ);
        _flags.set(IS_FORWARD, forward && !transparent);
        setCullFaceMode(underlyingCull);
    }
};
namespace std {
template <>
struct hash<ProceduralProgramKey> {
    size_t operator()(const ProceduralProgramKey& key) const {
        return std::hash<std::bitset<ProceduralProgramKey::FlagBit::NUM_FLAGS>>()(key._flags);
    }
};
}  // namespace std
inline bool operator==(const ProceduralProgramKey& a, const ProceduralProgramKey& b) {
    return a._flags == b._flags;
}
inline bool operator!=(const ProceduralProgramKey& a, const ProceduralProgramKey& b) {
    return a._flags != b._flags;
}

// FIXME better encapsulation
// FIXME better mechanism for extending to things rendered using shaders other than simple.slv
struct Procedural {
public:
    Procedural();
    void setProceduralData(const ProceduralData& proceduralData);

    bool isReady() const;
    bool isEnabled() const { return _enabled; }
    // this variant's program failed to compile on this GPU: known from the frame after its first prepare (the backend
    // compiles when it first draws with it, and draws nothing then)
    bool compilationFailed(const ProceduralProgramKey& key) const;
    // inputsBuffer, when given, takes this draw's standard inputs (iWorldPosition, iWorldScale, iWorldOrientation...)
    // instead of the procedural's own buffer: a buffer's content is uploaded once a frame, so one procedural drawn at
    // many places (a Material entity applied to every model with a tag) needs a buffer per place, or every draw gets
    // the last one's
    void prepare(gpu::Batch& batch,
                 const glm::vec3& position,
                 const glm::vec3& size,
                 const glm::quat& orientation,
                 const uint64_t& created,
                 const ProceduralProgramKey key = ProceduralProgramKey(),
                 const gpu::BufferPointer& inputsBuffer = nullptr);
    static gpu::BufferPointer makeInputsBuffer();

    glm::vec4 getColor(const glm::vec4& entityColor) const;
    uint64_t getFadeStartTime() const { return _fadeStartTime; }
    bool isFading() const { return _doesFade && _isFading; }
    void setIsFading(bool isFading) { _isFading = isFading; }
    void setDoesFade(bool doesFade) { _doesFade = doesFade; }

    bool hasVertexShader() const;

    // Whether this material's fragment text is one the app was built with (shader::builtTexts()): asked by code that
    // must decide, on graphics that can't build a shader material's text, whether the material can draw at all.
    // PENDING while the text is still being fetched (fragmentTextResource() says when that ends); NOT_BUILT also for
    // a failed fetch, no fragment text, a vertex text or uniforms of its own. Takes the lock and may read a file's
    // time and text: for a material's load, never a draw or a per-frame update.
    enum class BuiltTextState { PENDING, BUILT, NOT_BUILT };
    BuiltTextState builtTextState();
    // How many times the shader's identity (text address, version, uniform names) has changed; any thread, no lock.
    // Equal to an earlier reading = nothing an ask ahead depends on has changed since.
    uint32_t shaderChangeCount() const { return _shaderChangeCount.load(std::memory_order_relaxed); }
    // The pipeline a draw with this key will set, for the pipeline build-ahead list (gpu/BuildAhead.h); made now if it
    // isn't yet (objects only: nothing is compiled here). Only on graphics that can't build a material's text, from
    // the text in hand (ask builtTextState() first, where the material is loaded): for one of the app's built
    // texts, and, when ownTextToo is given, for any other text too (such graphics draw it with the plain template's
    // one shared pipeline; without an ask the first such material's first draw makes it). Null otherwise.
    // Takes the lock: for where content is made or its key changes, never a draw or frame.
    gpu::PipelinePointer pipelineAhead(const ProceduralProgramKey& key, bool ownTextToo = false);
    // the fetch of the fragment text, null when the text is a local file or there is none
    QSharedPointer<Resource> fragmentTextResource() const;
    void setBoundOperator(const std::function<AABox()>& boundOperator) { _boundOperator = boundOperator; }
    bool hasBoundOperator() const { return (bool)_boundOperator; }
    AABox getBound() { return _boundOperator(); }

    // The built-in templates a builder's shader text goes into, by id: prepare() reads them from the app's one table of
    // shader sources (shader::Source::get, const) and copies one only where it builds a program. Up to 1.1.5 these
    // were six whole copies of the sources in every Procedural, so every plain Box, Sphere or Shape entity (its
    // renderer keeps a ProceduralMaterial, shader or not) carried 1.12 MB it never read. An id left unset reads the
    // table's empty source (not valid()).
    uint32_t _vertexSourceId{ shader::INVALID_SHADER };
    uint32_t _vertexSourceSkinnedId{ shader::INVALID_SHADER };
    uint32_t _vertexSourceSkinnedDQId{ shader::INVALID_SHADER };
    uint32_t _opaqueFragmentSourceId{ shader::INVALID_SHADER };
    uint32_t _opaqueForwardFragmentSourceId{ shader::INVALID_SHADER };   // lit in place, for the forward path (unset: the opaque one)
    uint32_t _transparentFragmentSourceId{ shader::INVALID_SHADER };

    gpu::StatePointer _opaqueState{ std::make_shared<gpu::State>() };
    gpu::StatePointer _transparentState{ std::make_shared<gpu::State>() };

    static std::function<void(gpu::StatePointer)> opaqueStencil;
    static std::function<void(gpu::StatePointer)> transparentStencil;

protected:
    // DO NOT TOUCH
    // We have to pack these in a particular way to match the ProceduralCommon.slh
    // layout.
    struct StandardInputs {
        vec4 date;
        vec4 position;
        vec4 scale;
        float timeSinceLastCompile;
        float timeSinceFirstCompile;
        float timeSinceEntityCreation;
        int frameCount;
        vec4 resolution[4];
        mat4 orientation;
    };

    static_assert(0 == offsetof(StandardInputs, date), "ProceduralOffsets");
    static_assert(16 == offsetof(StandardInputs, position), "ProceduralOffsets");
    static_assert(32 == offsetof(StandardInputs, scale), "ProceduralOffsets");
    static_assert(48 == offsetof(StandardInputs, timeSinceLastCompile), "ProceduralOffsets");
    static_assert(52 == offsetof(StandardInputs, timeSinceFirstCompile), "ProceduralOffsets");
    static_assert(56 == offsetof(StandardInputs, timeSinceEntityCreation), "ProceduralOffsets");
    static_assert(60 == offsetof(StandardInputs, frameCount), "ProceduralOffsets");
    static_assert(64 == offsetof(StandardInputs, resolution), "ProceduralOffsets");
    static_assert(128 == offsetof(StandardInputs, orientation), "ProceduralOffsets");

    // Procedural metadata
    ProceduralData _data;

    bool _enabled{ false };
    uint64_t _lastCompile{ 0 };
    uint64_t _firstCompile{ 0 };
    int32_t _frameCount{ 0 };

    // Rendering object descriptions
    QString _vertexShaderSource;
    QString _vertexShaderPath;
    uint64_t _vertexShaderModified{ 0 };
    NetworkShaderPointer _networkVertexShader;
    QString _fragmentShaderSource;
    QString _fragmentShaderPath;
    // the fragment text is one of the app's own files (procedural::isTheAppsOwnShaderFile), set with the address:
    // such a material never raises the "shaders show plain" count
    bool _fragmentIsTheApps{ false };
    uint64_t _fragmentShaderModified{ 0 };
    NetworkShaderPointer _networkFragmentShader;
    bool _shaderDirty{ true };
    bool _uniformsDirty{ true };

    // Rendering objects
    UniformLambdas _uniforms;
    NetworkTexturePointer _channels[MAX_PROCEDURAL_TEXTURE_CHANNELS];

    std::unordered_map<ProceduralProgramKey, gpu::PipelinePointer> _proceduralPipelines;

    StandardInputs _standardInputs;
    gpu::BufferPointer _standardInputsBuffer;
    gpu::BufferPointer _currentInputsBuffer;   // the draw's (see prepare), or _standardInputsBuffer

    // Entity metadata
    glm::vec3 _entityDimensions;
    glm::vec3 _entityPosition;
    glm::mat3 _entityOrientation;
    uint64_t _entityCreated;

    // The text, the version or the uniforms' names changed: the next draw sets its uniforms up again (_shaderDirty,
    // cleared by that draw) and the programs made before the change are let go by the next draw or ask ahead,
    // whichever comes first (_pipelinesStale, cleared there). The ONE way either is set: never write _shaderDirty
    // alone (protected, not private, for the unit tests' stand-in material, which changes the text in place).
    // Each call is also counted (shaderChangeCount) for an asker that wants to know whether anything changed since
    // it last asked, without taking this material's lock or reading its text.
    void shaderChanged() { _shaderDirty = true; _pipelinesStale = true; ++_shaderChangeCount; }

private:
    void setupUniforms();
    // all with _mutex held
    void readFragmentText();
    const shader::BuiltText* builtText();
    gpu::PipelinePointer makePipeline(const ProceduralProgramKey& key, bool ahead);
    void dropPipelinesIfStale();
    void startClock();
    // keys whose pipeline pipelineAhead made and no draw has used yet (a few at most; emptied with the programs)
    std::vector<ProceduralProgramKey> _madeAheadNotDrawn;
    // of those, the keys given the plain template in place of the material's own text: counted for the app's
    // "shaders show plain" notice at their first draw, not at their making
    std::vector<ProceduralProgramKey> _plainMadeAheadNotDrawn;
    bool _pipelinesStale{ true };
    std::atomic<uint32_t> _shaderChangeCount{ 0 };

    // the built table's entry for the fragment text in hand, looked up once a text (see builtText())
    const shader::BuiltText* _builtText{ nullptr };
    bool _builtTextLookedUp{ false };
    // the key its pipeline is kept under: the faces it draws are its own choice, or the material beneath's that the
    // caller gave
    ProceduralProgramKey getDrawKey(const ProceduralProgramKey& key) const;

    mutable uint64_t _fadeStartTime{ 0 };
    mutable bool _hasStartedFade{ false };
    mutable bool _isFading{ false };
    bool _doesFade{ true };
    ProceduralProgramKey _prevKey;

    std::function<AABox()> _boundOperator{ nullptr };

    mutable std::mutex _mutex;
};

namespace procedural {
// The entry of shader::builtTexts() made from exactly these bytes for this material version, or null: the size, then
// the SHA-256 of the bytes as they are (no newline or encoding change, as the build hashed the file).
const shader::BuiltText* findBuiltText(const QByteArray& text, int version);

// How many programs made from shader materials got the app's own built fragment in place of one made from text, since
// the app started (counted where a program is made, Procedural::prepare; the first few are also said in the log)
uint32_t builtProgramsMade();
// Whether this address is one of the app's own shader files (inside its installed scripts or resources, by
// canonical path, or qrc): see Procedural.cpp.
bool isTheAppsOwnShaderFile(const QUrl& url);
}

namespace graphics {

class ProceduralMaterial : public NetworkMaterial {
public:
    ProceduralMaterial() : NetworkMaterial() { initializeProcedural(); }
    ProceduralMaterial(const NetworkMaterial& material) : NetworkMaterial(material) { initializeProcedural(); }

    bool isProcedural() const override { return true; }
    bool isEnabled() const override { return _procedural.isEnabled(); }
    bool isReady() const override { return _procedural.isReady(); }
    bool compilationFailed(const ProceduralProgramKey& key) const { return _procedural.compilationFailed(key); }
    QString getProceduralString() const override { return _proceduralString; }

    void setProceduralData(const QString& data) {
        _proceduralString = data;
        _procedural.setProceduralData(ProceduralData::parse(data));
    }
    glm::vec4 getColor(const glm::vec4& color) const { return _procedural.getColor(color); }
    bool isFading() const { return _procedural.isFading(); }
    void setIsFading(bool isFading) { _procedural.setIsFading(isFading); }
    uint64_t getFadeStartTime() const { return _procedural.getFadeStartTime(); }
    bool hasVertexShader() const { return _procedural.hasVertexShader(); }
    Procedural::BuiltTextState builtTextState() { return _procedural.builtTextState(); }
    uint32_t shaderChangeCount() const { return _procedural.shaderChangeCount(); }
    gpu::PipelinePointer pipelineAhead(const ProceduralProgramKey& key, bool ownTextToo = false) {
        return _procedural.pipelineAhead(key, ownTextToo);
    }
    QSharedPointer<Resource> fragmentTextResource() const { return _procedural.fragmentTextResource(); }
    void prepare(gpu::Batch& batch,
                 const glm::vec3& position,
                 const glm::vec3& size,
                 const glm::quat& orientation,
                 const uint64_t& created,
                 const ProceduralProgramKey key = ProceduralProgramKey(),
                 const gpu::BufferPointer& inputsBuffer = nullptr) {
        _procedural.prepare(batch, position, size, orientation, created, key, inputsBuffer);
    }

    void initializeProcedural();

    void setBoundOperator(const std::function<AABox()>& boundOperator) { _procedural.setBoundOperator(boundOperator); }
    bool hasBoundOperator() const { return _procedural.hasBoundOperator(); }
    AABox getBound() { return _procedural.getBound(); }

private:
    QString _proceduralString;
    Procedural _procedural;
};
typedef std::shared_ptr<ProceduralMaterial> ProceduralMaterialPointer;

}  // namespace graphics