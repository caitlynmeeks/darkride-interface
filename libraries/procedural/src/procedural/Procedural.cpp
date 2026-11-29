//
//  Created by Bradley Austin Davis on 2015/09/05
//  Copyright 2013-2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "Procedural.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QDateTime>
#include <QtCore/QCryptographicHash>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#include <gpu/Batch.h>
#include <gpu/BackendChoice.h>
#include <SharedUtil.h>
#include <NumericalConstants.h>
#include <GLMHelpers.h>
#include <NetworkingConstants.h>
#include <PathUtils.h>
#include <shaders/Shaders.h>
#include <graphics/ShaderConstants.h>

#include "ShaderConstants.h"
#include "Logging.h"

Q_LOGGING_CATEGORY(proceduralLog, "hifi.gpu.procedural")

// User-data parsing constants
static const QString PROCEDURAL_USER_DATA_KEY = "ProceduralEntity";
static const QString VERTEX_URL_KEY = "vertexShaderURL";
static const QString FRAGMENT_URL_KEY = "fragmentShaderURL";
static const QString URL_KEY = "shaderUrl";
static const QString VERSION_KEY = "version";
static const QString UNIFORMS_KEY = "uniforms";
static const QString CHANNELS_KEY = "channels";
static const QString CULL_FACE_MODE_KEY = "cullFaceMode";
static const QString CULL_FACE_MODE_UNDERLYING = "underlying";

// Shader replace strings
static const std::string PROCEDURAL_BLOCK = "//PROCEDURAL_BLOCK";
static const std::string PROCEDURAL_VERSION = "//PROCEDURAL_VERSION";

bool operator==(const ProceduralData& a, const ProceduralData& b) {
    return ((a.version == b.version) && (a.fragmentShaderUrl == b.fragmentShaderUrl) &&
            (a.vertexShaderUrl == b.vertexShaderUrl) && (a.uniforms == b.uniforms) && (a.channels == b.channels) &&
            (a.cullFaceMode == b.cullFaceMode) && (a.cullFaceModeUnderlying == b.cullFaceModeUnderlying));
}

QJsonValue ProceduralData::getProceduralData(const QString& proceduralJson) {
    if (proceduralJson.isEmpty()) {
        return QJsonValue();
    }

    QJsonParseError parseError;
    auto doc = QJsonDocument::fromJson(proceduralJson.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return QJsonValue();
    }

    auto object = doc.object();
    auto userDataIt = object.find(PROCEDURAL_USER_DATA_KEY);
    if (userDataIt != object.end()) {
        return userDataIt.value();
    }

    return object;
}

ProceduralData ProceduralData::parse(const QString& proceduralData) {
    ProceduralData result;
    result.parse(getProceduralData(proceduralData).toObject());
    return result;
}

void ProceduralData::parse(const QJsonObject& proceduralData) {
    if (proceduralData.isEmpty()) {
        return;
    }

    {
        auto versionJson = proceduralData[VERSION_KEY];
        if (versionJson.isDouble()) {
            version = (uint8_t)(floor(versionJson.toDouble()));
            // invalid version
            if (!(version == 1 || version == 2 || version == 3 || version == 4)) {
                return;
            }
        } else {
            // All unversioned shaders default to V1
            version = 1;
        }
    }

    {  // Fragment shader URL (either fragmentShaderURL or shaderUrl)
        auto rawShaderUrl = proceduralData[FRAGMENT_URL_KEY].toString();
        fragmentShaderUrl = DependencyManager::get<ResourceManager>()->normalizeURL(rawShaderUrl);

        if (fragmentShaderUrl.isEmpty()) {
            rawShaderUrl = proceduralData[URL_KEY].toString();
            fragmentShaderUrl = DependencyManager::get<ResourceManager>()->normalizeURL(rawShaderUrl);
        }
    }

    {  // Vertex shader URL
        auto rawShaderUrl = proceduralData[VERTEX_URL_KEY].toString();
        vertexShaderUrl = DependencyManager::get<ResourceManager>()->normalizeURL(rawShaderUrl);
    }

    uniforms = proceduralData[UNIFORMS_KEY].toObject();
    channels = proceduralData[CHANNELS_KEY].toArray();

    {
        QString mode = proceduralData[CULL_FACE_MODE_KEY].toString();
        cullFaceModeUnderlying = mode == CULL_FACE_MODE_UNDERLYING;
        graphics::MaterialKey::CullFaceMode named;
        if (!cullFaceModeUnderlying && graphics::MaterialKey::getCullFaceModeFromName(mode.toStdString(), named)) {
            cullFaceMode = named;
        }
    }
}

std::function<void(gpu::StatePointer)> Procedural::opaqueStencil = [](gpu::StatePointer state) {};
std::function<void(gpu::StatePointer)> Procedural::transparentStencil = [](gpu::StatePointer state) {};

Procedural::Procedural() {
    _opaqueState->setCullMode(gpu::State::CULL_NONE);
    _opaqueState->setDepthTest(true, true, gpu::GREATER_EQUAL);
    _opaqueState->setBlendFunction(false, gpu::State::SRC_ALPHA, gpu::State::BLEND_OP_ADD, gpu::State::INV_SRC_ALPHA,
                                   gpu::State::FACTOR_ALPHA, gpu::State::BLEND_OP_ADD, gpu::State::ONE);
    opaqueStencil(_opaqueState);

    _transparentState->setCullMode(gpu::State::CULL_NONE);
    _transparentState->setDepthTest(true, true, gpu::GREATER_EQUAL);
    _transparentState->setBlendFunction(true, gpu::State::SRC_ALPHA, gpu::State::BLEND_OP_ADD, gpu::State::INV_SRC_ALPHA,
                                        gpu::State::FACTOR_ALPHA, gpu::State::BLEND_OP_ADD, gpu::State::ONE);
    transparentStencil(_transparentState);

    _standardInputsBuffer = std::make_shared<gpu::Buffer>(sizeof(StandardInputs), nullptr);
}

