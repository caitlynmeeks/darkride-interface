//
//  ProceduralTemplateTests.cpp
//  tests/procedural/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ProceduralTemplateTests.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonObject>

#include <DependencyManager.h>
#include <Trace.h>
#include <gpu/Batch.h>
#include <gpu/Pipeline.h>
#include <gpu/Shader.h>
#include <procedural/Procedural.h>
#include <shaders/Shaders.h>

QTEST_MAIN(ProceduralTemplateTests)

namespace {

const std::string TEXT_ALPHA = "// builder-text-alpha-5c1e\nvec3 getProceduralColor() { return vec3(1.0, 0.0, 0.0); }\n";
const std::string TEXT_BETA = "// builder-text-beta-9d27\nvec3 getProceduralColor() { return vec3(0.0, 1.0, 0.0); }\n";
const std::string MARK_ALPHA = "builder-text-alpha-5c1e";
const std::string MARK_BETA = "builder-text-beta-9d27";

void addString(QCryptographicHash& hash, const std::string& text) {
    const quint64 size = text.size();
    // (QByteArray::fromRawData, not QByteArrayView: the same bytes with no copy, and it also builds on Qt 5)
    hash.addData(QByteArray::fromRawData((const char*)&size, (int)sizeof(size)));
    hash.addData(QByteArray::fromRawData(text.data(), (int)text.size()));
}

void addLocations(QCryptographicHash& hash, const shader::Reflection::LocationMap& locations) {
    const std::map<std::string, int32_t> sorted(locations.begin(), locations.end());
    addString(hash, std::to_string(sorted.size()));
    for (const auto& entry : sorted) {
        addString(hash, entry.first);
        addString(hash, std::to_string(entry.second));
    }
}

// Everything a source holds, in a fixed order: its name, every dialect and variant's texts, binary and reflection, and
// its replacements
void addSource(QCryptographicHash& hash, const shader::Source& source) {
    addString(hash, source.name);
    std::vector<int> dialects;
    for (const auto& entry : source.dialectSources) {
        dialects.push_back((int)entry.first);
    }
    std::sort(dialects.begin(), dialects.end());
    addString(hash, std::to_string(dialects.size()));
    for (int dialect : dialects) {
        const auto& variantSources = source.dialectSources.at((shader::Dialect)dialect).variantSources;
        std::vector<int> variants;
        for (const auto& entry : variantSources) {
            variants.push_back((int)entry.first);
        }
        std::sort(variants.begin(), variants.end());
        addString(hash, std::to_string(dialect) + "/" + std::to_string(variants.size()));
        for (int variant : variants) {
            const auto& variantSource = variantSources.at((shader::Variant)variant);
            addString(hash, variantSource.scribe);
            addString(hash, std::string(variantSource.spirv.begin(), variantSource.spirv.end()));
            addString(hash, variantSource.glsl);
            addLocations(hash, variantSource.reflection.inputs);
            addLocations(hash, variantSource.reflection.outputs);
            addLocations(hash, variantSource.reflection.textures);
            addLocations(hash, variantSource.reflection.uniformBuffers);
            addLocations(hash, variantSource.reflection.resourceBuffers);
            addLocations(hash, variantSource.reflection.uniforms);
        }
    }
    const std::map<std::string, std::string> replacements(source.replacements.begin(), source.replacements.end());
    addString(hash, std::to_string(replacements.size()));
    for (const auto& entry : replacements) {
        addString(hash, entry.first);
        addString(hash, entry.second);
    }
}

// The whole table: every shader the app carries, by id
QByteArray tableDigest() {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::vector<uint32_t> ids = shader::allShaders();
    std::sort(ids.begin(), ids.end());
    for (uint32_t id : ids) {
        addString(hash, std::to_string(id));
        addSource(hash, shader::Source::get(id));
    }
    return hash.result().toHex();
}

bool inTable(uint32_t id) {
    const auto& ids = shader::allShaders();
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// A Procedural given its text directly (no file, no network), as prepare() finds it once a builder's shader has loaded
struct TestProcedural : public Procedural {
    // the six a material's Procedural carries (graphics::ProceduralMaterial::initializeProcedural)
    void setMaterialTemplates() {
        _vertexSourceId = shader::render_utils::vertex::simple_procedural;
        _vertexSourceSkinnedId = shader::render_utils::vertex::simple_procedural_deformed;
        _vertexSourceSkinnedDQId = shader::render_utils::vertex::simple_procedural_deformeddq;
        _opaqueFragmentSourceId = shader::render_utils::fragment::simple_procedural;
        _opaqueForwardFragmentSourceId = shader::render_utils::fragment::simple_procedural_forward;
        _transparentFragmentSourceId = shader::render_utils::fragment::simple_procedural_translucent;
    }

    void setText(const std::string& fragment, const std::string& vertex = std::string()) {
        _data.version = 3;
        _fragmentShaderSource = QString::fromStdString(fragment);
        _vertexShaderSource = QString::fromStdString(vertex);
        _shaderDirty = true;
    }

    void setUniformNames(const QStringList& names) {
        QJsonObject uniforms;
        for (const auto& name : names) {
            uniforms[name] = 1.0;
        }
        _data.uniforms = uniforms;
        _shaderDirty = true;
    }

    gpu::ShaderPointer build(const ProceduralProgramKey& key) {
        gpu::Batch batch("ProceduralTemplateTests");
        prepare(batch, glm::vec3(0.0f), glm::vec3(1.0f), glm::quat(), 0, key);
        auto pipeline = _proceduralPipelines.find(key);
        return pipeline == _proceduralPipelines.end() ? gpu::ShaderPointer() : pipeline->second->getProgram();
    }

    size_t pipelineCount() const { return _proceduralPipelines.size(); }
};

gpu::ShaderPointer domainShader(const gpu::ShaderPointer& program, gpu::Shader::Type type) {
    if (program) {
        for (const auto& shader : program->getShaders()) {
            if (shader && shader->getType() == type) {
                return shader;
            }
        }
    }
    return gpu::ShaderPointer();
}

std::string textOf(const gpu::ShaderPointer& shader) {
    return shader ? shader->getSource().getSource(shader::DEFAULT_DIALECT, shader::Variant::Mono) : std::string();
}

std::string nameOf(const gpu::ShaderPointer& program, gpu::Shader::Type type) {
    auto shader = domainShader(program, type);
    return shader ? shader->getSource().name : std::string("(none)");
}

bool has(const std::string& text, const std::string& mark) {
    return text.find(mark) != std::string::npos;
}

const ProceduralProgramKey OPAQUE_KEY(false, false, false, false);
const ProceduralProgramKey FORWARD_KEY(false, false, false, true);
const ProceduralProgramKey TRANSPARENT_KEY(true, false, false, false);
const ProceduralProgramKey SKINNED_KEY(false, true, false, false);
const ProceduralProgramKey SKINNED_DQ_KEY(false, true, true, false);

}  // namespace

void ProceduralTemplateTests::initTestCase() {
    DependencyManager::set<tracing::Tracer>();  // making a program profiles itself
    _tableAtStart = tableDigest();
    QVERIFY(!shader::allShaders().empty());
    for (uint32_t id : { (uint32_t)shader::render_utils::vertex::simple_procedural,
                         (uint32_t)shader::render_utils::vertex::simple_procedural_deformed,
                         (uint32_t)shader::render_utils::vertex::simple_procedural_deformeddq,
                         (uint32_t)shader::render_utils::fragment::simple_procedural,
                         (uint32_t)shader::render_utils::fragment::simple_procedural_forward,
                         (uint32_t)shader::render_utils::fragment::simple_procedural_translucent,
                         (uint32_t)shader::graphics::vertex::skybox,
                         (uint32_t)shader::procedural::fragment::proceduralSkybox }) {
        QVERIFY2(shader::Source::get(id).valid(), std::to_string(id).c_str());
    }
    qInfo() << "sizeof(Procedural) =" << sizeof(Procedural) << "bytes; shaders in the table:" << shader::allShaders().size()
            << "; table sha256" << _tableAtStart.left(16);
}

void ProceduralTemplateTests::unsetIdReadsTheOneEmptySource() {
    // an id that is not in the table: found by a lookup that never inserts, answered with one shared empty source
    const uint32_t unknownIds[] = { shader::INVALID_SHADER, 0u, 0x7fffffffu, 0xfffffffeu };
    const shader::Source& empty = shader::Source::get(shader::INVALID_SHADER);
    QVERIFY(!empty.valid());
    QVERIFY(empty.replacements.empty());
    for (uint32_t id : unknownIds) {
        if (inTable(id)) {
            continue;
        }
        const shader::Source& source = shader::Source::get(id);
        QVERIFY(!source.valid());
        QCOMPARE((const void*)&source, (const void*)&empty);
    }
    QCOMPARE(tableDigest(), _tableAtStart);

    // a Procedural with no id set builds nothing that reads outside the table: its program's sources are empty
    TestProcedural procedural;
    procedural.setText(TEXT_ALPHA);
    auto program = procedural.build(OPAQUE_KEY);
    QVERIFY(program);
    QVERIFY(!domainShader(program, gpu::Shader::VERTEX)->getSource().valid());
    QVERIFY(!domainShader(program, gpu::Shader::PIXEL)->getSource().valid());
    QCOMPARE(tableDigest(), _tableAtStart);
}

void ProceduralTemplateTests::eachKeyTakesItsTemplate() {
    TestProcedural procedural;
    procedural.setMaterialTemplates();
    procedural.setText(TEXT_ALPHA, TEXT_ALPHA);

    const auto name = [](uint32_t id) { return shader::Source::get(id).name; };
    struct Row {
        ProceduralProgramKey key;
        uint32_t vertex;
        uint32_t fragment;
    };
    const Row rows[] = {
        { OPAQUE_KEY, shader::render_utils::vertex::simple_procedural, shader::render_utils::fragment::simple_procedural },
        { FORWARD_KEY, shader::render_utils::vertex::simple_procedural, shader::render_utils::fragment::simple_procedural_forward },
        { TRANSPARENT_KEY, shader::render_utils::vertex::simple_procedural,
          shader::render_utils::fragment::simple_procedural_translucent },
        { SKINNED_KEY, shader::render_utils::vertex::simple_procedural_deformed, shader::render_utils::fragment::simple_procedural },
        { SKINNED_DQ_KEY, shader::render_utils::vertex::simple_procedural_deformeddq,
          shader::render_utils::fragment::simple_procedural },
    };
    for (const auto& row : rows) {
        auto program = procedural.build(row.key);
        QVERIFY(program);
        QCOMPARE(nameOf(program, gpu::Shader::VERTEX), name(row.vertex));
        QCOMPARE(nameOf(program, gpu::Shader::PIXEL), name(row.fragment));
        // the text went into this program's own copies
        QVERIFY(has(textOf(domainShader(program, gpu::Shader::PIXEL)), MARK_ALPHA));
        QVERIFY(has(textOf(domainShader(program, gpu::Shader::VERTEX)), MARK_ALPHA));
    }
    QCOMPARE(procedural.pipelineCount(), (size_t)5);

    // a second draw with a key already built makes no new program
    auto first = procedural.build(OPAQUE_KEY);
    auto again = procedural.build(OPAQUE_KEY);
    QCOMPARE(first.get(), again.get());
    QCOMPARE(tableDigest(), _tableAtStart);
}

void ProceduralTemplateTests::unsetVariantsFallBackToTheOpaqueTemplate() {
    // a sky's Procedural sets a vertex and an opaque fragment template only (ProceduralSkybox)
    TestProcedural procedural;
    procedural._vertexSourceId = shader::graphics::vertex::skybox;
    procedural._opaqueFragmentSourceId = shader::procedural::fragment::proceduralSkybox;
    procedural.setText(TEXT_ALPHA);

    const std::string vertexName = shader::Source::get(shader::graphics::vertex::skybox).name;
    const std::string fragmentName = shader::Source::get(shader::procedural::fragment::proceduralSkybox).name;
    for (const auto& key : { OPAQUE_KEY, FORWARD_KEY, TRANSPARENT_KEY }) {
        auto program = procedural.build(key);
        QVERIFY(program);
        QCOMPARE(nameOf(program, gpu::Shader::VERTEX), vertexName);
        QCOMPARE(nameOf(program, gpu::Shader::PIXEL), fragmentName);
        QVERIFY(has(textOf(domainShader(program, gpu::Shader::PIXEL)), MARK_ALPHA));
    }
    QCOMPARE(tableDigest(), _tableAtStart);
}

void ProceduralTemplateTests::builderTextStaysInItsOwnProgram() {
    TestProcedural alpha;
    alpha.setMaterialTemplates();
    alpha.setText(TEXT_ALPHA, TEXT_ALPHA);
    for (const auto& key : { OPAQUE_KEY, FORWARD_KEY, TRANSPARENT_KEY, SKINNED_KEY, SKINNED_DQ_KEY }) {
        QVERIFY(alpha.build(key));
    }
    // the table's templates carry no builder text, and nothing else in the table changed
    for (uint32_t id : shader::allShaders()) {
        const auto& source = shader::Source::get(id);
        QVERIFY(source.replacements.empty());
        for (const auto& dialect : source.dialectSources) {
            for (const auto& variant : dialect.second.variantSources) {
                QVERIFY(!has(variant.second.scribe, MARK_ALPHA));
                QVERIFY(!has(variant.second.glsl, MARK_ALPHA));
            }
        }
    }
    QCOMPARE(tableDigest(), _tableAtStart);

    // a second material with another text: its programs carry its own text and none of the first's
    TestProcedural beta;
    beta.setMaterialTemplates();
    beta.setText(TEXT_BETA, TEXT_BETA);
    for (const auto& key : { OPAQUE_KEY, FORWARD_KEY, TRANSPARENT_KEY }) {
        auto program = beta.build(key);
        for (auto type : { gpu::Shader::VERTEX, gpu::Shader::PIXEL }) {
            const std::string text = textOf(domainShader(program, type));
            QVERIFY(has(text, MARK_BETA));
            QVERIFY(!has(text, MARK_ALPHA));
        }
    }

    // a material with no text of its own builds from the clean templates
    TestProcedural plain;
    plain.setMaterialTemplates();
    plain.setText(std::string());
    for (const auto& key : { OPAQUE_KEY, FORWARD_KEY, TRANSPARENT_KEY }) {
        auto program = plain.build(key);
        for (auto type : { gpu::Shader::VERTEX, gpu::Shader::PIXEL }) {
            const std::string text = textOf(domainShader(program, type));
            QVERIFY(!text.empty());
            QVERIFY(!has(text, MARK_ALPHA));
            QVERIFY(!has(text, MARK_BETA));
        }
    }

    // one material, its text changed between two keys: each program keeps the text it was built with
    TestProcedural changing;
    changing.setMaterialTemplates();
    changing.setText(TEXT_ALPHA);
    auto opaque = changing.build(OPAQUE_KEY);
    const std::string opaqueText = textOf(domainShader(opaque, gpu::Shader::PIXEL));
    changing.setText(TEXT_BETA);
    auto transparent = changing.build(TRANSPARENT_KEY);
    QVERIFY(has(opaqueText, MARK_ALPHA) && !has(opaqueText, MARK_BETA));
    QVERIFY(has(textOf(domainShader(opaque, gpu::Shader::PIXEL)), MARK_ALPHA));   // the program made first is untouched
    const std::string transparentText = textOf(domainShader(transparent, gpu::Shader::PIXEL));
    QVERIFY(has(transparentText, MARK_BETA) && !has(transparentText, MARK_ALPHA));
    QCOMPARE(tableDigest(), _tableAtStart);
}

void ProceduralTemplateTests::uniformNamesDoNotLinger() {
    // a program's reflection starts from the template each time one is built: the names of an earlier userData's
    // uniforms are not carried into the next program (the fragment's were, while a Procedural kept its own copy)
    TestProcedural procedural;
    procedural.setMaterialTemplates();
    procedural.setText(TEXT_ALPHA, TEXT_ALPHA);
    procedural.setUniformNames({ "alphaOnly", "shared" });
    auto first = procedural.build(OPAQUE_KEY);
    for (auto type : { gpu::Shader::VERTEX, gpu::Shader::PIXEL }) {
        const auto& uniforms =
            domainShader(first, type)->getSource().getReflection(shader::DEFAULT_DIALECT, shader::Variant::Mono).uniforms;
        QVERIFY(uniforms.count("alphaOnly") == 1);
        QVERIFY(uniforms.count("shared") == 1);
    }

    procedural.setUniformNames({ "betaOnly", "shared" });
    auto second = procedural.build(OPAQUE_KEY);
    QVERIFY(second && second.get() != first.get());
    for (auto type : { gpu::Shader::VERTEX, gpu::Shader::PIXEL }) {
        const auto& uniforms =
            domainShader(second, type)->getSource().getReflection(shader::DEFAULT_DIALECT, shader::Variant::Mono).uniforms;
        QVERIFY(uniforms.count("betaOnly") == 1);
        QVERIFY(uniforms.count("shared") == 1);
        QVERIFY(uniforms.count("alphaOnly") == 0);
    }

    // and none of them reached the templates
    for (uint32_t id : { (uint32_t)shader::render_utils::vertex::simple_procedural,
                         (uint32_t)shader::render_utils::fragment::simple_procedural }) {
        const auto& uniforms =
            shader::Source::get(id).getReflection(shader::DEFAULT_DIALECT, shader::Variant::Mono).uniforms;
        QVERIFY(uniforms.count("alphaOnly") == 0 && uniforms.count("betaOnly") == 0 && uniforms.count("shared") == 0);
    }
    QCOMPARE(tableDigest(), _tableAtStart);
}

void ProceduralTemplateTests::tableUnchangedAtTheEnd() {
    QCOMPARE(tableDigest(), _tableAtStart);
    qInfo() << "table sha256 at the end" << tableDigest().left(16) << "= at the start" << _tableAtStart.left(16);
}
