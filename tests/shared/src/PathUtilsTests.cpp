//
//  Created by Bradley Austin Davis on 2017/11/08
//  Copyright 2013-2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//


#include "PathUtilsTests.h"

#include <QtTest/QtTest>

#include <PathUtils.h>
#include <shared/GlobalAppProperties.h>

QTEST_MAIN(PathUtilsTests)

void PathUtilsTests::testPathUtils() {
    QString result = PathUtils::qmlBaseUrl();
    QVERIFY(result.startsWith("qrc:///"));
    QVERIFY(result.endsWith("/"));
}

// --cache <dir> (the app local data path's override) ends in "/" like the default path, so a folder name appended
// straight on lands inside the cache folder, not beside it; a given trailing slash isn't doubled (release, 2026-11-14)
void PathUtilsTests::testOverriddenLocalDataPathEndsInSlash() {
    const QString dir = QDir::tempPath() + "/pathutils-test-cache";
    qApp->setProperty(hifi::properties::APP_LOCAL_DATA_PATH, dir);
    QCOMPARE(PathUtils::getAppLocalDataPath(), dir + "/");
    QCOMPARE(PathUtils::getAppLocalDataPath() + "avatar-pictures/", dir + "/avatar-pictures/");
    qApp->setProperty(hifi::properties::APP_LOCAL_DATA_PATH, dir + "/");
    QCOMPARE(PathUtils::getAppLocalDataPath(), dir + "/");
    qApp->setProperty(hifi::properties::APP_LOCAL_DATA_PATH, QVariant());
    QVERIFY(PathUtils::getAppLocalDataPath().endsWith("/"));
}