void Procedural::setProceduralData(const ProceduralData& proceduralData) {
    std::lock_guard<std::mutex> lock(_mutex);
    if (proceduralData == _data) {
        return;
    }

    _enabled = false;

    if (proceduralData.version != _data.version) {
        _data.version = proceduralData.version;
        shaderChanged();
    }

    // a pipeline per cull face mode (prepare's drawKey): another just picks another
    _data.cullFaceMode = proceduralData.cullFaceMode;
    _data.cullFaceModeUnderlying = proceduralData.cullFaceModeUnderlying;

    if (proceduralData.uniforms != _data.uniforms) {
        // If the uniform keys changed, we need to recreate the whole shader to handle the reflection
        if (proceduralData.uniforms.keys() != _data.uniforms.keys()) {
            shaderChanged();
        }
        _data.uniforms = proceduralData.uniforms;
        _uniformsDirty = true;
    }

    if (proceduralData.channels != _data.channels) {
        _data.channels = proceduralData.channels;
        // Must happen on the main thread
        auto textureCache = DependencyManager::get<TextureCache>();
        size_t channelCount = std::min(MAX_PROCEDURAL_TEXTURE_CHANNELS, (size_t)proceduralData.channels.size());
        size_t channel;
        for (channel = 0; channel < MAX_PROCEDURAL_TEXTURE_CHANNELS; ++channel) {
            if (channel < channelCount) {
                QString url = proceduralData.channels.at((int)channel).toString();
                _channels[channel] = textureCache->getTexture(QUrl(url));
            } else {
                // Release those textures no longer in use
                _channels[channel] = textureCache->getTexture(QUrl());
            }
        }
    }

    if (proceduralData.fragmentShaderUrl != _data.fragmentShaderUrl) {
        _data.fragmentShaderUrl = proceduralData.fragmentShaderUrl;

        shaderChanged();
        _networkFragmentShader.reset();
        _fragmentShaderPath.clear();
        _fragmentIsTheApps = procedural::isTheAppsOwnShaderFile(_data.fragmentShaderUrl);
        _fragmentShaderSource.clear();
        // the time of the last read was the old file's: another file is read whatever its own time is (it need not
        // be newer than the one before it)
        _fragmentShaderModified = 0;

        if (!_data.fragmentShaderUrl.isValid()) {
            qCWarning(proceduralLog) << "Invalid fragment shader URL: " << _data.fragmentShaderUrl;
            return;
        }

        if (_data.fragmentShaderUrl.isLocalFile()) {
            if (!QFileInfo(_data.fragmentShaderUrl.toLocalFile()).exists()) {
                qCWarning(proceduralLog) << "Invalid fragment shader URL, missing local file: " << _data.fragmentShaderUrl;
                return;
            }
            _fragmentShaderPath = _data.fragmentShaderUrl.toLocalFile();
        } else if (_data.fragmentShaderUrl.scheme() == URL_SCHEME_QRC) {
            _fragmentShaderPath = ":" + _data.fragmentShaderUrl.path();
        } else {
            _networkFragmentShader = ShaderCache::instance().getShader(_data.fragmentShaderUrl);
        }
    }

    if (proceduralData.vertexShaderUrl != _data.vertexShaderUrl) {
        _data.vertexShaderUrl = proceduralData.vertexShaderUrl;

        shaderChanged();
        _networkVertexShader.reset();
        _vertexShaderPath.clear();
        _vertexShaderSource.clear();
        _vertexShaderModified = 0;  // as the fragment shader's above

        if (!_data.vertexShaderUrl.isValid()) {
            qCWarning(proceduralLog) << "Invalid vertex shader URL: " << _data.vertexShaderUrl;
            return;
        }

        if (_data.vertexShaderUrl.isLocalFile()) {
            if (!QFileInfo(_data.vertexShaderUrl.toLocalFile()).exists()) {
                qCWarning(proceduralLog) << "Invalid vertex shader URL, missing local file: " << _data.vertexShaderUrl;
                return;
            }
            _vertexShaderPath = _data.vertexShaderUrl.toLocalFile();
        } else if (_data.vertexShaderUrl.scheme() == URL_SCHEME_QRC) {
            _vertexShaderPath = ":" + _data.vertexShaderUrl.path();
        } else {
            _networkVertexShader = ShaderCache::instance().getShader(_data.vertexShaderUrl);
        }
    }

    _enabled = true;
}

bool Procedural::isReady() const {
#if defined(USE_GLES)
    return false;
#endif

    std::lock_guard<std::mutex> lock(_mutex);

    if (!_enabled) {
        return false;
    }

    if (!_hasStartedFade) {
        _fadeStartTime = usecTimestampNow();
    }

    // We need to have at least one shader, and whichever ones we have need to be loaded
    bool hasFragmentShader = !_fragmentShaderPath.isEmpty() || _networkFragmentShader;
    bool fragmentShaderLoaded =
        !_fragmentShaderPath.isEmpty() || (_networkFragmentShader && _networkFragmentShader->isLoaded());
    bool hasVertexShader = !_vertexShaderPath.isEmpty() || _networkVertexShader;
    bool vertexShaderLoaded = !_vertexShaderPath.isEmpty() || (_networkVertexShader && _networkVertexShader->isLoaded());
    if ((!hasFragmentShader && !hasVertexShader) || (hasFragmentShader && !fragmentShaderLoaded) ||
        (hasVertexShader && !vertexShaderLoaded)) {
        return false;
    }

    // Do we have textures, and if so, are they loaded?
    for (size_t i = 0; i < MAX_PROCEDURAL_TEXTURE_CHANNELS; ++i) {
        if (_channels[i] && !_channels[i]->isLoaded()) {
            return false;
        }
    }

    if (!_hasStartedFade) {
        _hasStartedFade = true;
        _isFading = true;
    }

    return true;
}

ProceduralProgramKey Procedural::getDrawKey(const ProceduralProgramKey& key) const {
    ProceduralProgramKey drawKey = key;
    drawKey.setCullFaceMode(_data.cullFaceModeUnderlying ? key.getCullFaceMode() : _data.cullFaceMode);
    return drawKey;
}

bool Procedural::compilationFailed(const ProceduralProgramKey& key) const {
    auto pipeline = _proceduralPipelines.find(getDrawKey(key));
    return pipeline != _proceduralPipelines.end() && pipeline->second && pipeline->second->getProgram() &&
           pipeline->second->getProgram()->compilationHasFailed();
}

