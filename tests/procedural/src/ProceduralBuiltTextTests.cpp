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

#include <map>
#include <string>
#include <vector>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>

#include <DependencyManager.h>
#include <PathUtils.h>
#include <Trace.h>
#include <gpu/BackendChoice.h>
#include <gpu/Batch.h>
#include <gpu/Pipeline.h>
#include <gpu/Shader.h>
#include <gpu/Texture.h>
#include <material-networking/TextureCache.h>
#include <procedural/ShaderConstants.h>
#include <procedural/Procedural.h>
#include <procedural/OneFetchWait.h>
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

// A channel's picture fetch, stood in the same way: no cache, no request, ended by hand
struct TestChannel : public NetworkTexture {
    TestChannel() : NetworkTexture(QUrl("https://channel-fetch.invalid/picture.png")) {}
    // loaded, with a picture (or, with none given, loaded before any picture is there)
    void arrive(const gpu::TexturePointer& picture = gpu::TexturePointer()) {
        _textureSource = std::make_shared<gpu::TextureSource>(getURL());
        _textureSource->resetTexture(picture);
        _loaded = true;
    }
    void fail() { _failedToLoad = true; }
};

// what one prepare handed the batch: slot -> picture, for every 'set texture' command in it
std::map<uint32_t, gpu::TexturePointer> texturesSetIn(const gpu::Batch& batch) {
    std::map<uint32_t, gpu::TexturePointer> set;
    const auto& commands = batch.getCommands();
    const auto& offsets = batch.getCommandOffsets();
    const auto& params = batch.getParams();
    for (size_t i = 0; i < commands.size(); ++i) {
        if (commands[i] == gpu::Batch::COMMAND_setResourceTexture) {
            // Batch::setResourceTexture: the picture's place in the batch's list, then the slot
            const uint32_t slot = params[offsets[i] + 1]._uint;
            set[slot] = batch._textures.get((uint32_t)params[offsets[i]]._size);
        }
    }
    return set;
}

struct TestProcedural : public Procedural {
    // as setProceduralData leaves a material whose fragment text has a web address
    void setFetch(const NetworkShaderPointer& fetch, int version) {
        _data.version = (uint8_t)version;
        _data.fragmentShaderUrl = fetch->getURL();
        _networkFragmentShader = fetch;
        _fragmentShaderPath.clear();
        _fragmentShaderSource.clear();
        _fragmentShaderModified = 0;
        shaderChanged();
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
        shaderChanged();
    }

    void setUniformNames(const QStringList& names) {
        QJsonObject uniforms;
        for (const auto& name : names) {
            uniforms[name] = 1.0;
        }
        _data.uniforms = uniforms;
        shaderChanged();
    }

    void setLocalFile(const QString& path, int version) {
        _data.version = (uint8_t)version;
        _fragmentShaderPath = path;
        _fragmentShaderSource.clear();
        _fragmentShaderModified = 0;
        shaderChanged();
        _enabled = true;
    }

    void setChannel(size_t channel, const NetworkTexturePointer& fetch) { _channels[channel] = fetch; }

    std::map<uint32_t, gpu::TexturePointer> texturesSetBy(const ProceduralProgramKey& key) {
        gpu::Batch batch("ProceduralBuiltTextTests");
        prepare(batch, glm::vec3(0.0f), glm::vec3(1.0f), glm::quat(), 0, key);
        return texturesSetIn(batch);
    }

    void enable() { _enabled = true; }
    void setTheAppsOwn(bool own) { _fragmentIsTheApps = own; }

