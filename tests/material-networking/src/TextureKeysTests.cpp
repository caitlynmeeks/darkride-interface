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
    // the client's own processed pictures are held under the hex of a 16-byte hash: a fetched file's key is not
    // the hex of the name it carries, from any address tried here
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
    // a file already under the key when a fetched one is written: of another length it is not built on, and one
    // that could not be read is replaced
    QCOMPARE(cache.count("file->getLength() != length"), 1);
    QCOMPARE(cache.count("KTXCache::Metadata(filename, length), unreadableFile)"), 1);
}

void TextureKeysTests::testTheCacheVersionMoved() {
    // files written under the old rule are not found by the new one: the cache starts again once
    const QByteArray ktxCache = sourceText("libraries/material-networking/src/material-networking/KTXCache.cpp");
    QVERIFY(ktxCache.contains("const int KTXCache::CURRENT_VERSION = 0x02;"));
}