// The fragment text from its file (when the file is newer than the text in hand) or from its finished fetch
void Procedural::readFragmentText() {
    if (!_fragmentShaderPath.isEmpty()) {
        auto lastModified = (uint64_t)QFileInfo(_fragmentShaderPath).lastModified().toMSecsSinceEpoch();
        if (lastModified > _fragmentShaderModified) {
            QFile file(_fragmentShaderPath);
            file.open(QIODevice::ReadOnly);
            _fragmentShaderSource = QTextStream(&file).readAll();
            shaderChanged();
            _fragmentShaderModified = lastModified;
        }
    } else if (_fragmentShaderSource.isEmpty() && _networkFragmentShader && _networkFragmentShader->isLoaded()) {
        _fragmentShaderSource = _networkFragmentShader->_source;
        shaderChanged();
    }
}

namespace {
// programs made from shader materials since the app started, and how many of them got the app's own built fragment
std::atomic<uint32_t> programsMadeCount { 0 };
std::atomic<uint32_t> builtProgramsMadeCount { 0 };

// Whether two states draw the same way: every value, field by field (never the objects' addresses).
bool sameStateValues(const gpu::State::Data& a, const gpu::State::Data& b) {
    return a.depthBias == b.depthBias && a.depthBiasSlopeScale == b.depthBiasSlopeScale && a.depthTest == b.depthTest
        && a.stencilActivation == b.stencilActivation && a.stencilTestFront == b.stencilTestFront
        && a.stencilTestBack == b.stencilTestBack && a.sampleMask == b.sampleMask && a.blendFunction == b.blendFunction
        && a.fillMode == b.fillMode && a.cullMode == b.cullMode && a.colorWriteMask == b.colorWriteMask
        && a.flags == b.flags;
}

// ONE program object for each (vertex template, built fragment) pair, and ONE Pipeline object for each such program
// and each set of state values, for as long as any material holds them. A built text's program takes nothing from
// its material (no text, no uniform names of its own; the version is the built entry's), and nothing is written onto
// a program after its making but what follows from its two sources (the compile's result and log, the backend's own
// object), so every material that draws the text can share it. Why it matters, twice:
//   the Vulkan backend keeps a drawing pipeline by its program's number, so a program object per material was a
//   pipeline built per material (each Lightling's three parts, again for every Lightling in view);
//   the pipeline build-ahead list (gpu/BuildAhead.h) tells two asks apart by their Pipeline OBJECT, so a Pipeline per
//   material would add pairs to it for every material: with one object, fifty of the same avatar ask the same few
//   pairs, and the list answers Equal.
// The shared Pipeline holds a State of its OWN, copied from the asking material's values: no material can change it
// afterwards, whatever is later written to that material's states, and a material whose values differ (a sky's)
// gets a Pipeline of its own here, by value. Weak pointers: the table keeps nothing alive, and holds at most one entry for each pair the build made (a
// few), each with a pipeline for each set of state values in use (one or two). Its own lock, taken with the
// material's lock held and never the other way round; held for the look-up and, when something is new, its making
// (objects only: nothing is compiled and no device object is made).
// The shared pipeline for this pair and these state values if a material has made it and it is still alive, else
// null (nothing is made here). Same lock and table as sharedBuiltPipeline, through sharedTable().
struct SharedKept {
    std::weak_ptr<gpu::Shader> program;
    std::vector<std::weak_ptr<gpu::Pipeline>> pipelines;
    // The PLAIN pairs only (the template that stands in for a material's own text where text can't be built): the
    // program and its first few pipelines are held for the rest of the launch, so the pair outlives the last
    // material that drew it. Without this, a world with one such material at a time (a builder editing a shader
    // live, or the Alt-camera's pointer with no other shader material about) let the pair go and had it compiled
    // again in view at the next one. At most nine programs (three vertex templates by three fragment templates)
    // and KEPT_PIPELINES_A_PAIR pipelines each; a built text's pair is never held here.
    gpu::ShaderPointer keptProgram;
    std::vector<gpu::PipelinePointer> keptPipelines;
};
const size_t KEPT_PIPELINES_A_PAIR = 4;   // state values in use for one pair: one or two (a sky's differ)
struct SharedTable {
    std::mutex mutex;
    std::map<std::pair<uint32_t, uint32_t>, SharedKept> table;
};
// Never destroyed: the table holds graphics objects for the launch (the plain pairs), and a graphics object let go
// among the process's last destructors would reach into a backend that may be gone by then. The backend releases its
// own device objects when it shuts down; the process's end takes the rest.
SharedTable& sharedTable() {
    static SharedTable& shared = *new SharedTable;
    return shared;
}

gpu::PipelinePointer sharedPipelineIfMade(uint32_t vertexSourceId, uint32_t fragmentId, const gpu::StatePointer& state) {
    SharedTable& shared = sharedTable();
    std::lock_guard<std::mutex> lock(shared.mutex);
    const auto found = shared.table.find(std::make_pair(vertexSourceId, fragmentId));
    if (found == shared.table.end() || found->second.program.expired()) {
        return nullptr;
    }
    for (const auto& known : found->second.pipelines) {
        const gpu::PipelinePointer alive = known.lock();
        if (alive && alive->getState() && sameStateValues(alive->getState()->getValues(), state->getValues())) {
            return alive;
        }
    }
    return nullptr;
}

gpu::PipelinePointer sharedBuiltPipeline(uint32_t vertexSourceId, uint32_t builtFragmentId,
                                         const gpu::Shader::Source& vertexSource, const gpu::Shader::Source& fragmentSource,
                                         const gpu::StatePointer& state, bool keptForTheLaunch) {
    SharedTable& shared = sharedTable();
    auto& table = shared.table;
    std::lock_guard<std::mutex> lock(shared.mutex);
    SharedKept& kept = table[std::make_pair(vertexSourceId, builtFragmentId)];
    gpu::ShaderPointer program = kept.program.lock();
    if (!program) {
        program = gpu::Shader::createProgram(gpu::Shader::createVertex(vertexSource), gpu::Shader::createPixel(fragmentSource));
        kept.program = program;
        kept.pipelines.clear();   // a pipeline holds its program: with the program gone, so are they all
        kept.keptPipelines.clear();
        if (keptForTheLaunch) {
            kept.keptProgram = program;
        }
        // entries whose program has gone are dropped whenever one is made, so the table never outgrows the programs
        // alive plus the one made now (a std::map: erasing others leaves `kept` valid)
        for (auto entry = table.begin(); entry != table.end();) {
            entry = entry->second.program.expired() ? table.erase(entry) : std::next(entry);
        }
    }
    gpu::PipelinePointer pipeline;
    for (auto known = kept.pipelines.begin(); known != kept.pipelines.end();) {
        const gpu::PipelinePointer alive = known->lock();
        if (!alive) {
            known = kept.pipelines.erase(known);
            continue;
        }
        if (!pipeline && alive->getState() && sameStateValues(alive->getState()->getValues(), state->getValues())) {
            pipeline = alive;
        }
        ++known;
    }
    if (!pipeline) {
        pipeline = gpu::Pipeline::create(program, std::make_shared<gpu::State>(state->getValues()));
        kept.pipelines.push_back(pipeline);
        if (keptForTheLaunch && kept.keptPipelines.size() < KEPT_PIPELINES_A_PAIR) {
            kept.keptPipelines.push_back(pipeline);
        }
    }
    return pipeline;
}
}

