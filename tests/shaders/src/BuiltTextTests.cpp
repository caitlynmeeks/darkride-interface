//
//  BuiltTextTests.cpp
//  tests/shaders/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "BuiltTextTests.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <string>

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>

#include <shaders/Shaders.h>

QTEST_GUILESS_MAIN(BuiltTextTests)

namespace {

// The two texts, written out here and nowhere computed: a build that made its table from other bytes (a changed
// file, changed line endings) fails against these.
struct Expected {
    const char* name;
    const char* file;   // from the source folder
    const char* sha256;
    uint32_t bytes;
    int version;
};
const Expected EXPECTED[] = {
    { "lightling", "interface/resources/meshes/lightling/lightling.fs",
      "affb817918f25f99b9c0b18b66c6a78328b6b8b60ee1923321958e7e96ae116e", 6498, 3 },
    { "lightling_hair", "interface/resources/meshes/lightling/lightling-hair.fs",
      "130dc4b26a040fa1bbd5f1e490e43faccd30701efa6960590b0b392770bfb9b0", 2375, 3 },
};
const size_t EXPECTED_COUNT = sizeof(EXPECTED) / sizeof(EXPECTED[0]);

const std::string BLOCK_BEGIN { "//PROCEDURAL_BLOCK_BEGIN" };
const std::string BLOCK_END { "//PROCEDURAL_BLOCK_END" };
const std::string VERSION_KEY { "//PROCEDURAL_VERSION" };

QByteArray repoFile(const char* fromSourceFolder) {
    QFile file(QString(DARKRIDE_SOURCE_DIR) + "/" + fromSourceFolder);
    return file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
}

const shader::BuiltText* entryNamed(const char* name) {
    for (const shader::BuiltText& entry : shader::builtTexts()) {
        if (strcmp(entry.name, name) == 0) {
            return &entry;
        }
    }
    return nullptr;
}

size_t countOf(const std::string& text, const std::string& what) {
    size_t count = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) {
        ++count;
    }
    return count;
}

}  // namespace

void BuiltTextTests::theTableIsTheTwoTexts() {
    QCOMPARE(shader::builtTexts().size(), EXPECTED_COUNT);
    std::set<uint32_t> ids;
    for (const Expected& expected : EXPECTED) {
        const shader::BuiltText* entry = entryNamed(expected.name);
        QVERIFY2(entry, expected.name);
        QCOMPARE(QByteArray(entry->sha256), QByteArray(expected.sha256));
        QCOMPARE(entry->bytes, expected.bytes);
        QCOMPARE(entry->version, expected.version);
        for (uint32_t id : { entry->fragment, entry->fragmentForward, entry->fragmentTranslucent }) {
            QVERIFY2(std::find(shader::allShaders().begin(), shader::allShaders().end(), id) != shader::allShaders().end(),
                     "a table entry names a shader that was not built");
            ids.insert(id);
        }
    }
    QCOMPARE(ids.size(), EXPECTED_COUNT * 3);   // six shaders, no id twice
    for (uint32_t id : { (uint32_t)shader::render_utils::fragment::simple_procedural,
                         (uint32_t)shader::render_utils::fragment::simple_procedural_forward,
                         (uint32_t)shader::render_utils::fragment::simple_procedural_translucent }) {
        QVERIFY2(ids.count(id) == 0, "a table entry names the template itself");
    }
}

void BuiltTextTests::eachDigestIsItsFile() {
    for (const Expected& expected : EXPECTED) {
        const QByteArray bytes = repoFile(expected.file);
        QVERIFY2(!bytes.isEmpty(), expected.file);
        QCOMPARE((uint32_t)bytes.size(), expected.bytes);
        QCOMPARE(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex(), QByteArray(expected.sha256));
    }
}

