//
//  SanitizeTextTests.cpp
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "SanitizeTextTests.h"

#include <QtTest/QtTest>

#include <SanitizeText.h>

QTEST_MAIN(SanitizeTextTests)

void SanitizeTextTests::testInvisibleCharactersDropped() {
    // tag characters: invisible, and able to carry hidden text ("run" here); each is a surrogate pair
    const QString tags = QString("add a box") + QString::fromUcs4(U"\U000E0001\U000E0072\U000E0075\U000E006E") + " please";
    QCOMPARE(sanitizeText(tags), QString("add a box please"));
    QCOMPARE(sanitizeTextOneLine(tags), QString("add a box please"));
    // C0, DEL, C1
    QCOMPARE(sanitizeText(QString("a\x01" "b\x7f" "c") + QChar(0x85) + "d"), QString("abcd"));
    // the line and paragraph separators, in both forms
    const QString separators = QString("one") + QChar(0x2028) + "two" + QChar(0x2029) + "three";
    QCOMPARE(sanitizeText(separators), QString("onetwothree"));
    QCOMPARE(sanitizeTextOneLine(separators), QString("onetwothree"));
    // bidi marks, overrides and isolates; zero-width and other invisible format characters
    QCOMPARE(sanitizeText(QString("x") + QChar(0x061c) + QChar(0x2060) + QChar(0x200e) + QChar(0xfeff) + "y"), QString("xy"));
    QCOMPARE(sanitizeText(QString("r") + QChar(0x202e) + "tl" + QChar(0x2066) + "i" + QChar(0x2069)), QString("rtli"));
    QCOMPARE(sanitizeText(QString("p") + QChar(0x2061) + QChar(0x2064) + QChar(0x206a) + QChar(0x206f) + QChar(0xfff9) +
                          QChar(0xfffb) + QChar(0x180e) + QChar(0x200b) + QChar(0x200d) + "q"), QString("pq"));
    // the soft hyphen and the Hangul fillers: a name made of them looks blank (security, 11-14)
    QCOMPARE(sanitizeTextOneLine(QString("s") + QChar(0x00ad) + QChar(0x115f) + QChar(0x1160) + QChar(0x3164) +
                                 QChar(0xffa0) + "t"), QString("st"));
    QCOMPARE(sanitizeTextOneLine(QString(QChar(0x3164)).repeated(5)), QString());
    // ordinary text from anywhere stays as it is
    const QString ordinary = QString::fromUcs4(U"Café ünïcødé 日本語 \U0001F600 ok");
    QCOMPARE(sanitizeText(ordinary), ordinary);
    QCOMPARE(sanitizeTextOneLine(ordinary), ordinary);
}

void SanitizeTextTests::testLineBreaksAndTabs() {
    QCOMPARE(sanitizeText("a\tb\nc\r\n"), QString("a b\nc\n"));
    // one line: a break can't start a line of its own (a forged log line)
    QCOMPARE(sanitizeTextOneLine("a\tb\nc\r\n"), QString("a b c "));
    QCOMPARE(sanitizeTextOneLine("ping\n[ERROR] forged"), QString("ping [ERROR] forged"));
}

void SanitizeTextTests::testVariationSelectors() {
    // the variation selectors supplement, and a run of selectors (only the first stays)
    QCOMPARE(sanitizeText(QString("a") + QString::fromUcs4(U"\U000E0100\U000E01EF") + "b"), QString("ab"));
    const QString heart = QString::fromUcs4(U"❤️");
    QCOMPARE(sanitizeText(heart), heart);
    QCOMPARE(sanitizeText(QString::fromUcs4(U"❤️︎︀") + "x"), heart + "x");
}

void SanitizeTextTests::testCapCountsCodePoints() {
    // the cap counts code points kept, and never splits a pair
    const QString pairs = QString::fromUcs4(U"\U0001F600\U0001F601\U0001F602");
    QCOMPARE(sanitizeText(pairs, 2), QString::fromUcs4(U"\U0001F600\U0001F601"));
    QCOMPARE(sanitizeTextOneLine(pairs, 2), QString::fromUcs4(U"\U0001F600\U0001F601"));
    QCOMPARE(sanitizeText("abcdef", 3), QString("abc"));
    QCOMPARE(sanitizeText("abc", 0), QString("abc"));
    // dropped characters don't count
    QCOMPARE(sanitizeTextOneLine(QString(QChar(0x200b)).repeated(100) + "abc", 3), QString("abc"));
}

void SanitizeTextTests::testSplitPairs() {
    // a tag character cut in half (a lone high or low surrogate) isn't kept as half a character
    const QString tag = QString::fromUcs4(U"\U000E0072");
    QCOMPARE(tag.size(), 2);
    const QString high = QString("a") + tag.at(0) + "b";
    const QString low = QString("a") + tag.at(1) + "b";
    for (const QString& cut : { high, low }) {
        const QString result = sanitizeTextOneLine(cut);
        for (const QChar c : result) {
            QVERIFY2(!c.isSurrogate(), qPrintable(QString::number(c.unicode(), 16)));
        }
        QVERIFY(result.startsWith("a") && result.endsWith("b"));
    }
}
