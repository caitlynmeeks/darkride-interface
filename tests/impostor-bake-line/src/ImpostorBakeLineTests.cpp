//
//  ImpostorBakeLineTests.cpp
//  tests/impostor-bake-line/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ImpostorBakeLineTests.h"

#include <QtTest/QtTest>

#include "editor/ImpostorBakeLine.h"

QTEST_GUILESS_MAIN(ImpostorBakeLineTests)

using namespace impostorbakeline;

namespace {

const QString ADDRESS = "https://files.example/impostors/lamp.albedo.png";
const QString OPEN_QUOTE = QString(QChar(0x201C));
const QString CLOSE_QUOTE = QString(QChar(0x201D));

QString quoted(const QString& name) {
    return OPEN_QUOTE + name + CLOSE_QUOTE;
}

int sentences(const QString& text) {
    return text.count(QRegularExpression("[.]( |$)"));
}

}

// with Vulkan: said up front, never with a count or a "Try again" (mary, VULKAN-WORDS draft 44)
void ImpostorBakeLineTests::testBackendRefusal() {
    const Line line = forBackendRefusal();
    QCOMPARE(line.text, QString("Impostors can't be baked with Vulkan yet."));
    QCOMPARE(line.tooltip, QString("To bake them, untick Developer > Render > Use Vulkan (experimental) and restart "
                                   "Darkride. The old ones stay as they are."));
    QVERIFY(!line.clears);
    QVERIFY(!line.text.contains(QRegularExpression("[0-9]")));
    QVERIFY(!line.tooltip.contains("Try again"));
}

void ImpostorBakeLineTests::testQuotedName() {
    QCOMPARE(quotedName(QString()), QString("a model"));
    QCOMPARE(quotedName("   "), QString("a model"));
    QCOMPARE(quotedName("Lamp"), quoted("Lamp"));
    // a double quote inside can't close ours early
    QCOMPARE(quotedName("Big \"red\" lamp"), quoted("Big 'red' lamp"));
    QCOMPARE(quotedName(OPEN_QUOTE + "x" + CLOSE_QUOTE), quoted("'x'"));
    QCOMPARE(quotedName("two\nlines"), quoted("two lines"));
    // longer than 40: cut in the middle with one ellipsis, so the ending stays (VOICE)
    const QString ellipsis = QString(QChar(0x2026));
    QCOMPARE(quotedName(QString(80, 'a')), quoted(QString(20, 'a') + ellipsis + QString(19, 'a')));
    QCOMPARE(quotedName("Harbour lamp post with the green glass shade.glb"), quoted("Harbour lamp post wi" + ellipsis + "een glass shade.glb"));
    QCOMPARE(quotedName(QString(40, 'b')), quoted(QString(40, 'b')));
}

