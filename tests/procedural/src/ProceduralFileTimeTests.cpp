//
//  ProceduralFileTimeTests.cpp
//  tests/procedural/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ProceduralFileTimeTests.h"

#include <string>

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QUrl>

#include <DependencyManager.h>
#include <Trace.h>
#include <gpu/Batch.h>
#include <gpu/Pipeline.h>
#include <gpu/Shader.h>
#include <procedural/Procedural.h>
#include <shaders/Shaders.h>

QTEST_MAIN(ProceduralFileTimeTests)

namespace {

const std::string MARK_FIRST = "file-text-first-41c7";
const std::string MARK_SECOND = "file-text-second-b83e";
const std::string MARK_EDITED = "file-text-edited-06fa";

std::string textWith(const std::string& mark) {
    return "// " + mark + "\nvec3 getProceduralColor() { return vec3(1.0, 0.5, 0.0); }\n";
}

// whole seconds, so a file system that keeps coarser times than a millisecond keeps them exactly
const qint64 NOON_MS = 1767268800000;   // a moment in 2026
const qint64 TEN_SECONDS_MS = 10000;

// A Procedural given its shader as a local file, the way an entity's material gives it (setProceduralData), and
// drawn the way a renderer draws it (prepare)
struct FileProcedural : public Procedural {
    FileProcedural() {
        // the six a material's Procedural carries (graphics::ProceduralMaterial::initializeProcedural)
        _vertexSourceId = shader::render_utils::vertex::simple_procedural;
        _vertexSourceSkinnedId = shader::render_utils::vertex::simple_procedural_deformed;
        _vertexSourceSkinnedDQId = shader::render_utils::vertex::simple_procedural_deformeddq;
        _opaqueFragmentSourceId = shader::render_utils::fragment::simple_procedural;
        _opaqueForwardFragmentSourceId = shader::render_utils::fragment::simple_procedural_forward;
        _transparentFragmentSourceId = shader::render_utils::fragment::simple_procedural_translucent;
    }

    void setFiles(const QString& fragmentPath, const QString& vertexPath = QString()) {
        ProceduralData data;
        data.version = 3;
        data.fragmentShaderUrl = fragmentPath.isEmpty() ? QUrl() : QUrl::fromLocalFile(fragmentPath);
        data.vertexShaderUrl = vertexPath.isEmpty() ? QUrl() : QUrl::fromLocalFile(vertexPath);
        setProceduralData(data);
    }

    gpu::ShaderPointer build() {
        const ProceduralProgramKey key(false, false, false, false);
        gpu::Batch batch("ProceduralFileTimeTests");
        prepare(batch, glm::vec3(0.0f), glm::vec3(1.0f), glm::quat(), 0, key);
        auto pipeline = _proceduralPipelines.find(key);
        return pipeline == _proceduralPipelines.end() ? gpu::ShaderPointer() : pipeline->second->getProgram();
    }
};

std::string textOf(const gpu::ShaderPointer& program, gpu::Shader::Type type) {
    if (program) {
        for (const auto& shader : program->getShaders()) {
            if (shader && shader->getType() == type) {
                return shader->getSource().getSource(shader::DEFAULT_DIALECT, shader::Variant::Mono);
            }
        }
    }
    return std::string();
}

bool has(const std::string& text, const std::string& mark) {
    return text.find(mark) != std::string::npos;
}

}  // namespace

// A file in the test's own temporary folder with this text and this modified time; the time is read back from the
// file system and must be the one asked for, or the row that uses the file proves nothing
QString ProceduralFileTimeTests::fileWith(const QString& name, const std::string& text, qint64 modifiedMs) {
    const QString path = _folder.filePath(name);
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return QString();
        }
        file.write(text.data(), (qint64)text.size());
    }
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadWrite) ||
            !file.setFileTime(QDateTime::fromMSecsSinceEpoch(modifiedMs), QFileDevice::FileModificationTime)) {
            return QString();
        }
    }
    if (QFileInfo(path).lastModified().toMSecsSinceEpoch() != modifiedMs) {
        return QString();
    }
    return path;
}

void ProceduralFileTimeTests::initTestCase() {
    DependencyManager::set<tracing::Tracer>();  // making a program profiles itself
    QVERIFY(_folder.isValid());
    QVERIFY(shader::Source::get(shader::render_utils::fragment::simple_procedural).valid());
    QVERIFY(shader::Source::get(shader::render_utils::vertex::simple_procedural).valid());
}