    // the pipeline a draw with this key sets
    gpu::PipelinePointer drawnWith(const ProceduralProgramKey& key) {
        gpu::Batch batch("ProceduralBuiltTextTests");
        prepare(batch, glm::vec3(0.0f), glm::vec3(1.0f), glm::quat(), 0, key);
        auto pipeline = _proceduralPipelines.find(key);
        return pipeline == _proceduralPipelines.end() ? gpu::PipelinePointer() : pipeline->second;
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
    // another text: the template as the app was built with it, and NOTHING of the material in the program (its
    // text is never compiled by such graphics, so it never reaches a shader there)
    {
        TestProcedural material;
        material.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
        auto fragment = material.fragmentOf(OPAQUE_KEY);
        QVERIFY(fragment);
        QCOMPARE(fragment->getSource().name, templateName);
        QVERIFY(fragment->getSource().replacements.empty());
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

// security's recognition row: a program that gets the app's built fragment is counted, one that takes the template
// is not
void ProceduralBuiltTextTests::aBuiltPickIsCounted() {
    const QByteArray body = repoFile(BODY_FILE);
    gpu::backendChoice().buildsTextShaders = false;
    {
        const uint32_t before = procedural::builtProgramsMade();
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        QVERIFY(material.fragmentOf(OPAQUE_KEY));
        QCOMPARE(procedural::builtProgramsMade(), before + 1);
        QVERIFY(material.fragmentOf(OPAQUE_KEY));   // the same program again: nothing made, nothing counted
        QCOMPARE(procedural::builtProgramsMade(), before + 1);
        QVERIFY(material.fragmentOf(FORWARD_KEY));   // another program of the same material
        QCOMPARE(procedural::builtProgramsMade(), before + 2);
    }
    {
        const uint32_t before = procedural::builtProgramsMade();
        TestProcedural material;   // another text: the template
        material.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
        QVERIFY(material.fragmentOf(OPAQUE_KEY));
        QCOMPARE(procedural::builtProgramsMade(), before);
    }
    gpu::backendChoice().buildsTextShaders = true;
    {
        const uint32_t before = procedural::builtProgramsMade();
        TestProcedural material;   // the Lightling's text on graphics that build text: the template
        material.setText(body, LIGHTLING_VERSION);
        QVERIFY(material.fragmentOf(OPAQUE_KEY));
        QCOMPARE(procedural::builtProgramsMade(), before);
    }
}

// What the built program is handed for its channels (the Lightling's text reads iChannel0 and iChannel1; a world can
// put the text in a material with any channel list): a picture only for a channel that is loaded, each in its own
// slot; nothing for a channel not set, still loading or failed; never a slot past the last channel's. The cut of a
// longer list to MAX_PROCEDURAL_TEXTURE_CHANNELS is in Procedural::setProceduralData (it needs the app's texture
// cache, so it is not run here): the material holds that many channel places and no more, which this row checks by
// filling every place.
void ProceduralBuiltTextTests::onlyLoadedChannelsAreBound() {
    const QByteArray body = repoFile(BODY_FILE);
    const uint32_t FIRST = (uint32_t)procedural::slot::texture::Channel0;
    const uint32_t CHANNELS = (uint32_t)MAX_PROCEDURAL_TEXTURE_CHANNELS;
    auto picture = []() {
        return gpu::Texture::createStrict(gpu::Element::COLOR_SRGBA_32, 1, 1);
    };
    gpu::backendChoice().buildsTextShaders = false;
    // no channel set
    {
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        QVERIFY(material.texturesSetBy(OPAQUE_KEY).empty());
        QCOMPARE(material.fragmentOf(OPAQUE_KEY)->getSource().name,
                 nameOfId(procedural::findBuiltText(body, LIGHTLING_VERSION)->fragment));
    }
    // channel 0 still loading, channel 1 failed: nothing handed over, on the first prepare and on a later one
    {
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        auto loading = QSharedPointer<TestChannel>::create();
        auto failed = QSharedPointer<TestChannel>::create();
        failed->fail();
        material.setChannel(0, loading);
        material.setChannel(1, failed);
        QVERIFY(material.texturesSetBy(OPAQUE_KEY).empty());
        QVERIFY(material.texturesSetBy(OPAQUE_KEY).empty());
        // the loading one arrives: its slot alone
        auto first = picture();
        loading->arrive(first);
        auto set = material.texturesSetBy(OPAQUE_KEY);
        QCOMPARE(set.size(), (size_t)1);
        QCOMPARE(set.count(FIRST), (size_t)1);
        QCOMPARE(set[FIRST].get(), first.get());
    }
    // channel 1 alone loaded: slot 1 alone, slot 0 untouched
    {
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        auto second = QSharedPointer<TestChannel>::create();
        auto secondPicture = picture();
        second->arrive(secondPicture);
        material.setChannel(1, second);
        auto set = material.texturesSetBy(OPAQUE_KEY);
        QCOMPARE(set.size(), (size_t)1);
        QCOMPARE(set.count(FIRST + 1), (size_t)1);
        QCOMPARE(set[FIRST + 1].get(), secondPicture.get());
    }
    // loaded before any picture is there: the slot is set to no picture (the backend's stand-in draws)
    {
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        auto empty = QSharedPointer<TestChannel>::create();
        empty->arrive();
        material.setChannel(0, empty);
        auto set = material.texturesSetBy(OPAQUE_KEY);
        QCOMPARE(set.size(), (size_t)1);
        QCOMPARE(set.count(FIRST), (size_t)1);
        QVERIFY(!set[FIRST]);
    }
    // every channel place filled (more than the text reads): one slot each, none past the last
    {
        TestProcedural material;
        material.setText(body, LIGHTLING_VERSION);
        std::vector<gpu::TexturePointer> pictures;
        for (uint32_t channel = 0; channel < CHANNELS; ++channel) {
            auto fetch = QSharedPointer<TestChannel>::create();
            pictures.push_back(picture());
            fetch->arrive(pictures.back());
            material.setChannel(channel, fetch);
        }
        for (const auto& key : { OPAQUE_KEY, FORWARD_KEY, TRANSPARENT_KEY, SKINNED_FORWARD_KEY }) {
            auto set = material.texturesSetBy(key);
            QCOMPARE(set.size(), (size_t)CHANNELS);
            for (uint32_t channel = 0; channel < CHANNELS; ++channel) {
                QCOMPARE(set.count(FIRST + channel), (size_t)1);
                QCOMPARE(set[FIRST + channel].get(), pictures[channel].get());
            }
            QVERIFY(set.rbegin()->first < FIRST + CHANNELS);
        }
    }
    gpu::backendChoice().buildsTextShaders = true;
}

// A material with a text of its own (a builder's shader, the Alt-camera's pointer) on graphics that can't build
// text: its pipeline is made ahead ONLY when the asker says own texts too, it is the very object the first draw
// then sets (so a pipeline built for it ahead is the one the draw finds), it is ONE object for every such material
// (the plain template, nothing of a material in it), and nothing is made ahead where text is built (OpenGL), for
// a material with no text, or by an asker that did not say so (a model's part, as before).
void ProceduralBuiltTextTests::anOwnTextIsMadeAheadWhenAsked() {
    gpu::backendChoice().buildsTextShaders = false;
    {
        TestProcedural material;
        material.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
        material.enable();
        QVERIFY(!material.pipelineAhead(FORWARD_KEY));          // not asked for own texts: none, as before
        // the app's "shaders show plain" count moves at a plain program's FIRST DRAW, never at its making ahead
        // (the Alt-camera's pointer is asked ahead at every start and may never be shown)
        const uint32_t countedAtStart = gpu::ownTextProgramsDrawnPlain().load();
        const gpu::PipelinePointer ahead = material.pipelineAhead(FORWARD_KEY, true);
        QVERIFY(ahead);
        QVERIFY(ahead->getProgram());
        QCOMPARE(material.pipelineAhead(FORWARD_KEY, true), ahead);     // asked again: the same object
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedAtStart);        // made ahead, not drawn: not counted
        QCOMPARE(material.drawnWith(FORWARD_KEY), ahead);               // the draw sets the one made ahead
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedAtStart + 1);    // its first draw: counted
        QCOMPARE(material.drawnWith(FORWARD_KEY), ahead);
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedAtStart + 1);    // drawn again: not again
        const gpu::PipelinePointer translucent = material.pipelineAhead(TRANSPARENT_KEY, true);
        QVERIFY(translucent);
        QVERIFY(translucent != ahead);
        // the text changes: still the plain template, so still the one shared pipeline
        material.setText(QByteArray::fromStdString(OTHER_TEXT) + "\n// changed\n", LIGHTLING_VERSION);
        QCOMPARE(material.pipelineAhead(FORWARD_KEY, true), ahead);

        // ANOTHER material with another text, a version of its own and a uniform of its own: the same program and
        // Pipeline object (one pipeline for the backend to build, however many such materials), whether it asks
        // ahead or just draws; nothing of either material is in the program; each program is counted for the
        // app's "shaders show plain" notice once it is drawn (the one only asked ahead is not, until its draw)
        const uint32_t countedBefore = gpu::ownTextProgramsDrawnPlain().load();
        TestProcedural other;
        other.setText("vec3 getProceduralColor() { return vec3(0.0, 1.0, 0.0); }\n", 2);
        other.setUniformNames({ "speed" });
        other.enable();
        QCOMPARE(other.drawnWith(FORWARD_KEY), ahead);
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedBefore + 1);
        QCOMPARE(other.pipelineAhead(TRANSPARENT_KEY, true), translucent);
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedBefore + 1);
        QCOMPARE(other.drawnWith(TRANSPARENT_KEY), translucent);
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedBefore + 2);
        // a pipeline made ahead and let go by a change of the text before any draw was never on screen: not counted
        other.setText("vec3 getProceduralColor() { return vec3(0.0, 0.0, 1.0); }\n", 2);
        QVERIFY(other.pipelineAhead(FORWARD_KEY, true));
        other.setText("vec3 getProceduralColor() { return vec3(0.0, 1.0, 1.0); }\n", 2);
        QVERIFY(other.pipelineAhead(TRANSPARENT_KEY, true));
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedBefore + 2);
        QCOMPARE(other.drawnWith(FORWARD_KEY), ahead);          // made at this draw (the changed text's): counted
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedBefore + 3);
        for (const auto& shader : ahead->getProgram()->getShaders()) {
            QVERIFY(shader);
            QVERIFY(shader->getSource().replacements.empty());
        }
        // a built text's program is not the plain one
        TestProcedural built;
        built.setText(repoFile(BODY_FILE), LIGHTLING_VERSION);
        built.enable();
        QVERIFY(built.pipelineAhead(FORWARD_KEY) != ahead);
    }
    {
        TestProcedural noText;
        noText.enable();
        QVERIFY(!noText.pipelineAhead(FORWARD_KEY, true));
    }
    // The plain pair outlives the last material that drew it (held for the launch): the next such material gets the
    // very same program and Pipeline, so nothing is compiled again in view. A built text's pair is NOT held: it
    // goes with its last material.
    {
        std::weak_ptr<gpu::Pipeline> plainSeen;
        std::weak_ptr<gpu::Shader> plainProgramSeen;
        std::weak_ptr<gpu::Pipeline> builtSeen;
        {
            TestProcedural first;
            first.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
            first.enable();
            const gpu::PipelinePointer plain = first.pipelineAhead(FORWARD_KEY, true);
            QVERIFY(plain);
            plainSeen = plain;
            plainProgramSeen = plain->getProgram();
            TestProcedural built;
            built.setText(repoFile(BODY_FILE), LIGHTLING_VERSION);
            built.enable();
            builtSeen = built.pipelineAhead(FORWARD_KEY);
            QVERIFY(!builtSeen.expired());
        }
        QVERIFY(!plainSeen.expired());
        QVERIFY(!plainProgramSeen.expired());
        QVERIFY(builtSeen.expired());
        TestProcedural later;
        later.setText("vec3 getProceduralColor() { return vec3(1.0, 1.0, 0.0); }\n", 2);
        later.enable();
        QCOMPARE(later.drawnWith(FORWARD_KEY), plainSeen.lock());
        QCOMPARE(later.drawnWith(FORWARD_KEY)->getProgram(), plainProgramSeen.lock());
    }
    // one of the app's built texts: the same answer with or without the word
    {
        TestProcedural built;
        built.setText(repoFile(BODY_FILE), LIGHTLING_VERSION);
        built.enable();
        const gpu::PipelinePointer plain = built.pipelineAhead(FORWARD_KEY);
        QVERIFY(plain);
        QCOMPARE(built.pipelineAhead(FORWARD_KEY, true), plain);
    }
    gpu::backendChoice().buildsTextShaders = true;
    {
        TestProcedural material;
        material.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
        material.enable();
        QVERIFY(!material.pipelineAhead(FORWARD_KEY, true));    // graphics that build text: at the draw, as before
    }
}

