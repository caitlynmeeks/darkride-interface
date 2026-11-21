//
//  SavedNamesTests.cpp
//  tests/shared/src
//
//  Created by scripting on 2026-11-21.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "SavedNamesTests.h"

#include <QtCore/QSettings>
#include <QtCore/QTemporaryDir>

#include <SavedNames.h>

QTEST_GUILESS_MAIN(SavedNamesTests)

using Setting::SavedNames;

// No record (the first start after an update): every name loads, as before there was a record.
void SavedNamesTests::noRecordLoadsEveryName() {
    const SavedNames record = SavedNames::read(QVariant());
    QCOMPARE(record.state(), SavedNames::State::Absent);
    QVERIFY(record.loads("View/Mirror"));
    QVERIFY(record.loads("Developer/Render/Throttle FPS If Not Focus"));
    // a record with no name in it is a record: nothing loads
    const SavedNames empty = SavedNames::read(SavedNames::stored({}));
    QCOMPARE(empty.state(), SavedNames::State::Valid);
    QCOMPARE(empty.size(), 0);
    QVERIFY(!empty.loads("View/Mirror"));
}

// A name in the record loads; a name that isn't does not.
void SavedNamesTests::aRecordLoadsItsNamesAndNoOther() {
    const SavedNames record = SavedNames::read(SavedNames::stored({ "View/Mirror", "Developer/Render/Stats" }));
    QCOMPARE(record.state(), SavedNames::State::Valid);
    QCOMPARE(record.size(), 2);
    QVERIFY(record.loads("View/Mirror"));
    QVERIFY(record.loads("Developer/Render/Stats"));
    QVERIFY(!record.loads("Developer/Render/Another Item"));
    QVERIFY(!record.loads("Render/Stats"));     // the same item's name under another menu is another name
    QStringList held = record.names();
    held.sort();
    QCOMPARE(held, QStringList({ "Developer/Render/Stats", "View/Mirror" }));
    QVERIFY(SavedNames::read(QVariant()).names().isEmpty());                    // no record: no names
    QVERIFY(SavedNames::read(QVariant(QString("not a record"))).names().isEmpty());
    QVERIFY(!record.loads(""));
}

// Exactly: no case folding, no trimming, no reading of '\' as '/'.
void SavedNamesTests::namesAreComparedExactly() {
    const SavedNames record = SavedNames::read(SavedNames::stored({ "View/Mirror" }));
    QVERIFY(!record.loads("view/mirror"));
    QVERIFY(!record.loads("View/Mirror "));
    QVERIFY(!record.loads(" View/Mirror"));
    QVERIFY(!record.loads("View\\Mirror"));
    QVERIFY(!record.loads("View//Mirror"));
}

// What the app stores is text, and reads back as the same names, whatever characters a menu's title holds.
void SavedNamesTests::theStoredFormReadsBack() {
    const QStringList names { "View/Mirror", QString::fromUtf8("Ver/Espejo \xC3\xB1 \"quoted\" \\ back"), "A/B/C/D",
                              "Settings/With, a comma", "Line\nbreak/Item" };
    const QVariant stored = SavedNames::stored(names);
    QCOMPARE(stored.userType(), int(QMetaType::QString));
    const SavedNames record = SavedNames::read(stored);
    QCOMPARE(record.state(), SavedNames::State::Valid);
    QCOMPARE(record.size(), int(names.size()));
    for (const QString& name : names) {
        QVERIFY2(record.loads(name), qPrintable(name));
    }
    // a name given twice is stored once
    QCOMPARE(SavedNames::read(SavedNames::stored({ "A/B", "A/B", "A/C" })).size(), 2);
}

// Through a settings file (a temporary one, in the INI form) the stored text comes back as text with the same names.
void SavedNamesTests::theStoredFormSurvivesASettingsFile() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString file = folder.filePath("saved-names-test.ini");
    const QStringList names { "View/Mirror", "Settings/With, a comma", QString::fromUtf8("Ver/Espejo \xC3\xB1 \"quoted\""),
                              "Developer/Render/Stats" };
    {
        QSettings settings(file, QSettings::IniFormat);
        settings.setValue("private/menuTicksSaved", SavedNames::stored(names));
        settings.setValue("private/oneName", SavedNames::stored({ "View/Mirror" }));
        settings.setValue("private/noName", SavedNames::stored({}));
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
    }
    QSettings settings(file, QSettings::IniFormat);
    const SavedNames record = SavedNames::read(settings.value("private/menuTicksSaved"));
    QCOMPARE(record.state(), SavedNames::State::Valid);
    QCOMPARE(record.size(), int(names.size()));
    for (const QString& name : names) {
        QVERIFY2(record.loads(name), qPrintable(name));
    }
    const SavedNames one = SavedNames::read(settings.value("private/oneName"));
    QCOMPARE(one.state(), SavedNames::State::Valid);
    QCOMPARE(one.size(), 1);
    const SavedNames none = SavedNames::read(settings.value("private/noName"));
    QCOMPARE(none.state(), SavedNames::State::Valid);
    QCOMPARE(none.size(), 0);
    // a setting that isn't in the file: no record
    QCOMPARE(SavedNames::read(settings.value("private/notThere")).state(), SavedNames::State::Absent);
}

