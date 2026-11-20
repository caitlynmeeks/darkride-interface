//
//  SettingManagerTests.cpp
//  tests/shared/src
//
//  Created by release on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "SettingManagerTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QSettings>

#include <DependencyManager.h>
#include <SettingHandle.h>
#include <SettingManager.h>

QTEST_MAIN(SettingManagerTests)

namespace {
    const QString DEFAULT_VALUE { "default" };
    const QString FILE_VALUE { "in the file" };

    // what the Manager has written to its file for the key, read with a QSettings of its own
    QVariant fileValue(const QString& key) {
        QSettings settings;
        return settings.value(key);
    }
}

void SettingManagerTests::initTestCase() {
    // The Manager's QSettings is a default one (the app's names and QSettings::defaultFormat()). Wall it into a
    // temporary folder BEFORE the Manager exists, so this test never reads or writes anyone's real settings (the Mac's
    // native format would ignore setPath and use ~/Library/Preferences, so the format is INI).
    QVERIFY(_folder.isValid());
    QCoreApplication::setOrganizationName("DarkrideTest");
    QCoreApplication::setApplicationName("SettingManagerTests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, _folder.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, _folder.path());
    {
        QSettings settings;
        QVERIFY2(settings.fileName().startsWith(_folder.path() + "/"), qPrintable(settings.fileName()));
    }
    QVERIFY(!DependencyManager::isSet<Setting::Manager>());
    _manager = DependencyManager::set<Setting::Manager>();
    QVERIFY(_manager);
    QVERIFY2(_manager->fileName().startsWith(_folder.path() + "/"), qPrintable(_manager->fileName()));
}

// The key holds FILE_VALUE in the file and nothing is pending.
void SettingManagerTests::putInFile(const QString& key) {
    {
        Setting::Handle<QString> handle { key, DEFAULT_VALUE };
        handle.set(FILE_VALUE);
    }
    writePending();
}

// What the save timer does every 5 s: the pending changes go into the file.
bool SettingManagerTests::writePending() {
    return QMetaObject::invokeMethod(_manager.data(), "saveAll", Qt::DirectConnection);
}

// #221, qa's row: removed through handle A, a fresh handle B for the same key reads "not set" before the save (it read
// the old value back from the file, and B then wrote that value back, so the removal was lost); after the save the
// key is gone from the file and a fresh handle still reads "not set".
void SettingManagerTests::removedReadsUnsetBeforeSave() {
    const QString key { "test221/removedWhileAlive" };
    putInFile(key);
    QCOMPARE(fileValue(key).toString(), FILE_VALUE);

    Setting::Handle<QString> a { key, DEFAULT_VALUE };
    QVERIFY(a.isSet());
    a.remove();
    QVERIFY(!a.isSet());
    {
        Setting::Handle<QString> b { key, DEFAULT_VALUE };
        QVERIFY(!b.isSet());
        QCOMPARE(b.get(), DEFAULT_VALUE);
    }
    QCOMPARE(fileValue(key).toString(), FILE_VALUE);  // the removal is still pending

    QVERIFY(writePending());
    QVERIFY(!fileValue(key).isValid());
    Setting::Handle<QString> c { key, DEFAULT_VALUE };
    QVERIFY(!c.isSet());
    QCOMPARE(c.get(), DEFAULT_VALUE);
}

// The same with the handle that removed it already gone (the usual Setting::Handle<T>(key).remove() line).
void SettingManagerTests::removedByTemporaryHandle() {
    const QString key { "test221/removedByTemporary" };
    putInFile(key);
    QCOMPARE(fileValue(key).toString(), FILE_VALUE);

    Setting::Handle<QString>(key, DEFAULT_VALUE).remove();
    QVERIFY(!Setting::Handle<QString>(key, DEFAULT_VALUE).isSet());

    QVERIFY(writePending());
    QVERIFY(!fileValue(key).isValid());
    QVERIFY(!Setting::Handle<QString>(key, DEFAULT_VALUE).isSet());
}

// Unchanged: a value set but not yet saved is what a fresh handle reads, and the save writes it.
void SettingManagerTests::pendingValueWins() {
    const QString key { "test221/pendingValue" };
    putInFile(key);

    Setting::Handle<QString>(key, DEFAULT_VALUE).set("changed");
    QCOMPARE(fileValue(key).toString(), FILE_VALUE);
    QCOMPARE(Setting::Handle<QString>(key, DEFAULT_VALUE).get(), QString("changed"));

    QVERIFY(writePending());
    QCOMPARE(fileValue(key).toString(), QString("changed"));
}

// Unchanged: with nothing pending, a fresh handle reads the file.
void SettingManagerTests::fileValueWithNothingPending() {
    const QString key { "test221/fileValue" };
    putInFile(key);
    QCOMPARE(fileValue(key).toString(), FILE_VALUE);

    Setting::Handle<QString> b { key, DEFAULT_VALUE };
    QVERIFY(b.isSet());
    QCOMPARE(b.get(), FILE_VALUE);
}

// Removed, then set again before the save: a fresh handle reads the new value, and the save writes it.
void SettingManagerTests::removedThenSetAgain() {
    const QString key { "test221/removedThenSet" };
    putInFile(key);

    Setting::Handle<QString> a { key, DEFAULT_VALUE };
    a.remove();
    a.set("again");
    QCOMPARE(Setting::Handle<QString>(key, DEFAULT_VALUE).get(), QString("again"));

    QVERIFY(writePending());
    QCOMPARE(fileValue(key).toString(), QString("again"));
}
