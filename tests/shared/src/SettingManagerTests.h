//
//  SettingManagerTests.h
//  tests/shared/src
//
//  Created by release on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_SettingManagerTests_h
#define hifi_SettingManagerTests_h

#include <QtCore/QSharedPointer>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

namespace Setting {
    class Manager;
}

class SettingManagerTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void removedReadsUnsetBeforeSave();
    void removedByTemporaryHandle();
    void pendingValueWins();
    void fileValueWithNothingPending();
    void removedThenSetAgain();

private:
    void putInFile(const QString& key);
    bool writePending();

    QTemporaryDir _folder;
    QSharedPointer<Setting::Manager> _manager;
};

#endif // hifi_SettingManagerTests_h