void ProceduralFileTimeTests::anOlderFragmentFileIsRead() {
    const QString first = fileWith("older-first.fs", textWith(MARK_FIRST), NOON_MS);
    const QString second = fileWith("older-second.fs", textWith(MARK_SECOND), NOON_MS - TEN_SECONDS_MS);
    QVERIFY(!first.isEmpty() && !second.isEmpty());

    FileProcedural procedural;
    procedural.setFiles(first);
    QVERIFY(has(textOf(procedural.build(), gpu::Shader::PIXEL), MARK_FIRST));

    procedural.setFiles(second);
    const std::string text = textOf(procedural.build(), gpu::Shader::PIXEL);
    QVERIFY(has(text, MARK_SECOND));
    QVERIFY(!has(text, MARK_FIRST));
}

void ProceduralFileTimeTests::aFragmentFileWithTheSameTimeIsRead() {
    const QString first = fileWith("same-first.fs", textWith(MARK_FIRST), NOON_MS);
    const QString second = fileWith("same-second.fs", textWith(MARK_SECOND), NOON_MS);
    QVERIFY(!first.isEmpty() && !second.isEmpty());

    FileProcedural procedural;
    procedural.setFiles(first);
    QVERIFY(has(textOf(procedural.build(), gpu::Shader::PIXEL), MARK_FIRST));

    procedural.setFiles(second);
    const std::string text = textOf(procedural.build(), gpu::Shader::PIXEL);
    QVERIFY(has(text, MARK_SECOND));
    QVERIFY(!has(text, MARK_FIRST));
}

void ProceduralFileTimeTests::theFirstFragmentFileGivenAgainIsRead() {
    const QString first = fileWith("again-first.fs", textWith(MARK_FIRST), NOON_MS);
    const QString second = fileWith("again-second.fs", textWith(MARK_SECOND), NOON_MS + TEN_SECONDS_MS);
    QVERIFY(!first.isEmpty() && !second.isEmpty());

    FileProcedural procedural;
    procedural.setFiles(first);
    QVERIFY(has(textOf(procedural.build(), gpu::Shader::PIXEL), MARK_FIRST));
    procedural.setFiles(second);
    QVERIFY(has(textOf(procedural.build(), gpu::Shader::PIXEL), MARK_SECOND));

    // back to the first file, which is older than the one just read
    procedural.setFiles(first);
    const std::string text = textOf(procedural.build(), gpu::Shader::PIXEL);
    QVERIFY(has(text, MARK_FIRST));
    QVERIFY(!has(text, MARK_SECOND));
}

void ProceduralFileTimeTests::aVertexFileThatIsNotNewerIsRead() {
    const QString first = fileWith("vertex-first.vs", textWith(MARK_FIRST), NOON_MS);
    const QString same = fileWith("vertex-same.vs", textWith(MARK_SECOND), NOON_MS);
    const QString older = fileWith("vertex-older.vs", textWith(MARK_EDITED), NOON_MS - TEN_SECONDS_MS);
    QVERIFY(!first.isEmpty() && !same.isEmpty() && !older.isEmpty());

    FileProcedural procedural;
    procedural.setFiles(QString(), first);
    QVERIFY(has(textOf(procedural.build(), gpu::Shader::VERTEX), MARK_FIRST));

    procedural.setFiles(QString(), same);
    std::string text = textOf(procedural.build(), gpu::Shader::VERTEX);
    QVERIFY(has(text, MARK_SECOND));
    QVERIFY(!has(text, MARK_FIRST));

    procedural.setFiles(QString(), older);
    text = textOf(procedural.build(), gpu::Shader::VERTEX);
    QVERIFY(has(text, MARK_EDITED));
    QVERIFY(!has(text, MARK_SECOND));
}

void ProceduralFileTimeTests::aFileEditedInPlaceIsReadAgain() {
    // what the modified time is for: the same address, the file's text changed and its time newer
    const QString path = fileWith("edited.fs", textWith(MARK_FIRST), NOON_MS);
    QVERIFY(!path.isEmpty());

    FileProcedural procedural;
    procedural.setFiles(path);
    QVERIFY(has(textOf(procedural.build(), gpu::Shader::PIXEL), MARK_FIRST));

    QCOMPARE(fileWith("edited.fs", textWith(MARK_EDITED), NOON_MS + TEN_SECONDS_MS), path);
    const std::string text = textOf(procedural.build(), gpu::Shader::PIXEL);
    QVERIFY(has(text, MARK_EDITED));
    QVERIFY(!has(text, MARK_FIRST));
}

void ProceduralFileTimeTests::anUnchangedFileIsNotBuiltAgain() {
    // a draw with nothing changed reads no file and makes no new program
    const QString path = fileWith("unchanged.fs", textWith(MARK_FIRST), NOON_MS);
    QVERIFY(!path.isEmpty());

    FileProcedural procedural;
    procedural.setFiles(path);
    auto first = procedural.build();
    auto again = procedural.build();
    QVERIFY(first);
    QCOMPARE(first.get(), again.get());

    // the same address given again changes nothing either
    procedural.setFiles(path);
    QCOMPARE(procedural.build().get(), first.get());
}
