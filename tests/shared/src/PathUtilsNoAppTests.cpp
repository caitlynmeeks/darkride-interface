//
//  PathUtilsNoAppTests.cpp
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PathUtilsNoAppTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <PathUtils.h>
#include <RunningMarker.h>

// no application object in this test, as in main() before the Application is made
QTEST_APPLESS_MAIN(PathUtilsNoAppTests)

void PathUtilsNoAppTests::testNoApplicationObject() {
    QVERIFY(!QCoreApplication::instance());
    QVERIFY(PathUtils::getAppLocalDataPath().endsWith("/"));
}

// with no override and no TIVOLI_APP_DATA_DIR the path is the one Qt names, as before
void PathUtilsNoAppTests::testDefaultPathUnchanged() {
    if (qEnvironmentVariableIsSet("TIVOLI_APP_DATA_DIR")) {
        QSKIP("TIVOLI_APP_DATA_DIR is set for this run");
    }
    QCOMPARE(PathUtils::getAppLocalDataPath(),
             QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/");
    RunningMarker marker("PathUtilsNoAppTests.running");
    QCOMPARE(marker.getFilePath(), QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
                                       "/PathUtilsNoAppTests.running");
}

void PathUtilsNoAppTests::testOverrideNamedAtStart() {
    const QString dir = QDir::tempPath() + "/pathutils-noapp-cache";
    PathUtils::setAppLocalDataPathOverride(dir);
    QCOMPARE(PathUtils::getAppLocalDataPath(), dir + "/");
    PathUtils::setAppLocalDataPathOverride(dir + "/");
    QCOMPARE(PathUtils::getAppLocalDataPath(), dir + "/");
    PathUtils::setAppLocalDataPathOverride(QString());
    QVERIFY(PathUtils::getAppLocalDataPath() != dir + "/");
}

// the marker is written and removed in the run's own folder
void PathUtilsNoAppTests::testRunningMarkerFollowsOverride() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    PathUtils::setAppLocalDataPathOverride(dir.path());
    {
        RunningMarker marker("PathUtilsNoAppTests.running");
        QCOMPARE(marker.getFilePath(), dir.path() + "/PathUtilsNoAppTests.running");
        QVERIFY(!marker.fileExists());
        marker.writeRunningMarkerFile();
        QVERIFY(QFile::exists(dir.path() + "/PathUtilsNoAppTests.running"));
    }
    QVERIFY(!QFile::exists(dir.path() + "/PathUtilsNoAppTests.running"));
    PathUtils::setAppLocalDataPathOverride(QString());
}