void ImpostorBakeLineTests::testOneBake() {
    Line line = forOne(true, ADDRESS, QString());
    QCOMPARE(line.text, QString("Impostor baked."));
    QVERIFY(line.clears);
    QVERIFY(line.tooltip.isEmpty());
    QVERIFY(forOne(true, ADDRESS + " (upload failed: you're signed out)", QString()).clears);

    // made but not uploaded: not a success, and it stays
    line = forOne(true, ADDRESS, "you're signed out");
    QCOMPARE(line.text, QString("Couldn't upload this impostor: you're signed out."));
    QCOMPARE(line.tooltip, QString("It shows only on this computer. Sign in, then bake again."));
    QVERIFY(!line.clears);
    line = forOne(true, ADDRESS, "no access token");
    QCOMPARE(line.text, QString("Couldn't upload this impostor: you're signed out."));
    line = forOne(true, ADDRESS, "Storage is full");
    QCOMPARE(line.text, QString("Couldn't upload this impostor: My Files is full."));
    QCOMPARE(line.tooltip, QString("It shows only on this computer. Make room in My Files, then bake again."));
    line = forOne(true, ADDRESS, "Connection refused");
    QCOMPARE(line.text, QString("Couldn't upload this impostor: My Files didn't answer."));
    QCOMPARE(line.tooltip, QString("It shows only on this computer. Bake again in a moment."));

    // a failure: the reason in mary's words, what next in the tooltip where one helps
    line = forOne(false, "timed out waiting for the frames", QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor: its pictures didn't come back in time."));
    QCOMPARE(line.tooltip, line.text + " Bake again.");
    QVERIFY(!line.clears);
    line = forOne(false, "no loaded model on the entity or under it", QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor: its model hasn't loaded."));
    QCOMPARE(line.tooltip, line.text + " Wait until you can see it, then bake again.");
    line = forOne(false, "the model has no size", QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor: its model has no size."));
    line = forOne(false, "no such entity", QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor: it's no longer in this world."));
    QVERIFY(line.tooltip.isEmpty());
    line = forOne(false, "the entity went away", QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor: it was deleted while baking."));
    // the path stays in the log
    line = forOne(false, "could not write /path/to/impostors/lamp.albedo.png", QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor: its pictures couldn't be saved on this computer."));
    QVERIFY(!line.text.contains("/path/to") && !line.tooltip.contains("/path/to"));
    // a reason with no words of its own yet: never raw in the first line; the baker's text is the tooltip's detail
    line = forOne(false, "a new reason.", QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor."));
    QCOMPARE(line.tooltip, QString("Couldn't bake this impostor. Details: a new reason."));
    line = forOne(false, QString(), QString());
    QCOMPARE(line.text, QString("Couldn't bake this impostor."));
    QVERIFY(line.tooltip.isEmpty());
}

void ImpostorBakeLineTests::testCountAllBaked() {
    Tally tally;
    for (int i = 0; i < 5; ++i) {
        tally.add("Lamp", true, ADDRESS, QString());
    }
    Line line = tally.line(5);
    QCOMPARE(line.text, QString("Baked 5 impostors."));
    QVERIFY(line.clears);
    Tally one;
    one.add("Lamp", true, ADDRESS, QString());
    QCOMPARE(one.line(1).text, QString("Baked 1 impostor."));
}

// the bake count: a bake that made no card was counted as baked ("Baked 5 impostors" with none made)
void ImpostorBakeLineTests::testCountFailuresAreCounted() {
    Tally tally;
    tally.add("Lamp", false, "no loaded model on the entity or under it", QString());
    tally.add("Chair", true, ADDRESS, QString());
    tally.add("Table", false, "timed out waiting for the frames", QString());
    tally.add("Shelf", true, ADDRESS, QString());
    tally.add("Rug", true, ADDRESS, QString());
    Line line = tally.line(5);
    QCOMPARE(line.text, QString("2 of 5 impostors didn't bake."));
    QCOMPARE(line.tooltip, "Couldn't bake " + quoted("Lamp") +
                               ": its model hasn't loaded. Wait until you can see it, then bake again. The other 3 baked.");
    QVERIFY(!line.clears);
    QVERIFY(!line.text.startsWith("Baked"));

    Tally none;
    none.add("Lamp", false, "timed out waiting for the frames", QString());
    none.add("Chair", false, "timed out waiting for the frames", QString());
    none.add("Table", false, "no such entity", QString());
    line = none.line(3);
    QCOMPARE(line.text, QString("None of the 3 impostors baked."));
    QCOMPARE(line.tooltip, "Couldn't bake " + quoted("Lamp") + ": its pictures didn't come back in time. Bake again.");
    QVERIFY(!line.clears);

    // one in the count: its own line, by name
    Tally single;
    single.add(QString(), false, "no such entity", QString());
    line = single.line(1);
    QCOMPARE(line.text, QString("Couldn't bake a model: it's no longer in this world."));
    QVERIFY(line.tooltip.isEmpty());

    Tally two;
    two.add("Lamp", false, "the entity went away", QString());
    two.add("Chair", true, ADDRESS, QString());
    QCOMPARE(two.line(2).tooltip, "Couldn't bake " + quoted("Lamp") + ": it was deleted while baking. The other 1 baked.");

    // a reason with no words: the name alone in the first sentence, the baker's text as the detail
    Tally unknown;
    unknown.add("Lamp", false, "a new reason", QString());
    unknown.add("Chair", true, ADDRESS, QString());
    unknown.add("Table", true, ADDRESS, QString());
    line = unknown.line(3);
    QCOMPARE(line.text, QString("1 of 3 impostors didn't bake."));
    QCOMPARE(line.tooltip, "Couldn't bake " + quoted("Lamp") + ". Details: a new reason. The other 2 baked.");
}

void ImpostorBakeLineTests::testCountUploadsOnly() {
    Tally tally;
    tally.add("Lamp", true, ADDRESS, "you're signed out");
    tally.add("Chair", true, ADDRESS, "you're signed out");
    tally.add("Table", true, ADDRESS, QString());
    tally.add("Shelf", true, ADDRESS, QString());
    tally.add("Rug", true, ADDRESS, QString());
    Line line = tally.line(5);
    QCOMPARE(line.text, QString("Baked 5 impostors, but 2 show only on this computer."));
    QCOMPARE(line.tooltip, QString("Couldn't upload them to My Files: you're signed out. Sign in, then bake them again."));
    QVERIFY(!line.clears);

    Tally one;
    one.add("Lamp", true, ADDRESS, "Storage is full");
    one.add("Chair", true, ADDRESS, QString());
    line = one.line(2);
    QCOMPARE(line.text, QString("Baked 2 impostors, but 1 shows only on this computer."));
    QCOMPARE(line.tooltip, QString("Couldn't upload it to My Files: My Files is full. Make room in My Files, then bake it again."));

    Tally all;
    all.add("Lamp", true, ADDRESS, "Connection refused");
    all.add("Chair", true, ADDRESS, "Connection refused");
    line = all.line(2);
    QCOMPARE(line.text, QString("Baked 2 impostors, but both show only on this computer."));
    QCOMPARE(line.tooltip, QString("Couldn't upload them to My Files: My Files didn't answer. Bake them again in a moment."));
    all.add("Table", true, ADDRESS, "Connection refused");
    QCOMPARE(all.line(3).text, QString("Baked 3 impostors, but they all show only on this computer."));

    Tally single;
    single.add("Lamp", true, ADDRESS, "you're signed out");
    QCOMPARE(single.line(1).text, QString("Baked 1 impostor, but it shows only on this computer."));
}

// failures and uploads together: the bar leads with what didn't bake; the tooltip keeps to three sentences and its
// counts add up
void ImpostorBakeLineTests::testCountMixedStaysThreeSentences() {
    Tally tally;
    tally.add("Lamp", false, "no loaded model on the entity or under it", QString());
    tally.add("Chair", false, "no loaded model on the entity or under it", QString());
    tally.add("Table", true, ADDRESS, "you're signed out");
    tally.add("Shelf", true, ADDRESS, QString());
    tally.add("Rug", true, ADDRESS, QString());
    Line line = tally.line(5);
    QCOMPARE(line.text, QString("2 of 5 impostors didn't bake."));
    QCOMPARE(line.tooltip, "Couldn't bake " + quoted("Lamp") +
                               ": its model hasn't loaded. The other 2 baked. 1 more shows only on this computer: you're signed out.");
    QCOMPARE(sentences(line.tooltip), 3);

    // no clean bake left to name: the upload sentence follows the reason
    Tally noClean;
    noClean.add("Lamp", false, "the entity went away", QString());
    noClean.add("Chair", true, ADDRESS, "you're signed out");
    line = noClean.line(2);
    QCOMPARE(line.text, QString("1 of 2 impostors didn't bake."));
    QCOMPARE(line.tooltip, "Couldn't bake " + quoted("Lamp") +
                               ": it was deleted while baking. 1 more shows only on this computer: you're signed out.");

    // a fresh tally after a count starts empty
    tally = Tally();
    tally.add("Lamp", true, ADDRESS, QString());
    QCOMPARE(tally.line(1).text, QString("Baked 1 impostor."));
}
