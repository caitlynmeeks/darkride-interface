//
//  SizeNoticeLineTests.cpp
//  tests/size-notice-line/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SizeNoticeLineTests.h"

#include <QtTest/QtTest>

#include "editor/SizeNoticeLine.h"

QTEST_GUILESS_MAIN(SizeNoticeLineTests)

using sizenoticeline::forRefusal;

// a world's own script's refusal never reaches the status bar, whatever the notice carries: no line, no tooltip, and
// no key that could hush the person's own notice
void SizeNoticeLineTests::testWorldScriptSaysNothing() {
    for (const bool isNew : { true, false }) {
        for (const QString& property : { QString(), QString("userData") }) {
            const auto line = forRefusal(isNew, property, 32767, "Too big to save: <b>anything</b>", true);
            QVERIFY(!line.show);
            QVERIFY(line.text.isEmpty());
            QVERIFY(line.tooltip.isEmpty());
            QVERIFY(line.key.isEmpty());
        }
    }
    // the same notices from the person's own script are shown
    QVERIFY(forRefusal(true, QString(), 32767, QString(), false).show);
    QVERIFY(forRefusal(false, "userData", 1330, "Too big to save: User Data.", false).show);
}

void SizeNoticeLineTests::testPropertySentenceAsGiven() {
    const QString sentence = "Too big to save: User Data is 2,000 bytes, and one property can hold at most 1,330. Nothing changed.";
    const auto line = forRefusal(false, "userData", 1330, sentence, false);
    QCOMPARE(line.text, sentence);
    QVERIFY(line.tooltip.isEmpty());
}

// a worn item: one sentence built from the limit alone (the notice's own sentence is not used), the why in the tooltip
void SizeNoticeLineTests::testWornItemLines() {
    const auto added = forRefusal(true, QString(), 32767, "NOT SHOWN", false);
    QCOMPARE(added.text, QString("Too big to wear: this item holds more than the 32,767 bytes an avatar can carry."));
    QVERIFY(added.tooltip.endsWith("Nothing was added."));
    const auto changed = forRefusal(false, QString(), 32767, "NOT SHOWN", false);
    QCOMPARE(changed.text,
             QString("Too big to save: this change would make the item hold more than the 32,767 bytes an avatar can carry."));
    QVERIFY(changed.tooltip.endsWith("Nothing changed."));
    QCOMPARE(added.tooltip.count('\n'), 2);
    QVERIFY(!added.text.contains("NOT SHOWN") && !added.tooltip.contains("NOT SHOWN"));
}

// two refusals that show the same line have the same key; different lines, different keys
void SizeNoticeLineTests::testKeys() {
    QCOMPARE(forRefusal(true, QString(), 32767, "a", false).key, forRefusal(true, QString(), 32767, "b", false).key);
    QVERIFY(forRefusal(true, QString(), 32767, "a", false).key != forRefusal(false, QString(), 32767, "a", false).key);
    QVERIFY(forRefusal(false, "userData", 1330, "a", false).key != forRefusal(false, "userData", 1330, "b", false).key);
}
