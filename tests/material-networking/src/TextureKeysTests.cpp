//
//  TextureKeysTests.cpp
//  tests/material-networking/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "TextureKeysTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtTest/QtTest>

#include <material-networking/TextureKeys.h>

QTEST_GUILESS_MAIN(TextureKeysTests)

namespace {

const QUrl ADDRESS_A("https://files.example/world/wall.ktx");
const QUrl ADDRESS_B("https://files.example/other/wall.ktx");
const QByteArray NAME_1 = QByteArray::fromHex("000102030405060708090a0b0c0d0e0f");
const QByteArray NAME_2 = QByteArray::fromHex("100102030405060708090a0b0c0d0e0f");

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/material-networking/src/TextureKeysTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    return (there && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
}

}

void TextureKeysTests::testTheKeyHasTheTablesForm() {
    for (const QByteArray& name : { NAME_1, NAME_2, QByteArray() }) {
        const QByteArray key = QByteArray::fromStdString(texturekeys::forFetchedKtx(ADDRESS_A, name));
        QCOMPARE(key.size(), 32);
        QCOMPARE(key, key.toLower());
        QCOMPARE(QByteArray::fromHex(key).toHex(), key);   // hex and nothing else
    }
}

void TextureKeysTests::testTheKeyIsTheSameForTheSameFile() {
    QCOMPARE(texturekeys::forFetchedKtx(ADDRESS_A, NAME_1), texturekeys::forFetchedKtx(QUrl(ADDRESS_A.toString()), QByteArray(NAME_1)));
    // a key written down when this test was written: the rule may not change without the cache's version (its files
    // are found again by this key on the next run)
    QCOMPARE(QByteArray::fromStdString(texturekeys::forFetchedKtx(ADDRESS_A, NAME_1)), QByteArray("ba631b3cb32e644aa15e32e9dd9abaf0"));
}

void TextureKeysTests::testTheKeyIsOfItsAddressAndItsCarriedName() {
    const std::string a1 = texturekeys::forFetchedKtx(ADDRESS_A, NAME_1);
    QVERIFY(a1 != texturekeys::forFetchedKtx(ADDRESS_B, NAME_1));       // the same name from another address
    QVERIFY(a1 != texturekeys::forFetchedKtx(ADDRESS_A, NAME_2));       // another name from the same address
    QVERIFY(a1 != texturekeys::forFetchedKtx(ADDRESS_A, QByteArray())); // no name from the same address
    QVERIFY(a1 != texturekeys::forFetchedKtx(QUrl("https://files.example/world/wall.ktx?x"), NAME_1));
}

void TextureKeysTests::testTheKeyIsNeverTheCarriedNameItself() {
    // a fetched file's key is never the bytes it carries
    for (const QUrl& address : { ADDRESS_A, ADDRESS_B, QUrl("file:///tmp/wall.ktx"), QUrl() }) {
        for (const QByteArray& name : { NAME_1, NAME_2 }) {
            QVERIFY(QByteArray::fromStdString(texturekeys::forFetchedKtx(address, name)) != name.toHex());
        }
    }
}

void TextureKeysTests::testThePartsAreKeptApart() {
    // bytes moved from the end of the address to the front of the name give another key
    const QUrl shortAddress("https://files.example/a");
    const QUrl longAddress("https://files.example/ab");
    QVERIFY(texturekeys::forFetchedKtx(shortAddress, QByteArray("bc")) != texturekeys::forFetchedKtx(longAddress, QByteArray("c")));
}

void TextureKeysTests::testAWorldFilesKeyIsOfItsConnection() {
    const QUrl worldFile("atp:/textures/wall.ktx");
    const QByteArray visit1 = QByteArray::fromHex("00112233445566778899aabbccddeeff");
    const QByteArray visit2 = QByteArray::fromHex("ff112233445566778899aabbccddeeff");
    QVERIFY(!texturekeys::namesOneFile(worldFile));
    QVERIFY(!texturekeys::namesOneFile(QUrl("ATP:/textures/wall.ktx")));
    QVERIFY(!texturekeys::namesOneFile(QUrl("atp:0123456789abcdef.ktx")));
    QVERIFY(texturekeys::namesOneFile(ADDRESS_A));
    QVERIFY(texturekeys::namesOneFile(QUrl("file:///tmp/wall.ktx")));
    // the same address and carried name in two connections: two keys; in one connection: one key
    QVERIFY(texturekeys::forFetchedKtx(worldFile, NAME_1, visit1) != texturekeys::forFetchedKtx(worldFile, NAME_1, visit2));
    QCOMPARE(texturekeys::forFetchedKtx(worldFile, NAME_1, visit1), texturekeys::forFetchedKtx(worldFile, NAME_1, visit1));
    // no connection value given: a value of this process stands in, never none
    QVERIFY(texturekeys::forFetchedKtx(worldFile, NAME_1) != texturekeys::forFetchedKtx(worldFile, NAME_1, visit1));
    QCOMPARE(texturekeys::forFetchedKtx(worldFile, NAME_1), texturekeys::forFetchedKtx(worldFile, NAME_1));
    // an address that names one file: the connection is not in its key (its cache file is found again next run)
    QCOMPARE(texturekeys::forFetchedKtx(ADDRESS_A, NAME_1, visit1), texturekeys::forFetchedKtx(ADDRESS_A, NAME_1, visit2));
    QCOMPARE(texturekeys::forFetchedKtx(ADDRESS_A, NAME_1, visit1), texturekeys::forFetchedKtx(ADDRESS_A, NAME_1));
}

