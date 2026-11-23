//
//  ProceduralBuiltTextTests.cpp
//  tests/procedural/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ProceduralBuiltTextTests.h"

#include <string>

#include <QtCore/QFile>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>

#include <DependencyManager.h>
#include <Trace.h>
#include <gpu/BackendChoice.h>
#include <gpu/Batch.h>
#include <gpu/Pipeline.h>
#include <gpu/Shader.h>
#include <procedural/Procedural.h>
#include <shaders/Shaders.h>

QTEST_MAIN(ProceduralBuiltTextTests)

namespace {

const char* const BODY_FILE = "interface/resources/meshes/lightling/lightling.fs";
const char* const HAIR_FILE = "interface/resources/meshes/lightling/lightling-hair.fs";
const int LIGHTLING_VERSION = 3;   // the four material JSONs beside the texts
const std::string OTHER_TEXT = "// some-other-text-41f0\nvec3 getProceduralColor() { return vec3(1.0, 0.0, 0.0); }\n";

QString sourcePath(const char* fromSourceFolder) {
    return QString(DARKRIDE_SOURCE_DIR) + "/" + fromSourceFolder;
}

QByteArray repoFile(const char* fromSourceFolder) {
    QFile file(sourcePath(fromSourceFolder));
    return file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
}

// A shader text's fetch, stood in: made with an address nothing asks for (no cache, no request is started), then
// ended by hand the two ways a real one ends
struct TestTextFetch : public NetworkShader {
    TestTextFetch() : NetworkShader(QUrl("https://text-fetch.invalid/shader.fs")) {}
    void arrive(const QByteArray& text) {
        _source = QString::fromUtf8(text);
        _loaded = true;
    }
    void fail() { _failedToLoad = true; }
};

struct TestProcedural : public Procedural {
    // as setProceduralData leaves a material whose fragment text has a web address
    void setFetch(const NetworkShaderPointer& fetch, int version) {
        _data.version = (uint8_t)version;
        _data.fragmentShaderUrl = fetch->getURL();
        _networkFragmentShader = fetch;
        _fragmentShaderPath.clear();
        _fragmentShaderSource.clear();
        _fragmentShaderModified = 0;
        _shaderDirty = true;
        _enabled = true;
    }

    int textLength() const { return (int)_fragmentShaderSource.size(); }

    TestProcedural() {
        _vertexSourceId = shader::render_utils::vertex::simple_procedural;
        _vertexSourceSkinnedId = shader::render_utils::vertex::simple_procedural_deformed;
        _vertexSourceSkinnedDQId = shader::render_utils::vertex::simple_procedural_deformeddq;
        _opaqueFragmentSourceId = shader::render_utils::fragment::simple_procedural;
        _opaqueForwardFragmentSourceId = shader::render_utils::fragment::simple_procedural_forward;
        _transparentFragmentSourceId = shader::render_utils::fragment::simple_procedural_translucent;
    }

    void setText(const QByteArray& fragment, int version) {
        _data.version = (uint8_t)version;
        _fragmentShaderSource = QString::fromUtf8(fragment);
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

    void setLocalFile(const QString& path, int version) {
        _data.version = (uint8_t)version;
        _fragmentShaderPath = path;
        _fragmentShaderSource.clear();
        _fragmentShaderModified = 0;
        _shaderDirty = true;
        _enabled = true;
    }

    gpu::ShaderPointer fragmentOf(const ProceduralProgramKey& key) {
        gpu::Batch batch("ProceduralBuiltTextTests");
        prepare(batch, glm::vec3(0.0f), glm::vec3(1.0f), glm::quat(), 0, key);
        auto pipeline = _proceduralPipelines.find(key);
        if (pipeline == _proceduralPipelines.end() || !pipeline->second->getProgram()) {
            return gpu::ShaderPointer();
        }
        for (const auto& shader : pipeline->second->getProgram()->getShaders()) {
            if (shader && shader->getType() == gpu::Shader::PIXEL) {
                return shader;
            }
        }
        return gpu::ShaderPointer();
    }
};

const ProceduralProgramKey OPAQUE_KEY(false, false, false, false);
const ProceduralProgramKey FORWARD_KEY(false, false, false, true);
const ProceduralProgramKey TRANSPARENT_KEY(true, false, false, false);
const ProceduralProgramKey SKINNED_KEY(false, true, false, false);
const ProceduralProgramKey SKINNED_FORWARD_KEY(false, true, false, true);

std::string nameOfId(uint32_t id) {
    return shader::Source::get(id).name;
}

}  // namespace

void ProceduralBuiltTextTests::initTestCase() {
    DependencyManager::set<tracing::Tracer>();  // making a program profiles itself
    QVERIFY2(!repoFile(BODY_FILE).isEmpty(), "the repo's lightling.fs was not read");
    QVERIFY2(!repoFile(HAIR_FILE).isEmpty(), "the repo's lightling-hair.fs was not read");
    QVERIFY(gpu::backendChoice().buildsTextShaders);   // the process's default
}

void ProceduralBuiltTextTests::cleanupTestCase() {
    gpu::backendChoice().buildsTextShaders = true;
}

void ProceduralBuiltTextTests::theTwoTextsAreFound() {
    const shader::BuiltText* body = procedural::findBuiltText(repoFile(BODY_FILE), LIGHTLING_VERSION);
    const shader::BuiltText* hair = procedural::findBuiltText(repoFile(HAIR_FILE), LIGHTLING_VERSION);
    QVERIFY(body);
    QVERIFY(hair);
    QVERIFY(body != hair);
    QCOMPARE(QByteArray(body->name), QByteArray("lightling"));
    QCOMPARE(QByteArray(hair->name), QByteArray("lightling_hair"));
}

void ProceduralBuiltTextTests::otherTextsAreNotFound() {
    const QByteArray body = repoFile(BODY_FILE);
    for (int version : { 1, 2, 4, 0, 5 }) {
        QVERIFY2(!procedural::findBuiltText(body, version), std::to_string(version).c_str());
    }
    QByteArray oneByteOff = body;   // the same size
    oneByteOff[oneByteOff.size() / 2] = (char)(oneByteOff[oneByteOff.size() / 2] ^ 0x01);
    QVERIFY(!procedural::findBuiltText(oneByteOff, LIGHTLING_VERSION));
    QVERIFY(!procedural::findBuiltText(body + "\n", LIGHTLING_VERSION));
    QVERIFY(!procedural::findBuiltText(body.left(body.size() - 1), LIGHTLING_VERSION));
    QByteArray otherNewlines = body;
    otherNewlines.replace("\n", "\r\n");
    QVERIFY(!procedural::findBuiltText(otherNewlines, LIGHTLING_VERSION));
    QVERIFY(!procedural::findBuiltText(QByteArray(), LIGHTLING_VERSION));
    QVERIFY(!procedural::findBuiltText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION));
}