namespace {
// a fetch that never ends by itself, and says how many are connected to its end
class CountedFetch : public Resource {
public:
    int waiting() const { return receivers(SIGNAL(finished(bool))); }
    void end(bool success) { emit finished(success); }
};
}

// security's row for commit 5's MUST (11-24): a world that makes an entity wait for two fetches in turn, the first
// never ending, leaves ONE live connection, not one for every turn.
// The app's own shader files (the Alt-camera's pointer) never raise the "shaders show plain" count: the place of
// the file decides, by its canonical path; and such a material is drawn exactly as any other own text (the same
// shared plain pipeline), only not counted.
void ProceduralBuiltTextTests::theAppsOwnShaderFileIsNotCounted() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto write = [](const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return false;
        }
        file.write("vec3 getProceduralColor() { return vec3(1.0); }\n");
        return true;
    };
    QVERIFY(QDir(folder.path()).mkpath("scripts/system/assets/shaders"));
    QVERIFY(QDir(folder.path()).mkpath("elsewhere"));
    const QString inside = folder.path() + "/scripts/system/assets/shaders/emissive.fs";
    const QString outside = folder.path() + "/elsewhere/mine.fs";
    QVERIFY(write(inside));
    QVERIFY(write(outside));
    // before the scripts folder is this one: a file here is nobody's
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl::fromLocalFile(inside)));
    PathUtils::defaultScriptsLocation(folder.path() + "/scripts");
    QVERIFY(procedural::isTheAppsOwnShaderFile(QUrl::fromLocalFile(inside)));
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl::fromLocalFile(outside)));
    // a path that leaves the folder again, a link inside it to a file outside, a file that is not there, a
    // neighbour whose name only starts the same, a file on another host and any network address: not the app's
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl::fromLocalFile(folder.path() + "/scripts/../elsewhere/mine.fs")));
#ifndef Q_OS_WIN   // (a Windows link made by Qt is a shortcut file, not a link the file system follows)
    QVERIFY(QFile::link(outside, folder.path() + "/scripts/system/linked.fs"));
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl::fromLocalFile(folder.path() + "/scripts/system/linked.fs")));
#endif
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl::fromLocalFile(folder.path() + "/scripts/system/missing.fs")));
    QVERIFY(QDir(folder.path()).mkpath("scripts-of-a-world"));
    QVERIFY(write(folder.path() + "/scripts-of-a-world/theirs.fs"));
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl::fromLocalFile(folder.path() + "/scripts-of-a-world/theirs.fs")));
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl("file://otherhost" + inside)));
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl("https://example.invalid/scripts/system/assets/shaders/emissive.fs")));
    QVERIFY(!procedural::isTheAppsOwnShaderFile(QUrl()));
    QVERIFY(procedural::isTheAppsOwnShaderFile(QUrl("qrc:///shaders/own.fs")));

    gpu::backendChoice().buildsTextShaders = false;
    {
        const uint32_t countedBefore = gpu::ownTextProgramsDrawnPlain().load();
        TestProcedural world;
        world.setText(QByteArray::fromStdString(OTHER_TEXT), LIGHTLING_VERSION);
        world.enable();
        const gpu::PipelinePointer plain = world.drawnWith(FORWARD_KEY);
        QVERIFY(plain);
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedBefore + 1);
        TestProcedural pointer;
        pointer.setText("vec3 getProceduralColor() { return vec3(0.5); }\n", 2);
        pointer.setTheAppsOwn(true);
        pointer.enable();
        QCOMPARE(pointer.pipelineAhead(FORWARD_KEY, true), plain);      // the same shared pipeline, made ahead
        QCOMPARE(pointer.drawnWith(FORWARD_KEY), plain);                // shown: its first draw
        QCOMPARE(pointer.drawnWith(TRANSPARENT_KEY)->getProgram() != nullptr, true);    // made at a draw
        QCOMPARE(gpu::ownTextProgramsDrawnPlain().load(), countedBefore + 1);     // neither is counted
    }
    gpu::backendChoice().buildsTextShaders = true;
}