// A material's text from a file is decoded before it is compared with the table (Procedural::readFragmentText), and
// on Qt 5 a file's decode follows the computer's locale (not UTF-8 on Windows): a byte over 127 in a built text (a
// long dash in a comment, say) would come back as other bytes there, the digests would differ, and the effect would
// go off on that build alone, with no error. So a built text holds none.
void BuiltTextTests::eachTextIsPlainAscii() {
    for (const Expected& expected : EXPECTED) {
        const QByteArray bytes = repoFile(expected.file);
        QVERIFY2(!bytes.isEmpty(), expected.file);
        int at = -1;
        for (int i = 0; i < bytes.size(); ++i) {
            if ((unsigned char)bytes[i] > 127) {
                at = i;
                break;
            }
        }
        QVERIFY2(at < 0, qPrintable(QString("%1 holds a byte over 127 at offset %2").arg(expected.file).arg(at)));
    }
}

void BuiltTextTests::eachShaderHoldsTheText() {
    int texts = 0;
    for (const Expected& expected : EXPECTED) {
        const shader::BuiltText* entry = entryNamed(expected.name);
        QVERIFY2(entry, expected.name);
        const QByteArray bytes = repoFile(expected.file);
        QVERIFY2(!bytes.isEmpty(), expected.file);
        const std::string text(bytes.constData(), (size_t)bytes.size());
        const std::string versionLine = "#define PROCEDURAL_V" + std::to_string(expected.version);
        for (uint32_t id : { entry->fragment, entry->fragmentForward, entry->fragmentTranslucent }) {
            const shader::Source& source = shader::Source::get(id);
            QVERIFY2(source.valid(), expected.name);
            QVERIFY(source.replacements.empty());
            QVERIFY(!source.dialectSources.empty());
            for (const auto& dialect : source.dialectSources) {
                QVERIFY(!dialect.second.variantSources.empty());
                for (const auto& variant : dialect.second.variantSources) {
                    const std::string& scribed = variant.second.scribe;
                    // the file's bytes whole, between where the block began and its end marker, which stays
                    const size_t at = scribed.find(text);
                    QVERIFY2(at != std::string::npos, source.name.c_str());
                    QVERIFY2(scribed.compare(at + text.size(), BLOCK_END.size(), BLOCK_END) == 0, source.name.c_str());
                    QCOMPARE(countOf(scribed, BLOCK_BEGIN), (size_t)0);
                    QCOMPARE(countOf(scribed, BLOCK_END), (size_t)1);
                    QCOMPARE(countOf(scribed, VERSION_KEY), (size_t)0);
                    QCOMPARE(countOf(scribed, versionLine), (size_t)1);
                    // compiled: a SPIR-V module of whole words
                    QVERIFY2(variant.second.spirv.size() >= 5 * sizeof(uint32_t), source.name.c_str());
                    QCOMPARE(variant.second.spirv.size() % sizeof(uint32_t), (size_t)0);
                    ++texts;
                }
            }
        }
    }
    qInfo() << "built texts read in shaders:" << texts << "(texts x 3 shaders x dialects x eyes)";
    QVERIFY(texts >= (int)EXPECTED_COUNT * 3);
}

void BuiltTextTests::theTemplateKeepsItsMarkers() {
    for (uint32_t id : { (uint32_t)shader::render_utils::fragment::simple_procedural,
                         (uint32_t)shader::render_utils::fragment::simple_procedural_forward,
                         (uint32_t)shader::render_utils::fragment::simple_procedural_translucent }) {
        const shader::Source& source = shader::Source::get(id);
        QVERIFY(source.valid());
        for (const auto& dialect : source.dialectSources) {
            for (const auto& variant : dialect.second.variantSources) {
                const std::string& scribed = variant.second.scribe;
                QCOMPARE(countOf(scribed, BLOCK_BEGIN), (size_t)1);
                QCOMPARE(countOf(scribed, BLOCK_END), (size_t)1);
                QCOMPARE(countOf(scribed, VERSION_KEY), (size_t)1);
            }
        }
    }
}