void ProceduralBuiltTextTests::builtProgramWhereTextCantBeBuilt() {
    gpu::backendChoice().buildsTextShaders = false;
    for (const char* file : { BODY_FILE, HAIR_FILE }) {
        const QByteArray text = repoFile(file);
        const shader::BuiltText* built = procedural::findBuiltText(text, LIGHTLING_VERSION);
        QVERIFY(built);
        TestProcedural material;
        material.setText(text, LIGHTLING_VERSION);
        struct Row {
            ProceduralProgramKey key;
            uint32_t fragment;
        };
        const Row rows[] = {
            { OPAQUE_KEY, built->fragment },
            { FORWARD_KEY, built->fragmentForward },
            { TRANSPARENT_KEY, built->fragmentTranslucent },
            { SKINNED_KEY, built->fragment },
            { SKINNED_FORWARD_KEY, built->fragmentForward },
        };
        for (const auto& row : rows) {
            auto fragment = material.fragmentOf(row.key);
            QVERIFY(fragment);
            QCOMPARE(fragment->getSource().name, nameOfId(row.fragment));
            QVERIFY(fragment->getSource().replacements.empty());
            QVERIFY(fragment->getSource().valid());
        }
    }
    gpu::backendChoice().buildsTextShaders = true;
}

void ProceduralBuiltTextTests::templateProgramOtherwise() {
    const QByteArray body = repoFile(BODY_FILE);
    const std::string templateName = nameOfId(shader::render_utils::fragment::simple_procedural);
    const std::string BLOCK = "//PROCEDURAL_BLOCK";

    // graphics that build text: the template with the text put in, the Lightling's too
    {
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        auto fragment = material.fragmentOf(OPAQUE_KEY);
        QVERIFY(fragment);
        QCOMPARE(fragment->getSource().name, templateName);
        QCOMPARE(fragment->getSource().replacements.count(BLOCK), (size_t)1);
    }

    gpu::backendChoice().buildsTextShaders = false;
    // another text
    {
        TestProcedural material;
        material.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
        auto fragment = material.fragmentOf(OPAQUE_KEY);
        QVERIFY(fragment);
        QCOMPARE(fragment->getSource().name, templateName);
        QCOMPARE(fragment->getSource().replacements.count(BLOCK), (size_t)1);
    }
    // the Lightling's text for another material version
    {
        TestProcedural material;
        material.setText(body, 2);
        auto fragment = material.fragmentOf(OPAQUE_KEY);
        QVERIFY(fragment);
        QCOMPARE(fragment->getSource().name, templateName);
    }
    // the Lightling's text in a material with uniforms of its own
    {
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        material.setUniformNames({ "speed" });
        auto fragment = material.fragmentOf(OPAQUE_KEY);
        QVERIFY(fragment);
        QCOMPARE(fragment->getSource().name, templateName);
    }
    // one material, its text changed: built, then the template, then built again
    {
        const shader::BuiltText* built = procedural::findBuiltText(body, LIGHTLING_VERSION);
        QVERIFY(built);
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        QCOMPARE(material.fragmentOf(OPAQUE_KEY)->getSource().name, nameOfId(built->fragment));
        material.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
        QCOMPARE(material.fragmentOf(OPAQUE_KEY)->getSource().name, templateName);
        material.setText(body, LIGHTLING_VERSION);
        QCOMPARE(material.fragmentOf(OPAQUE_KEY)->getSource().name, nameOfId(built->fragment));
    }
    gpu::backendChoice().buildsTextShaders = true;
}