void ProceduralBuiltTextTests::oneLiveWaitWhateverIsAwaited() {
    const QSharedPointer<CountedFetch> a(new CountedFetch()), b(new CountedFetch());
    int calls = 0;
    const auto count = [&calls]() { ++calls; };
    {
        procedural::OneFetchWait wait;
        QVERIFY(!wait.waiting());
        QVERIFY(wait.await(a, count));
        QVERIFY(wait.waiting());
        QVERIFY(!wait.await(a, count));     // the very fetch awaited already: nothing new
        QCOMPARE(a->waiting(), 1);
        for (int turn = 0; turn < 50; ++turn) {
            QVERIFY(wait.await(b, count));
            QCOMPARE(a->waiting() + b->waiting(), 1);
            QVERIFY(wait.await(a, count));
            QCOMPARE(a->waiting() + b->waiting(), 1);
        }
        QCOMPARE(a->waiting(), 1);
        QCOMPARE(b->waiting(), 0);
        b->end(true);                       // a fetch no longer awaited calls nothing
        QCOMPARE(calls, 0);
        a->end(false);                      // the awaited one calls once, ended well or badly
        QCOMPARE(calls, 1);
        QVERIFY(!wait.await(QSharedPointer<Resource>(), count));   // a null fetch only drops
        QCOMPARE(a->waiting(), 0);
        QVERIFY(!wait.waiting());
        QVERIFY(wait.await(b, count));
        QCOMPARE(b->waiting(), 1);
    }
    QCOMPARE(b->waiting(), 0);              // the owner gone: its wait went with it
    a->end(true);
    b->end(true);
    QCOMPARE(calls, 1);
}

