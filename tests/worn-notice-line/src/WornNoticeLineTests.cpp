//
//  WornNoticeLineTests.cpp
//  tests/worn-notice-line/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornNoticeLineTests.h"

#include <QtTest/QtTest>

#include <WornChainDepth.h>

#include "editor/WornNoticeLine.h"

QTEST_GUILESS_MAIN(WornNoticeLineTests)

using wornnoticeline::forRefusal;
using Action = WornItemNotices::Action;
using Reason = WornItemNotices::Reason;

// the design language's lines, written out for these two limits: a limit changed means new expected lines here (the
// code takes its numbers from the limits, so it follows by itself)
void WornNoticeLineTests::testLimitsAsWritten() {
    QCOMPARE(MAX_WORN_CHAIN_DEPTH, 4);
    QCOMPARE(MAX_WORN_ITEMS_UNDER_ONE, 8);
}

// wearing one item on another (the Avatar panel, a world's "wear this", the person's own script)
void WornNoticeLineTests::testWearLines() {
    for (const int count : { 1, 0, -3 }) {   // 1 or less: one item
        auto line = forRefusal(Action::Wear, Reason::TooMany, count);
        QCOMPARE(line.text, QString("Can't wear it there: one worn item can hold up to 8 others, counting items worn on them."));
        QCOMPARE(line.tooltip, QString("Take one off to add another."));

        line = forRefusal(Action::Wear, Reason::TooDeep, count);
        QCOMPARE(line.text, QString("Can't wear it there: worn items stack up to 4 deep."));
        QCOMPARE(line.tooltip, QString("Wear it on an item nearer your avatar."));

        line = forRefusal(Action::Wear, Reason::NotOnWearer, count);
        QCOMPARE(line.text, QString("Can't wear it there: worn items go on your own avatar, or on something you're wearing."));
        QCOMPARE(line.tooltip, QString("Wear it on your avatar instead."));
    }
}

// a new parent for the person's own worn item (Build mode's Inspector or Hierarchy): the same line however many
void WornNoticeLineTests::testParentLines() {
    for (const int count : { 1, 0, 3 }) {
        auto line = forRefusal(Action::Reparent, Reason::TooMany, count);
        QCOMPARE(line.text, QString("Can't use that parent: it would put more than 8 worn items on one item."));
        QCOMPARE(line.tooltip, QString("Nothing changed."));

        line = forRefusal(Action::Reparent, Reason::TooDeep, count);
        QCOMPARE(line.text, QString("Can't use that parent: it would stack worn items more than 4 deep."));
        QCOMPARE(line.tooltip, QString("Nothing changed."));

        line = forRefusal(Action::Reparent, Reason::NotOnWearer, count);
        QCOMPARE(line.text, QString("Can't use that parent: a worn item can only go on your avatar or on something you're wearing."));
        QCOMPARE(line.tooltip, QString("Nothing changed."));
    }
}

// several in one go (a saved avatar or an outfit put on): one line with the count; past 4 deep and over 8 share it
void WornNoticeLineTests::testSeveralWorn() {
    for (const Reason reason : { Reason::TooDeep, Reason::TooMany }) {
        const auto line = forRefusal(Action::Wear, reason, 3);
        QCOMPARE(line.text, QString("3 worn items didn't go on: worn items stack up to 4 deep, with up to 8 on one item."));
        QCOMPARE(line.tooltip, QString("Take some off, or wear them nearer your avatar."));
    }
    const auto line = forRefusal(Action::Wear, Reason::NotOnWearer, 2);
    QCOMPARE(line.text, QString("2 worn items didn't go on: worn items go on your own avatar, or on something you're wearing."));
    QCOMPARE(line.tooltip, QString("Wear them on your avatar instead."));
    QCOMPARE(forRefusal(Action::Wear, Reason::TooDeep, 12).text,
             QString("12 worn items didn't go on: worn items stack up to 4 deep, with up to 8 on one item."));
}

// every line is a whole sentence of plain words: nothing a label could read as markup, never empty
void WornNoticeLineTests::testFixedWordsOnly() {
    for (const Action action : { Action::Wear, Action::Reparent }) {
        for (const Reason reason : { Reason::TooMany, Reason::TooDeep, Reason::NotOnWearer }) {
            for (const int count : { 1, 2, 9 }) {
                const auto line = forRefusal(action, reason, count);
                for (const QString& sentence : { line.text, line.tooltip }) {
                    QVERIFY(!sentence.isEmpty());
                    QVERIFY(sentence.endsWith('.'));
                    QVERIFY(!sentence.contains('<'));
                    QVERIFY(!sentence.contains('&'));
                    QVERIFY(!sentence.contains('\n'));
                }
            }
        }
    }
}
