//
//  PropertyFlagsTests.cpp
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  A property flags field reads back as it was written, and a field cut short by the end of its buffer reads as
//  nothing: no flag is taken from it and no byte is counted as read.
//

#include "PropertyFlagsTests.h"

#include <vector>

#include <BufferParser.h>
#include <PropertyFlags.h>

QTEST_MAIN(PropertyFlagsTests)

namespace {

enum TestFlag : int { TEST_FLAG_FIRST = 0, TEST_FLAG_LAST = 299 };
using Flags = PropertyFlags<TestFlag>;

Flags flagsOf(const std::vector<int>& set) {
    Flags flags;
    for (int flag : set) {
        flags.setHasProperty(static_cast<TestFlag>(flag));
    }
    return flags;
}

// sets of every size class: none, one low, a few spread, one high, and many up to the last
std::vector<std::vector<int>> sets() {
    std::vector<int> many;
    for (int flag = 0; flag <= TEST_FLAG_LAST; flag += 3) {
        many.push_back(flag);
    }
    many.push_back(TEST_FLAG_LAST);
    return { {}, { 0 }, { 3, 9, 17 }, { 6, 7, 40, 64, 65 }, { 250 }, many };
}

const uint8_t* bytes(const QByteArray& data) {
    return reinterpret_cast<const uint8_t*>(data.constData());
}

QString nameOf(const std::vector<int>& set) {
    return QString("set of %1 flags (last %2)").arg(set.size()).arg(set.empty() ? -1 : set.back());
}

}

void PropertyFlagsTests::wholeFieldsReadBackByteForByte() {
    for (const auto& set : sets()) {
        Flags written = flagsOf(set);
        const QByteArray field = written.encode();
        Flags read;
        const size_t used = read.decode(bytes(field), field.size());
        QVERIFY2(used == (size_t)field.size(), qPrintable(nameOf(set)));
        QVERIFY2((size_t)read.getEncodedLength() == used, qPrintable(nameOf(set)));
        for (int flag = TEST_FLAG_FIRST; flag <= TEST_FLAG_LAST; flag++) {
            QVERIFY2(read.getHasProperty(static_cast<TestFlag>(flag)) == written.getHasProperty(static_cast<TestFlag>(flag)),
                     qPrintable(nameOf(set) + QString(": flag %1").arg(flag)));
        }
        QCOMPARE(read.encode(), field);
    }
}

void PropertyFlagsTests::aWholeFieldReadsOnlyItsOwnBytes() {
    for (const auto& set : sets()) {
        const QByteArray field = flagsOf(set).encode();
        const QByteArray followed = field + QByteArray(16, char(0xFF));
        Flags read;
        QVERIFY2(read.decode(bytes(followed), followed.size()) == (size_t)field.size(), qPrintable(nameOf(set)));
    }
}

void PropertyFlagsTests::everyCutLengthTakesNothing() {
    for (const auto& set : sets()) {
        const QByteArray field = flagsOf(set).encode();
        for (int length = 0; length < field.size(); length++) {
            const QString row = nameOf(set) + QString(", cut to %1 of %2 bytes").arg(length).arg(field.size());
            Flags read;
            QVERIFY2(read.decode(bytes(field), length) == 0, qPrintable(row + ": bytes counted as read"));
            QVERIFY2(read.isEmpty(), qPrintable(row + ": a flag was taken"));
            QVERIFY2(read.getEncodedLength() == 0, qPrintable(row));
        }
    }
}

void PropertyFlagsTests::aFieldWhoseLengthPassesTheBufferTakesNothing() {
    // its lead bits say four bytes; two are there
    const QByteArray field("\xE0\x80", 2);
    Flags read;
    QCOMPARE(read.decode(bytes(field), field.size()), (size_t)0);
    QVERIFY(read.isEmpty());
}

void PropertyFlagsTests::leadBitsThatNeverEndTakeNothing() {
    const QByteArray field("\xFF\xFF\xFF", 3);
    Flags read;
    QCOMPARE(read.decode(bytes(field), field.size()), (size_t)0);
    QVERIFY(read.isEmpty());
}

void PropertyFlagsTests::theParserMarksACutFieldAsPassingTheEnd() {
    const QByteArray field = flagsOf({ 6, 7, 40, 64, 65 }).encode();
    {
        BufferParser parser(bytes(field), field.size());
        Flags read;
        parser.readFlags(read);
        QVERIFY(!parser.overrun());
        QCOMPARE(parser.offset(), (size_t)field.size());
    }
    for (int length = 0; length < field.size(); length++) {
        BufferParser parser(bytes(field), length);
        Flags read;
        parser.readFlags(read);
        QVERIFY2(parser.overrun(), qPrintable(QString("cut to %1 of %2 bytes").arg(length).arg(field.size())));
        QVERIFY(read.isEmpty());
    }
}