// Whether a shader material's text is one of the app's OWN files: read from inside the app's installed scripts or
// resources (the Alt-camera's pointer: scripts/system/assets/shaders/emissive.fs), never fetched. Only the place
// decides, after links and ".." are resolved (the canonical path), so a file anywhere else on the disk (a builder's
// shader edited live) and every network address is not the app's. A WORLD that names one of the app's own files as
// its shader is treated the same, and that is right: the text is the app's. Used for ONE thing: such a material drawn with
// the plain template does not raise the app's "shaders in this world show plain" notice, which is about a world's
// shaders, not the app's own tools. It changes nothing about what is drawn or made.
bool procedural::isTheAppsOwnShaderFile(const QUrl& url) {
    if (url.scheme() == URL_SCHEME_QRC) {
        return true;
    }
    if (!url.isLocalFile() || !url.host().isEmpty()) {
        return false;
    }
    const QString path = QFileInfo(url.toLocalFile()).canonicalFilePath();
    if (path.isEmpty()) {
        return false;
    }
    // The scripts folder the app was installed with (or the one named at its start by the person running it), as a
    // canonical path; empty when missing. Not on Android, where that folder is a cache the app writes to. Never the
    // app's data, cache or download folders: a world can get bytes of its own into those.
#if !defined(Q_OS_ANDROID)
    const QString scripts = PathUtils::defaultScriptsLocation().toLocalFile();
    if (!scripts.isEmpty() && path.startsWith(scripts + "/", PathUtils::getFSCaseSensitivity())) {
        return true;
    }
#endif
    return PathUtils::isAppResourceUrl(url);
}

uint32_t procedural::builtProgramsMade() {
    return builtProgramsMadeCount.load();
}

const shader::BuiltText* procedural::findBuiltText(const QByteArray& text, int version) {
    const shader::BuiltText* sameSize = nullptr;
    for (const auto& built : shader::builtTexts()) {
        if (built.version == version && built.bytes == (uint32_t)text.size()) {
            sameSize = &built;
            break;
        }
    }
    if (!sameSize || text.isEmpty()) {
        return nullptr;
    }
    const QByteArray digest = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex();
    for (const auto& built : shader::builtTexts()) {
        if (built.version == version && built.bytes == (uint32_t)text.size() && digest == built.sha256) {
            return &built;
        }
    }
    return nullptr;
}

// The app's own build of this material's fragment text, when there is one: the text in hand, as UTF-8, has the size
// and the SHA-256 of a text the app's shaders were built with (the text is held decoded, so a file that differs only
// in what the decode drops, such as a leading byte-order mark, can match too: a match only ever picks the app's own
// shader), for the same material version, and nothing else of the material goes into the program's text (no vertex
// text, no uniforms of its own). A text longer than the largest built one is never encoded or hashed: a world can
// send a very large text. Looked up once a text (again whenever the text, the version
// or the uniforms' names change: wherever _shaderDirty empties the programs): one size compare for any other text, one
// SHA-256 of a few KB for a text of a built size.
const shader::BuiltText* Procedural::builtText() {
    if (!_builtTextLookedUp) {
        _builtTextLookedUp = true;
        _builtText = nullptr;
        // (a QString's length never exceeds its UTF-8 size)
        static const qsizetype LARGEST_BUILT_TEXT = []() {
            uint32_t largest = 0;
            for (const auto& built : shader::builtTexts()) {
                largest = std::max(largest, built.bytes);
            }
            return (qsizetype)largest;
        }();
        if (!_fragmentShaderSource.isEmpty() && _fragmentShaderSource.size() <= LARGEST_BUILT_TEXT
                && _data.vertexShaderUrl.isEmpty() && _data.uniforms.isEmpty()) {
            _builtText = procedural::findBuiltText(_fragmentShaderSource.toUtf8(), _data.version);
        }
    }
    return _builtText;
}

Procedural::BuiltTextState Procedural::builtTextState() {
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_enabled) {
        return BuiltTextState::NOT_BUILT;
    }
    if (_fragmentShaderPath.isEmpty()) {
        if (!_networkFragmentShader || _networkFragmentShader->isFailed()) {
            return BuiltTextState::NOT_BUILT;
        }
        if (!_networkFragmentShader->isLoaded()) {
            return BuiltTextState::PENDING;
        }
    }
    readFragmentText();
    if (_shaderDirty) {
        _builtTextLookedUp = false;   // the text, the version or the uniforms' names changed since the last draw
    }
    return builtText() ? BuiltTextState::BUILT : BuiltTextState::NOT_BUILT;
}

QSharedPointer<Resource> Procedural::fragmentTextResource() const {
    std::lock_guard<std::mutex> lock(_mutex);
    return _networkFragmentShader;
}

// The programs are this material's for the text, version and uniform names it had when they were made: once any of
// those changes (shaderChanged) they are let go here, by whichever comes first, a draw (prepare) or an ask ahead
// (pipelineAhead). One drop a change: a program made ahead after the change is the one the next draw finds.
void Procedural::dropPipelinesIfStale() {
    if (_pipelinesStale) {
        _proceduralPipelines.clear();
        _madeAheadNotDrawn.clear();
        _plainMadeAheadNotDrawn.clear();
        _builtTextLookedUp = false;
        _pipelinesStale = false;
    }
}