void SavedNamesTests::malformed_data() {
    QTest::addColumn<QVariant>("stored");
    QTest::newRow("empty text") << QVariant(QString());
    QTest::newRow("not JSON") << QVariant(QString("View/Mirror"));
    QTest::newRow("cut short") << QVariant(QString("[\"View/Mirror\""));
    QTest::newRow("an object") << QVariant(QString("{\"View/Mirror\":true}"));
    QTest::newRow("a string alone") << QVariant(QString("\"View/Mirror\""));
    QTest::newRow("a number in it") << QVariant(QString("[\"View/Mirror\",1]"));
    QTest::newRow("true in it") << QVariant(QString("[\"View/Mirror\",true]"));
    QTest::newRow("null in it") << QVariant(QString("[\"View/Mirror\",null]"));
    QTest::newRow("a list in it") << QVariant(QString("[\"View/Mirror\",[\"View/Other\"]]"));
    QTest::newRow("an empty name") << QVariant(QString("[\"View/Mirror\",\"\"]"));
    QTest::newRow("text after it") << QVariant(QString("[\"View/Mirror\"] x"));
    QTest::newRow("a list of strings, not text") << QVariant(QStringList { "View/Mirror" });
    QTest::newRow("a list of values, not text") << QVariant(QVariantList { QString("View/Mirror") });
    QTest::newRow("bytes, not text") << QVariant(QByteArray("[\"View/Mirror\"]"));
    QTest::newRow("true") << QVariant(true);
    QTest::newRow("a number") << QVariant(1);
    QTest::newRow("a map") << QVariant(QVariantMap { { "View/Mirror", true } });
}

// Anything but what the app writes: a record that loads nothing, the names it seems to hold included.
void SavedNamesTests::malformed() {
    QFETCH(QVariant, stored);
    const SavedNames record = SavedNames::read(stored);
    QCOMPARE(record.state(), SavedNames::State::Malformed);
    QCOMPARE(record.size(), 0);
    QVERIFY(!record.loads("View/Mirror"));
    QVERIFY(!record.loads(""));
}

namespace {
QString arrayOf(int count, int nameLength) {
    QStringList quoted;
    for (int i = 0; i < count; i++) {
        quoted << "\"" + QString::number(i).rightJustified(nameLength, 'n') + "\"";
    }
    return "[" + quoted.join(",") + "]";
}
}

// The count of names and each name's length are bounded: one over either is malformed, at the bound is read.
void SavedNamesTests::theBounds() {
    const SavedNames most = SavedNames::read(arrayOf(SavedNames::MAX_NAMES, 8));
    QCOMPARE(most.state(), SavedNames::State::Valid);
    QCOMPARE(most.size(), int(SavedNames::MAX_NAMES));
    QCOMPARE(SavedNames::read(arrayOf(SavedNames::MAX_NAMES + 1, 8)).state(), SavedNames::State::Malformed);

    const SavedNames longest = SavedNames::read(arrayOf(2, SavedNames::MAX_NAME_LENGTH));
    QCOMPARE(longest.state(), SavedNames::State::Valid);
    QCOMPARE(longest.size(), 2);
    QCOMPARE(SavedNames::read(arrayOf(2, SavedNames::MAX_NAME_LENGTH + 1)).state(), SavedNames::State::Malformed);

    // far longer than anything the app writes: refused before it is parsed
    const QString huge = "[\"" + QString(16 * 1024 * 1024, 'n') + "\"]";
    QCOMPARE(SavedNames::read(huge).state(), SavedNames::State::Malformed);
}

// The app never writes a record it would not read: a name too long, an empty one and the names past the bound are
// left out (and are not loaded at the next start), the rest is stored.
void SavedNamesTests::whatIsLeftOutOfTheStoredForm() {
    const QString tooLong(SavedNames::MAX_NAME_LENGTH + 1, 'n');
    const SavedNames record = SavedNames::read(SavedNames::stored({ "View/Mirror", tooLong, "", "View/Other" }));
    QCOMPARE(record.state(), SavedNames::State::Valid);
    QCOMPARE(record.size(), 2);
    QVERIFY(record.loads("View/Mirror"));
    QVERIFY(record.loads("View/Other"));
    QVERIFY(!record.loads(tooLong));

    QStringList many;
    for (int i = 0; i < SavedNames::MAX_NAMES + 10; i++) {
        many << "Menu/Item " + QString::number(i);
    }
    const SavedNames bounded = SavedNames::read(SavedNames::stored(many));
    QCOMPARE(bounded.state(), SavedNames::State::Valid);
    QCOMPARE(bounded.size(), int(SavedNames::MAX_NAMES));
    QVERIFY(bounded.loads("Menu/Item 0"));
    QVERIFY(!bounded.loads("Menu/Item " + QString::number(SavedNames::MAX_NAMES)));
}
