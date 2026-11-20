//
//  PathUtilsEnvTests.cpp
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "PathUtilsEnvTests.h"

#include <QtCore/QDir>
#include <QtTest/QtTest>

#include <PathUtils.h>
#include <RunningMarker.h>

QTEST_APPLESS_MAIN(PathUtilsEnvTests)

void PathUtilsEnvTests::initTestCase() {
    // before the first PathUtils call of the process
    _dir = QDir::tempPath() + "/pathutils-env-data";
    qputenv("TIVOLI_APP_DATA_DIR", _dir.toLocal8Bit());
}

void PathUtilsEnvTests::testLocalDataPathUnderEnv() {
    QCOMPARE(PathUtils::getAppLocalDataPath(), _dir + "/");
    QCOMPARE(PathUtils::getAppDataPath(), _dir + "/");
}

void PathUtilsEnvTests::testRunningMarkerUnderEnv() {
    RunningMarker marker("PathUtilsEnvTests.running");
    QCOMPARE(marker.getFilePath(), _dir + "/PathUtilsEnvTests.running");
}

void PathUtilsEnvTests::testOverrideBeatsEnv() {
    const QString cache = QDir::tempPath() + "/pathutils-env-cache";
    PathUtils::setAppLocalDataPathOverride(cache);
    QCOMPARE(PathUtils::getAppLocalDataPath(), cache + "/");
    PathUtils::setAppLocalDataPathOverride(QString());
    QCOMPARE(PathUtils::getAppLocalDataPath(), _dir + "/");
}