// Read from the source: no path of the texture cache makes a table key from a file's carried name by itself.
void TextureKeysTests::testEveryPathOfTheCacheAsksTheOneFunction() {
    const QByteArray cache = sourceText("libraries/material-networking/src/material-networking/TextureCache.cpp");
    QVERIFY(!cache.isEmpty());
    // the carried name is read in three places (a fetched file, a file from a local path, a file found again through
    // the texture index) and each gives it to the one function
    QCOMPARE(cache.count("gpu::SOURCE_HASH_KEY"), 3);
    QCOMPARE(cache.count("texturekeys::forFetchedKtx("), 3);
    QCOMPARE(cache.count("texturekeys::forFetchedKtx(activeUrl, "), 2);    // the fetched file, the index's check
    QCOMPARE(cache.count("texturekeys::forFetchedKtx(_activeUrl, "), 1);   // the local path
    // and nowhere is the name's hex, or an address's hex, a key
    QCOMPARE(cache.count("binaryHash.toHex()"), 0);
    QCOMPARE(cache.count(".toLocal8Bit().toHex()"), 0);
    // a file found again through the index is used only when its key is the one the rule gives for it
    QCOMPARE(cache.count("if (expected != hash) {"), 1);
    // a file already under the key when a fetched one is written: one that could not be read is replaced; and the
    // texture is built from the file the cache hands back, never from the bytes just made beside another file
    QCOMPARE(cache.count("KTXCache::Metadata(filename, length), unreadableFile)"), 1);
    QCOMPARE(cache.count("texture = gpu::Texture::unserialize(file, filename);"), 1);
    QCOMPARE(cache.count("gpu::Texture::build(newKtxDescriptor)"), 0);
    // the world's own files: the fetch's key carries the connection it was asked in, taken when the texture object
    // is made; the value is made anew when the client leaves a world; the index never holds such an address
    QCOMPARE(cache.count("texturekeys::forFetchedKtx(activeUrl, carriedName, connectionValue);"), 1);
    QCOMPARE(cache.count("texturekeys::forFetchedKtx(_activeUrl, carriedName, _connectionValue);"), 1);
    QCOMPARE(cache.count("auto connectionValue = _connectionValue;"), 1);
    QCOMPARE(cache.count("&DomainHandler::disconnectedFromDomain"), 1);
    QCOMPARE(cache.count("texturekeys::newConnectionValue();"), 1);
    QCOMPARE(cache.count("TextureIndex::lookup("), 1);
    QCOMPARE(cache.count("texturekeys::namesOneFile(_activeUrl) ? TextureIndex::lookup(_activeUrl)"), 1);
    QCOMPARE(cache.count("TextureIndex::remember("), 1);
    QCOMPARE(cache.count("if (texturekeys::namesOneFile(activeUrl)) {\n            TextureIndex::remember(activeUrl, "), 1);
    const QByteArray cacheHeader = sourceText("libraries/material-networking/src/material-networking/TextureCache.h");
    QCOMPARE(cacheHeader.count("const QByteArray _connectionValue { texturekeys::connectionValue() };"), 1);
}

void TextureKeysTests::testTheCacheVersionMoved() {
    // files written under the old rule are not found by the new one: the cache starts again once
    const QByteArray ktxCache = sourceText("libraries/material-networking/src/material-networking/KTXCache.cpp");
    QVERIFY(ktxCache.contains("const int KTXCache::CURRENT_VERSION = 0x02;"));
}

// the four fallback textures are made when the cache is made, before any image reader asks for one. By source: the
// constructor calls each getter.
void TextureKeysTests::testTheFallbackTexturesAreMadeWithTheCache() {
    const QByteArray cache = sourceText("libraries/material-networking/src/material-networking/TextureCache.cpp");
    QVERIFY2(!cache.isEmpty(), "the source tree was not found above the test's folder");
    const int from = cache.indexOf("TextureCache::TextureCache() {");
    QVERIFY(from >= 0);
    const int to = cache.indexOf("\n}\n", from);
    QVERIFY(to > from);
    const QByteArray made = cache.mid(from, to - from);
    for (const char* getter : { "getWhiteTexture();", "getGrayTexture();", "getBlueTexture();", "getBlackTexture();" }) {
        QCOMPARE(made.count(getter), 1);
    }
}
