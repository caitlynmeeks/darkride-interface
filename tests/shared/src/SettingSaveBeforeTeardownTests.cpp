//
//  SettingSaveBeforeTeardownTests.cpp
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SettingSaveBeforeTeardownTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QSettings>
#include <QtTest/QtTest>

#include <DependencyManager.h>
#include <SettingHandle.h>
#include <SettingHelpers.h>
#include <SettingInterface.h>
#include <SettingManager.h>

// no application object at the start, as in main() before Setting::init()
QTEST_APPLESS_MAIN(SettingSaveBeforeTeardownTests)

namespace {
    const QString EARLY_KEY { "testQuitSave/setBeforeTheEarlySave" };
    const QString LATE_KEY { "testQuitSave/setAfterTheEarlySave" };
    const QString EARLY_VALUE { "early-value-6f1c2a" };
    const QString LATE_VALUE { "late-value-9d47e3" };

    // THE CONTROL (a run of its own; one Setting::init() per process): with this variable set to 1 the early save is
    // not called, and the test MUST FAIL at "the early value is in the file".
    const char* CONTROL_VARIABLE = "DARKRIDE_TEST_NO_EARLY_SETTINGS_SAVE";

    int stoppedLines = 0;
    QStringList warnings;
    QtMessageHandler handlerBefore = nullptr;

    void countingHandler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
        if (message.contains("Settings thread stopped.")) {
            ++stoppedLines;
        }
        if (type == QtWarningMsg || type == QtCriticalMsg) {
            warnings << message;
        }
        if (handlerBefore) {
            handlerBefore(type, context, message);
        }
    }
}

// THE WALL, before Setting::init() and before any settings file is opened: a folder of this test's own, names of this
// test's own, and the test FAILS (never skips) unless the settings file is inside the folder. On the Mac and Linux
// setSettingsPathFromEnvironment() does nothing while XDG_CONFIG_HOME is set, so that variable is taken out first.
void SettingSaveBeforeTeardownTests::initTestCase() {
    QVERIFY(!QCoreApplication::instance());
    QVERIFY(_folder.isValid());
    QCoreApplication::setOrganizationName("DarkrideTest");
    QCoreApplication::setApplicationName("SettingSaveBeforeTeardownTests");
    qunsetenv("XDG_CONFIG_HOME");
    qputenv("TIVOLI_APP_DATA_DIR", _folder.path().toLocal8Bit());

    QCOMPARE(setSettingsPathFromEnvironment(), _folder.path());
    {
        QSettings settings(JSON_FORMAT, QSettings::UserScope, QCoreApplication::organizationName(),
                           QCoreApplication::applicationName());
        QVERIFY2(settings.fileName().startsWith(_folder.path() + "/"), qPrintable(settings.fileName()));
    }

    QVERIFY(!DependencyManager::isSet<Setting::Manager>());
    Setting::init();
    auto manager = DependencyManager::get<Setting::Manager>();
    QVERIFY(manager);
    _fileName = manager->fileName();
    QVERIFY2(_fileName.startsWith(_folder.path() + "/"), qPrintable(_fileName));
}

// the settings file as it is on disk (not through a QSettings, which shares what is in memory)
QByteArray SettingSaveBeforeTeardownTests::fileBytes() const {
    QFile file(_fileName);
    if (!file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    return file.readAll();
}

void SettingSaveBeforeTeardownTests::earlySaveThenTeardownSave() {
    QVERIFY2(_fileName.startsWith(_folder.path() + "/"), "the wall did not hold: nothing is written");
    const bool control = qgetenv(CONTROL_VARIABLE) == "1";

    handlerBefore = qInstallMessageHandler(countingHandler);
    bool earlyInFileBeforeTeardown = false;
    bool lateInFileBeforeTeardown = true;
    {
        static int argc = 1;
        static char name[] = "SettingSaveBeforeTeardownTests";
        static char* argv[] = { name, nullptr };
        QCoreApplication application(argc, argv);   // starts the settings thread, adds the save at Qt's teardown

        Setting::Handle<QString> early { EARLY_KEY, QString() };
        early.set(EARLY_VALUE);
        if (!control) {
            Setting::saveBeforeQtTeardown();
            Setting::saveBeforeQtTeardown();   // a second call: no second stop of the thread, no warning
        }
        earlyInFileBeforeTeardown = fileBytes().contains(EARLY_VALUE.toUtf8());

        // set after the early save, as the handles that end after ~Application's body
        Setting::Handle<QString> late { LATE_KEY, QString() };
        late.set(LATE_VALUE);
        lateInFileBeforeTeardown = fileBytes().contains(LATE_VALUE.toUtf8());
    }   // the application object goes: Qt runs the post routine
    qInstallMessageHandler(handlerBefore);

    // the early value is in the file while the application object still exists (the control fails here)
    QVERIFY2(earlyInFileBeforeTeardown, "the value set before the early save was not in the file before Qt's teardown");
    // the late value waits (the save timer is 5 s) and is written by the save at Qt's teardown
    QVERIFY(!lateInFileBeforeTeardown);
    const QByteArray after = fileBytes();
    QVERIFY(after.contains(EARLY_VALUE.toUtf8()));
    QVERIFY2(after.contains(LATE_VALUE.toUtf8()), "the value set after the early save was not written at Qt's teardown");
    QCOMPARE(stoppedLines, 1);
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(" | ")));
}