// avatars' row for the model's material lines (11-24): the owner of a wait is ONE materialMap line, not the model.
// Two lines of one model, each waiting for its own text (the Lightling's body and face), both get their one run;
// one wait shared by the two would drop the first line's for the second's.
void ProceduralBuiltTextTests::eachMaterialLineKeepsItsOwnWait() {
    const QSharedPointer<CountedFetch> bodyText(new CountedFetch()), faceText(new CountedFetch());
    int bodyRuns = 0, faceRuns = 0;
    {
        // as Model::applyMaterialMapping keeps them: one wait a line, the model holding them all
        std::vector<std::shared_ptr<procedural::OneFetchWait>> lines;
        lines.push_back(std::make_shared<procedural::OneFetchWait>());
        lines.push_back(std::make_shared<procedural::OneFetchWait>());
        QVERIFY(lines[0]->await(bodyText, [&bodyRuns]() { ++bodyRuns; }));
        QVERIFY(lines[1]->await(faceText, [&faceRuns]() { ++faceRuns; }));
        QCOMPARE(bodyText->waiting(), 1);
        QCOMPARE(faceText->waiting(), 1);
        // the material file loads again while both texts are still on their way: no line connects twice
        QVERIFY(!lines[0]->await(bodyText, [&bodyRuns]() { ++bodyRuns; }));
        QVERIFY(!lines[1]->await(faceText, [&faceRuns]() { ++faceRuns; }));
        QCOMPARE(bodyText->waiting() + faceText->waiting(), 2);
        faceText->end(true);                // the later line's text arrives first
        QCOMPARE(faceRuns, 1);
        QCOMPARE(bodyRuns, 0);
        bodyText->end(true);
        QCOMPARE(bodyRuns, 1);
        QCOMPARE(faceRuns, 1);
    }
    {
        // the fault this row guards against: ONE wait for the whole model loses the body's run
        procedural::OneFetchWait model;
        const QSharedPointer<CountedFetch> body(new CountedFetch()), face(new CountedFetch());
        int runs = 0;
        QVERIFY(model.await(body, [&runs]() { ++runs; }));
        QVERIFY(model.await(face, [&runs]() { ++runs; }));
        body->end(true);
        QCOMPARE(runs, 0);
    }
    {
        // the model leaves the scene (or maps its lines anew) with both texts still on their way: its waits go
        const QSharedPointer<CountedFetch> body(new CountedFetch()), face(new CountedFetch());
        int runs = 0;
        std::vector<std::shared_ptr<procedural::OneFetchWait>> lines;
        lines.push_back(std::make_shared<procedural::OneFetchWait>());
        lines.push_back(std::make_shared<procedural::OneFetchWait>());
        QVERIFY(lines[0]->await(body, [&runs]() { ++runs; }));
        QVERIFY(lines[1]->await(face, [&runs]() { ++runs; }));
        lines.clear();
        QCOMPARE(body->waiting() + face->waiting(), 0);
        body->end(true);
        face->end(true);
        QCOMPARE(runs, 0);
    }
}

