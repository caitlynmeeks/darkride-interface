//
//  ShaderBinaryTests.cpp
//  tests/shaders/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ShaderBinaryTests.h"

#include <cstring>
#include <string>

#include <QtCore/QFile>

#include <shaders/Shaders.h>

QTEST_GUILESS_MAIN(ShaderBinaryTests)

void ShaderBinaryTests::everyBinaryIsSpirv() {
    static const uint32_t SPIRV_MAGIC = 0x07230203;
    int binaries = 0, empty = 0, notWords = 0, noMagic = 0, notTheFile = 0;
    quint64 bytes = 0;
    QVERIFY(!shader::allShaders().empty());
    for (uint32_t id : shader::allShaders()) {
        const shader::Source& source = shader::Source::get(id);
        for (const auto& dialect : source.dialectSources) {
            for (const auto& variant : dialect.second.variantSources) {
                const shader::Binary& binary = variant.second.spirv;
                ++binaries;
                bytes += binary.size();
                // the file the build embedded for it (the loader's own path, Shaders.cpp)
                const std::string path = std::string(":/shaders/") + std::to_string(id) + shader::dialectPath(dialect.first) +
                                         (variant.first == shader::Variant::Stereo ? "stereo/" : "") + "spirv";
                QFile file(path.c_str());
                const QByteArray inFile = file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
                if (inFile.isEmpty() || (size_t)inFile.size() != binary.size() ||
                    memcmp(inFile.constData(), binary.data(), binary.size()) != 0) {
                    if (notTheFile == 0) {
                        qInfo() << "the first that is not its file's bytes: shader" << id << source.name.c_str() << path.c_str()
                                << "file" << inFile.size() << "bytes, in memory" << binary.size();
                    }
                    ++notTheFile;
                }
                if (binary.empty()) {
                    ++empty;
                    continue;
                }
                if (binary.size() % sizeof(uint32_t) != 0 || binary.size() < 5 * sizeof(uint32_t)) {
                    ++notWords;   // a SPIR-V module is whole 32-bit words, its header five of them
                    continue;
                }
                uint32_t first = 0;
                memcpy(&first, binary.data(), sizeof(first));
                if (first != SPIRV_MAGIC) {
                    if (noMagic == 0) {
                        qInfo() << "the first without SPIR-V's magic number: shader" << id << source.name.c_str() << "first word"
                                << Qt::hex << first;
                    }
                    ++noMagic;
                }
            }
        }
    }
    qInfo() << "binaries" << binaries << "," << bytes << "bytes; empty" << empty << "; not whole words" << notWords
            << "; without SPIR-V's magic number" << noMagic << "; not the bytes of its file" << notTheFile;
    QVERIFY(binaries > 0);
    QCOMPARE(empty, 0);
    QCOMPARE(notWords, 0);
    QCOMPARE(noMagic, 0);
    QCOMPARE(notTheFile, 0);
}