// The pipeline a draw with this key will set, made now if it isn't yet, for the pipeline build-ahead list
// (gpu/BuildAhead.h): only on graphics that can't build a material's text (Vulkan), and only from the text in hand:
// no file is read and no fetch is waited for here (the caller asked builtTextState() where the material was loaded).
// For a material that draws one of the app's own built texts; and, with ownTextToo, for a material with any other
// text: such graphics draw it with the plain template's shared program and pipeline (makePipeline), which the
// first draw of the first such material would otherwise make (450 ms in view on the Mac, 11-24).
// Null for anything else, and then the pipeline is made at the first draw, as before. Objects only: no shader is
// compiled and no device object is made here.
gpu::PipelinePointer Procedural::pipelineAhead(const ProceduralProgramKey& key, bool ownTextToo) {
    if (gpu::backendChoice().buildsTextShaders) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_enabled || _fragmentShaderSource.isEmpty()) {
        return nullptr;
    }
    dropPipelinesIfStale();
    if (!ownTextToo && !builtText()) {
        return nullptr;
    }
    const ProceduralProgramKey drawKey = getDrawKey(key);
    const auto found = _proceduralPipelines.find(drawKey);
    if (found != _proceduralPipelines.end()) {
        return found->second;
    }
    return makePipeline(drawKey, true);
}

// With _mutex held: the clock the material's time inputs count from starts (again) now.
void Procedural::startClock() {
    _lastCompile = usecTimestampNow();
    if (_firstCompile == 0) {
        _firstCompile = _lastCompile;
    }
    _frameCount = 0;
}