// performance's and physics' row for commit 5's SHOULD (11-24): the count an asker compares moves when the text's
// address, the version or the uniforms' NAMES change, and stays when only uniform VALUES change (a script that
// writes values into userData every frame makes no new ask).
void ProceduralBuiltTextTests::changeCountMovesOnlyWithTheShadersIdentity() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = folder.filePath("plain.fs");
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("vec3 getProceduralColor() { return vec3(1.0); }\n");
    }
    Procedural material;
    ProceduralData data;
    data.version = 3;
    data.fragmentShaderUrl = QUrl::fromLocalFile(path);
    data.uniforms.insert("speed", 1.0);
    material.setProceduralData(data);
    const uint32_t first = material.shaderChangeCount();
    QVERIFY(first > 0);

    material.setProceduralData(data);                   // the same data again
    QCOMPARE(material.shaderChangeCount(), first);
    for (int frame = 0; frame < 100; ++frame) {         // a value written every frame
        data.uniforms.insert("speed", 2.0 + frame);
        material.setProceduralData(data);
    }
    QCOMPARE(material.shaderChangeCount(), first);

    data.uniforms.insert("tint", 0.5);                  // a new uniform name
    material.setProceduralData(data);
    const uint32_t named = material.shaderChangeCount();
    QVERIFY(named != first);
    data.version = 2;                                   // another version
    material.setProceduralData(data);
    const uint32_t versioned = material.shaderChangeCount();
    QVERIFY(versioned != named);
    data.fragmentShaderUrl = QUrl::fromLocalFile(folder.filePath("other.fs"));   // another address
    material.setProceduralData(data);
    QVERIFY(material.shaderChangeCount() != versioned);
}