void ProceduralBuiltTextTests::stateOfALocalText() {
    {
        TestProcedural material;
        material.setLocalFile(sourcePath(BODY_FILE), LIGHTLING_VERSION);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::BUILT);
        QVERIFY(!material.fragmentTextResource());
        material.setUniformNames({ "speed" });
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    }
    {
        TestProcedural material;
        material.setLocalFile(sourcePath(BODY_FILE), 2);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    }
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString path = folder.filePath("other.fs");
        QFile file(path);
        QVERIFY(file.open(QFile::WriteOnly));
        file.write(QByteArray::fromStdString(OTHER_TEXT));
        file.close();
        TestProcedural material;
        material.setLocalFile(path, LIGHTLING_VERSION);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    }
    {
        TestProcedural material;   // not enabled, no text at all
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    }
}

void ProceduralBuiltTextTests::stateOfAFetchedText() {
    const QByteArray body = repoFile(BODY_FILE);
    {
        auto fetch = QSharedPointer<TestTextFetch>::create();
        TestProcedural material;
        material.setFetch(fetch, LIGHTLING_VERSION);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::PENDING);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::PENDING);   // asked twice: still no answer
        QCOMPARE(material.fragmentTextResource().data(), (Resource*)fetch.data());
        fetch->arrive(body);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::BUILT);
    }
    {
        auto fetch = QSharedPointer<TestTextFetch>::create();
        TestProcedural material;
        material.setFetch(fetch, LIGHTLING_VERSION);
        fetch->arrive(QByteArray::fromStdString(OTHER_TEXT));
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    }
    {
        auto fetch = QSharedPointer<TestTextFetch>::create();
        TestProcedural material;
        material.setFetch(fetch, LIGHTLING_VERSION);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::PENDING);
        fetch->fail();
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    }
    {
        auto fetch = QSharedPointer<TestTextFetch>::create();   // the right text for another material version
        TestProcedural material;
        material.setFetch(fetch, 2);
        fetch->arrive(body);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    }
}

// The answer is for the address the material holds now: a fetch for an address it no longer has changes nothing when
// it ends, whichever text it brings.
void ProceduralBuiltTextTests::addressChangedWhileFetching() {
    const QByteArray body = repoFile(BODY_FILE);
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString otherPath = folder.filePath("other.fs");
    {
        QFile file(otherPath);
        QVERIFY(file.open(QFile::WriteOnly));
        file.write(QByteArray::fromStdString(OTHER_TEXT));
    }
    // the Lightling's text on its way, the address changed to another text: the old fetch's end can't make it built
    {
        auto oldFetch = QSharedPointer<TestTextFetch>::create();
        TestProcedural material;
        material.setFetch(oldFetch, LIGHTLING_VERSION);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::PENDING);
        ProceduralData changed;
        changed.version = LIGHTLING_VERSION;
        changed.fragmentShaderUrl = QUrl::fromLocalFile(otherPath);
        material.setProceduralData(changed);
        QVERIFY(!material.fragmentTextResource());
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
        oldFetch->arrive(body);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
        gpu::backendChoice().buildsTextShaders = false;
        auto fragment = material.fragmentOf(OPAQUE_KEY);
        gpu::backendChoice().buildsTextShaders = true;
        QVERIFY(fragment);
        QCOMPARE(fragment->getSource().name, nameOfId(shader::render_utils::fragment::simple_procedural));
    }
    // another text on its way, the address changed to the Lightling's: built, and the old fetch's end can't undo it
    {
        auto oldFetch = QSharedPointer<TestTextFetch>::create();
        TestProcedural material;
        material.setFetch(oldFetch, LIGHTLING_VERSION);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::PENDING);
        ProceduralData changed;
        changed.version = LIGHTLING_VERSION;
        changed.fragmentShaderUrl = QUrl::fromLocalFile(sourcePath(BODY_FILE));
        material.setProceduralData(changed);
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::BUILT);
        oldFetch->arrive(QByteArray::fromStdString(OTHER_TEXT));
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::BUILT);
        oldFetch->fail();
        QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::BUILT);
    }
}

void ProceduralBuiltTextTests::aLongTextIsNotEncoded() {
    // a megabyte of text: not built, and (by the code's size test, not seen here) never encoded or hashed
    auto fetch = QSharedPointer<TestTextFetch>::create();
    TestProcedural material;
    material.setFetch(fetch, LIGHTLING_VERSION);
    fetch->arrive(QByteArray(1024 * 1024, 'x'));
    QCOMPARE(material.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
    QCOMPARE(material.textLength(), 1024 * 1024);
    // one character longer than the Lightling's own text
    auto longer = QSharedPointer<TestTextFetch>::create();
    TestProcedural other;
    other.setFetch(longer, LIGHTLING_VERSION);
    longer->arrive(repoFile(BODY_FILE) + "x");
    QCOMPARE(other.builtTextState(), Procedural::BuiltTextState::NOT_BUILT);
}