// With _mutex held: makes this key's program and pipeline and keeps the pipeline (prepare's first draw with the key,
// or pipelineAhead before it).
gpu::PipelinePointer Procedural::makePipeline(const ProceduralProgramKey& key, bool ahead) {
    // The templates stay in the app's table of shader sources and are only read here (const): this program's
    // vertex and fragment sources are copies of their own, made before any replacement, so a builder's text never
    // reaches the table, another material or another key of this one
    const uint32_t vertexSourceId = key.isSkinnedDQ() ? _vertexSourceSkinnedDQId
        : (key.isSkinned() ? _vertexSourceSkinnedId : _vertexSourceId);
    const gpu::Shader::Source* fragmentTemplate = nullptr;
    uint32_t fragmentTemplateId = _opaqueFragmentSourceId;
    if (key.isTransparent()) {
        const gpu::Shader::Source& transparentTemplate = gpu::Shader::getFragmentShaderSource(_transparentFragmentSourceId);
        if (transparentTemplate.valid()) {
            fragmentTemplate = &transparentTemplate;
            fragmentTemplateId = _transparentFragmentSourceId;
        }
    }
    if (!fragmentTemplate && key.isForward()) {
        const gpu::Shader::Source& forwardTemplate = gpu::Shader::getFragmentShaderSource(_opaqueForwardFragmentSourceId);
        if (forwardTemplate.valid()) {
            fragmentTemplate = &forwardTemplate;
            fragmentTemplateId = _opaqueForwardFragmentSourceId;
        }
    }
    if (!fragmentTemplate) {
        fragmentTemplate = &gpu::Shader::getFragmentShaderSource(_opaqueFragmentSourceId);
    }
    // Graphics that can't build a material's text (Vulkan) draw the app's own build of it when the text is one
    // the app was built with: the same template with the same text and version put in, compiled with the app's
    // other shaders, so the program takes nothing from text at run time. Any other text there, and every text on
    // graphics that build text (OpenGL), goes the template's way below, as before.
    const gpu::Shader::Source* builtFragment = nullptr;
    const shader::BuiltText* builtPicked = nullptr;
    uint32_t builtFragmentId = shader::INVALID_SHADER;
    if (!gpu::backendChoice().buildsTextShaders) {
        if (const shader::BuiltText* built = builtText()) {
            const uint32_t builtId = key.isTransparent() ? built->fragmentTranslucent
                : (key.isForward() ? built->fragmentForward : built->fragment);
            const gpu::Shader::Source& builtSource = gpu::Shader::getFragmentShaderSource(builtId);
            if (builtSource.valid()) {
                builtFragment = &builtSource;
                builtPicked = built;
                builtFragmentId = builtId;
            }
        }
    }
    // Any OTHER text on such graphics (a builder's shader, the Alt-camera's pointer) is never compiled there: it is
    // drawn with the plain template as the app was built with it. So nothing of the material goes into its program:
    // every such material draws ONE shared program and Pipeline per template pair and state values (the built
    // texts' table, sharedBuiltPipeline; a template's number is never a built text's), with no text and no version
    // line put in and no uniform of the material's named. One program for all of them means one pipeline built by
    // the backend however many materials there are, none made at a material's first sight once any has been, and
    // no copy of the template's source held per material.
    const bool plainForOwnText = !gpu::backendChoice().buildsTextShaders && !builtPicked;

    // key is the draw key (getDrawKey): the faces it draws are in it
    gpu::StatePointer state = key.isTransparent() ? _transparentState : _opaqueState;
    if (key.getCullFaceMode() != graphics::MaterialKey::CULL_NONE) {
        state = std::make_shared<gpu::State>(state->getValues());
        state->setCullMode((gpu::State::CullMode)key.getCullFaceMode());
    }
    gpu::PipelinePointer madePipeline;
    if (plainForOwnText) {
        // made already by another material: taken as it is, before any source is copied
        madePipeline = sharedPipelineIfMade(vertexSourceId, fragmentTemplateId, state);
    }
    if (!madePipeline) {
        gpu::Shader::Source vertexSource;
        vertexSource = gpu::Shader::getVertexShaderSource(vertexSourceId);
        gpu::Shader::Source fragmentSource;
        fragmentSource = builtFragment ? *builtFragment : *fragmentTemplate;

        // Build the fragment and vertex shaders
        auto versionDefine = "#define PROCEDURAL_V" + std::to_string(_data.version);
        fragmentSource.replacements.clear();
        if (!builtFragment && !plainForOwnText) {
            fragmentSource.replacements[PROCEDURAL_VERSION] = versionDefine;
            if (!_fragmentShaderSource.isEmpty()) {
                fragmentSource.replacements[PROCEDURAL_BLOCK] = _fragmentShaderSource.toStdString();
            }
        }
        vertexSource.replacements.clear();
        if (!plainForOwnText) {
            vertexSource.replacements[PROCEDURAL_VERSION] = versionDefine;
            if (!_vertexShaderSource.isEmpty()) {
                vertexSource.replacements[PROCEDURAL_BLOCK] = _vertexShaderSource.toStdString();
            }
        }

        // First grab all the possible dialect/variant/reflections
        std::vector<shader::Reflection*> allFragmentReflections;
        for (auto dialectIt = fragmentSource.dialectSources.begin(); dialectIt != fragmentSource.dialectSources.end();
             ++dialectIt) {
            for (auto variantIt = (*dialectIt).second.variantSources.begin();
                 variantIt != (*dialectIt).second.variantSources.end(); ++variantIt) {
                allFragmentReflections.push_back(&(*variantIt).second.reflection);
            }
        }
        std::vector<shader::Reflection*> allVertexReflections;
        for (auto dialectIt = vertexSource.dialectSources.begin(); dialectIt != vertexSource.dialectSources.end();
             ++dialectIt) {
            for (auto variantIt = (*dialectIt).second.variantSources.begin();
                 variantIt != (*dialectIt).second.variantSources.end(); ++variantIt) {
                allVertexReflections.push_back(&(*variantIt).second.reflection);
            }
        }

        // The channels and the inputs: GL 4.1 (macOS) has no binding qualifiers, and binds a program's textures and
        // uniform buffers by name from its reflection, which the template's own did not list (its default block uses
        // neither, so they were optimized out of it): until 2026-10-21 every procedural on macOS read all four
        // channels from texture unit 0, whatever was bound there, and its inputs from uniform buffer 0
        for (auto reflections : { &allFragmentReflections, &allVertexReflections }) {
            for (auto reflection : *reflections) {
                for (int i = 0; i < (int)MAX_PROCEDURAL_TEXTURE_CHANNELS; ++i) {
                    reflection->textures["iChannel" + std::to_string(i)] = procedural::slot::texture::Channel0 + i;
                }
                reflection->uniformBuffers["standardInputsBuffer"] = procedural::slot::buffer::Inputs;
                // the material beneath (simple_procedural.slf's getUnderlying* functions)
                reflection->uniformBuffers["underlyingMaterialBuffer"] = graphics::slot::buffer::Material;
                reflection->textures["underlyingAlbedoMap"] = graphics::slot::texture::MaterialAlbedo;
                reflection->textures["underlyingNormalMap"] = graphics::slot::texture::MaterialNormal;
                reflection->textures["underlyingRoughnessMap"] = procedural::slot::texture::UnderlyingRoughness;
                reflection->textures["underlyingMetallicMap"] = procedural::slot::texture::UnderlyingMetallic;
                reflection->textures["underlyingOcclusionMap"] = procedural::slot::texture::UnderlyingOcclusion;
            }
        }

        // Then fill in every reflections the custom bindings of any userdata specified uniforms
        int customSlot = procedural::slot::uniform::Custom;
        for (const auto& key : (plainForOwnText ? QStringList() : _data.uniforms.keys())) {
            std::string uniformName = key.toLocal8Bit().data();
            for (auto reflection : allFragmentReflections) {
                reflection->uniforms[uniformName] = customSlot;
            }
            for (auto reflection : allVertexReflections) {
                reflection->uniforms[uniformName] = customSlot;
            }
            ++customSlot;
        }

        // Leave this here for debugging
        //qCDebug(proceduralLog) << "FragmentShader:\n" << fragmentSource.getSource(shader::Dialect::glsl450, shader::Variant::Mono).c_str();
        //qCDebug(proceduralLog) << "VertexShader:\n" << vertexSource.getSource(shader::Dialect::glsl450, shader::Variant::Mono).c_str();

        // A built text's program and Pipeline are ONE object each for every material that draws it with these state
        // values (sharedBuiltPipeline): nothing of this material is in them. The same for the plain template that
        // stands in for any other text where text can't be built. Where text is built (OpenGL) the program is this
        // material's own, as before.
        if (builtPicked) {
            madePipeline = sharedBuiltPipeline(vertexSourceId, builtFragmentId, vertexSource, fragmentSource, state, false);
        } else if (plainForOwnText) {
            madePipeline = sharedBuiltPipeline(vertexSourceId, fragmentTemplateId, vertexSource, fragmentSource, state, true);
        } else {
            gpu::ShaderPointer vertexShader = gpu::Shader::createVertex(vertexSource);
            gpu::ShaderPointer fragmentShader = gpu::Shader::createPixel(fragmentSource);
            madePipeline = gpu::Pipeline::create(gpu::Shader::createProgram(vertexShader, fragmentShader), state);
        }
    }
    if (plainForOwnText) {
        // What the app's "shaders show plain" notice and the view's end line count (gpu::vk::textShaderCounts):
        // once for each program of a material that is DRAWN plain, at that first draw, never where it is only made
        // ahead: a pipeline asked ahead for something not on screen (the Alt-camera's pointer, asked at every
        // start) shows nobody a plain shader, and must not raise the notice.
        // Nor for the app's own shader files (the pointer itself, shown by Alt-click): the notice is about a
        // world's shaders.
        if (ahead) {
            _plainMadeAheadNotDrawn.push_back(key);
        } else if (!_fragmentIsTheApps) {
            gpu::ownTextProgramsDrawnPlain().fetch_add(1, std::memory_order_relaxed);
        }
    }
    _proceduralPipelines[key] = madePipeline;

    // The material's clock (what its time inputs count from) starts at the key's FIRST DRAW, made ahead or not: a
    // pipeline made ahead only notes its key, and prepare starts the clock when it first draws with it.
    if (ahead) {
        _madeAheadNotDrawn.push_back(key);
    } else {
        startClock();
    }

    // Which fragment this program got: said for the first few programs, counted for all (once a program made,
    // never per frame or draw). The app's own build is named by the built table's name; of a material's own text
    // only its length is said, never the text or its address (both are a world's). The clock is the one the
    // material's time inputs count from (iGlobalTime is 0 at this moment), so a picture's place in a moving
    // effect can be worked out from the log. Debug: the app hides hifi.* info lines unless Verbose Logging is on.
    {
        static const uint32_t SAID_PROGRAMS = 40;
        const uint32_t made = ++programsMadeCount;
        const uint32_t builtMade = builtPicked ? ++builtProgramsMadeCount : builtProgramsMadeCount.load();
        if (made <= SAID_PROGRAMS) {
            const QString kind = QString(key.isTransparent() ? "translucent" : (key.isForward() ? "forward" : "opaque"))
                + (key.isSkinned() ? ", skinned" : "");
            if (builtPicked) {
                qCDebug(proceduralLog).noquote() << "Shader material program made: the app's built shader"
                    << builtPicked->name << "picked, nothing built from text; program kind:" << kind
                    << (ahead ? "(made ahead of its first draw, for the pipeline asked ahead: its clock starts at that draw)"
                              : "(made at its first draw)")
                    << "- Clock" << (ahead ? usecTimestampNow() : _lastCompile) / USECS_PER_MSEC << "ms. Programs so far:" << made
                    << "of them with a built shader:" << builtMade;
            } else {
                qCDebug(proceduralLog).noquote() << "Shader material program made: from the material's own text of"
                    << _fragmentShaderSource.size() << "characters; program kind:" << kind
                    << (plainForOwnText ? "(the text is not built by these graphics: the app's plain template stands in,"
                                          " one program shared by all such materials)" : "")
                    << (ahead ? "(made ahead of its first draw, for the pipeline asked ahead: its clock starts at that draw)" : "")
                    << "- Clock" << (ahead ? usecTimestampNow() : _lastCompile) / USECS_PER_MSEC << "ms. Programs so far:" << made
                    << "of them with a built shader:" << builtMade;
            }
            if (made == SAID_PROGRAMS) {
                qCDebug(proceduralLog) << "Further shader material programs are counted, not said in the log.";
            }
        }
    }
    return madePipeline;
}

void Procedural::prepare(gpu::Batch& batch,
                         const glm::vec3& position,
                         const glm::vec3& size,
                         const glm::quat& orientation,
                         const uint64_t& created,
                         const ProceduralProgramKey key,
                         const gpu::BufferPointer& inputsBuffer) {
    std::lock_guard<std::mutex> lock(_mutex);
    _currentInputsBuffer = inputsBuffer ? inputsBuffer : _standardInputsBuffer;
    _entityDimensions = size;
    _entityPosition = position;
    _entityOrientation = glm::mat3_cast(orientation);
    _entityCreated = created;
    readFragmentText();

    if (!_vertexShaderPath.isEmpty()) {
        auto lastModified = (uint64_t)QFileInfo(_vertexShaderPath).lastModified().toMSecsSinceEpoch();
        if (lastModified > _vertexShaderModified) {
            QFile file(_vertexShaderPath);
            file.open(QIODevice::ReadOnly);
            _vertexShaderSource = QTextStream(&file).readAll();
            shaderChanged();
            _vertexShaderModified = lastModified;
        }
    } else if (_vertexShaderSource.isEmpty() && _networkVertexShader && _networkVertexShader->isLoaded()) {
        _vertexShaderSource = _networkVertexShader->_source;
        shaderChanged();
    }

    dropPipelinesIfStale();

    const ProceduralProgramKey drawKey = getDrawKey(key);
    auto pipeline = _proceduralPipelines.find(drawKey);
    bool recompiledShader = false;
    if (pipeline == _proceduralPipelines.end()) {
        makePipeline(drawKey, false);
        recompiledShader = true;
    } else if (!_madeAheadNotDrawn.empty()) {
        // the first draw with a pipeline made ahead: from here on exactly as if it had been made at this draw (the
        // clock starts, the uniforms are set up); the list is empty for every material but in that one frame
        const auto ahead = std::find(_madeAheadNotDrawn.begin(), _madeAheadNotDrawn.end(), drawKey);
        if (ahead != _madeAheadNotDrawn.end()) {
            _madeAheadNotDrawn.erase(ahead);
            const auto plain = std::find(_plainMadeAheadNotDrawn.begin(), _plainMadeAheadNotDrawn.end(), drawKey);
            if (plain != _plainMadeAheadNotDrawn.end()) {
                // the plain template standing in for this material's own text is on screen from this draw on
                _plainMadeAheadNotDrawn.erase(plain);
                if (!_fragmentIsTheApps) {
                    gpu::ownTextProgramsDrawnPlain().fetch_add(1, std::memory_order_relaxed);
                }
            }
            startClock();
            recompiledShader = true;
            static std::atomic<uint32_t> said { 0 };
            if (said.fetch_add(1) < 40) {
                qCDebug(proceduralLog).noquote() << "Shader material program made ahead: first draw, its clock starts - Clock"
                    << _lastCompile / USECS_PER_MSEC << "ms";
            }
        }
    }

    batch.setPipeline(recompiledShader ? _proceduralPipelines[drawKey] : pipeline->second);

    // by the draw key: an underlying cull mode it does not use leaves its uniforms as they are from part to part
    bool recreateUniforms = _shaderDirty || _uniformsDirty || recompiledShader || _prevKey != drawKey;
    if (recreateUniforms) {
        setupUniforms();
    }

    _prevKey = drawKey;
    _shaderDirty = _uniformsDirty = false;

    for (auto lambda : _uniforms) {
        lambda(batch);
    }

    static gpu::Sampler sampler;
    static std::once_flag once;
    std::call_once(once, [&] { sampler = gpu::Sampler(gpu::Sampler::FILTER_MIN_MAG_MIP_LINEAR); });

    for (size_t i = 0; i < MAX_PROCEDURAL_TEXTURE_CHANNELS; ++i) {
        if (_channels[i] && _channels[i]->isLoaded()) {
            auto gpuTexture = _channels[i]->getGPUTexture();
            if (gpuTexture) {
                gpuTexture->setSampler(sampler);
                // only a texture without mips of its own has them generated: one from the network comes with the
                // whole chain, and on macOS (GL41ResourceTexture) asking for generated mips regenerated them as the
                // GL texture was made, before its levels had streamed in, so its small mips stayed black (Tivoli
                // Town's ground, its textures tiled 111 times, drew near black until 2026-10-21)
                if (gpuTexture->getNumMips() <= 1) {
                    gpuTexture->setAutoGenerateMips(true);
                }
            }
            batch.setResourceTexture((gpu::uint32)(procedural::slot::texture::Channel0 + i), gpuTexture);
        }
    }
}

void Procedural::setupUniforms() {
    _uniforms.clear();
    // Set any userdata specified uniforms
    int slot = procedural::slot::uniform::Custom;
    for (const auto& key : _data.uniforms.keys()) {
        std::string uniformName = key.toLocal8Bit().data();
        QJsonValue value = _data.uniforms[key];
        if (value.isDouble()) {
            float v = value.toDouble();
            _uniforms.push_back([slot, v](gpu::Batch& batch) { batch._glUniform1f(slot, v); });
        } else if (value.isBool()) {
            int v = value.toBool() ? 1 : 0;
            _uniforms.push_back([slot, v](gpu::Batch& batch) { batch._glUniform1i(slot, v); });
        } else if (value.isArray()) {
            auto valueArray = value.toArray();
            switch (valueArray.size()) {
                case 0:
                    break;

                case 1: {
                    float v = valueArray[0].toDouble();
                    _uniforms.push_back([slot, v](gpu::Batch& batch) { batch._glUniform1f(slot, v); });
                    break;
                }

                case 2: {
                    glm::vec2 v{ valueArray[0].toDouble(), valueArray[1].toDouble() };
                    _uniforms.push_back([slot, v](gpu::Batch& batch) { batch._glUniform2f(slot, v.x, v.y); });
                    break;
                }

                case 3: {
                    glm::vec3 v{
                        valueArray[0].toDouble(),
                        valueArray[1].toDouble(),
                        valueArray[2].toDouble(),
                    };
                    _uniforms.push_back([slot, v](gpu::Batch& batch) { batch._glUniform3f(slot, v.x, v.y, v.z); });
                    break;
                }

                default:
                case 4: {
                    glm::vec4 v{
                        valueArray[0].toDouble(),
                        valueArray[1].toDouble(),
                        valueArray[2].toDouble(),
                        valueArray[3].toDouble(),
                    };
                    _uniforms.push_back([slot, v](gpu::Batch& batch) { batch._glUniform4f(slot, v.x, v.y, v.z, v.w); });
                    break;
                }
            }
        }
        slot++;
    }

    _uniforms.push_back([this](gpu::Batch& batch) {
        _standardInputs.position = vec4(_entityPosition, 1.0f);
        // Minimize floating point error by doing an integer division to milliseconds, before the floating point division to seconds
        auto now = usecTimestampNow();
        _standardInputs.timeSinceLastCompile = (float)((now - _lastCompile) / USECS_PER_MSEC) / MSECS_PER_SECOND;
        _standardInputs.timeSinceFirstCompile = (float)((now - _firstCompile) / USECS_PER_MSEC) / MSECS_PER_SECOND;
        _standardInputs.timeSinceEntityCreation = (float)((now - _entityCreated) / USECS_PER_MSEC) / MSECS_PER_SECOND;

        // Date (iDate), from the same clock as the times above: the calendar part is worked out once a second, shared
        // by every procedural. QDateTime::currentDateTimeUtc() ran for every procedural draw of every pass (240 times a
        // frame with 20 Lightlings' shadow cascades: performance's crowd run, 2026-10-28)
        {
            static std::mutex dateMutex;
            static uint64_t dateSecond = 0;
            static glm::vec3 dateYearMonthDay;
            const uint64_t second = now / USECS_PER_SECOND;
            std::lock_guard<std::mutex> dateLock(dateMutex);
            if (second != dateSecond) {
                QDate date = QDateTime::fromMSecsSinceEpoch((qint64)(second * MSECS_PER_SECOND), Qt::UTC).date();
                // Shadertoy's month is 0 based; its day is not
                dateYearMonthDay = glm::vec3(date.year(), date.month() - 1, date.day());
                dateSecond = second;
            }
            _standardInputs.date.x = dateYearMonthDay.x;
            _standardInputs.date.y = dateYearMonthDay.y;
            _standardInputs.date.z = dateYearMonthDay.z;
            // seconds into the UTC day, with the fraction
            const uint64_t MSECS_PER_DAY = 24 * 3600 * (uint64_t)MSECS_PER_SECOND;
            _standardInputs.date.w = (float)((now / USECS_PER_MSEC) % MSECS_PER_DAY) / MSECS_PER_SECOND;
        }

        _standardInputs.scale = vec4(_entityDimensions, 1.0f);
        _standardInputs.frameCount = ++_frameCount;
        _standardInputs.orientation = mat4(_entityOrientation);

        for (size_t i = 0; i < MAX_PROCEDURAL_TEXTURE_CHANNELS; ++i) {
            if (_channels[i]) {
                _standardInputs.resolution[i] = vec4(_channels[i]->getWidth(), _channels[i]->getHeight(), 1.0f, 1.0f);
            } else {
                _standardInputs.resolution[i] = vec4(1.0f);
            }
        }

        _currentInputsBuffer->setSubData(0, _standardInputs);
        batch.setUniformBuffer(procedural::slot::buffer::Inputs, _currentInputsBuffer, 0, sizeof(StandardInputs));
    });
}

gpu::BufferPointer Procedural::makeInputsBuffer() {
    return std::make_shared<gpu::Buffer>(sizeof(StandardInputs), nullptr);
}

glm::vec4 Procedural::getColor(const glm::vec4& entityColor) const {
    if (_data.version == 1) {
        return glm::vec4(1);
    }
    return entityColor;
}

bool Procedural::hasVertexShader() const {
    std::lock_guard<std::mutex> lock(_mutex);
    return !_data.vertexShaderUrl.isEmpty();
}

void graphics::ProceduralMaterial::initializeProcedural() {
    // ids only: the sources themselves are read where a program is built (Procedural::prepare)
    _procedural._vertexSourceId = shader::render_utils::vertex::simple_procedural;
    _procedural._vertexSourceSkinnedId = shader::render_utils::vertex::simple_procedural_deformed;
    _procedural._vertexSourceSkinnedDQId = shader::render_utils::vertex::simple_procedural_deformeddq;

    // the opaque one writes the deferred path's buffers; in the forward path, which has only the colour, the forward one
    // lights the fragment itself (before 2026-10-21 the forward path drew the deferred one: its albedo unlit, its emissive
    // lost, so an emissive-only procedural such as Tivoli Town's ocean drew black)
    _procedural._opaqueFragmentSourceId = shader::render_utils::fragment::simple_procedural;
    _procedural._opaqueForwardFragmentSourceId = shader::render_utils::fragment::simple_procedural_forward;
    _procedural._transparentFragmentSourceId = shader::render_utils::fragment::simple_procedural_translucent;
}