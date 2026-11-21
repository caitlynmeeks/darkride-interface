//
//  LogMillisecondsOnTests.cpp
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LogMillisecondsOnTests.h"

#include <QtCore/QRegularExpression>
#include <QtTest/QtTest>

#include <LogHandler.h>

QTEST_APPLESS_MAIN(LogMillisecondsOnTests)

namespace {
const QRegularExpression WITH_MILLISECONDS("^\\[\\d\\d/\\d\\d \\d\\d:\\d\\d:\\d\\d\\.\\d\\d\\d\\] \\[INFO\\] ");
}

void LogMillisecondsOnTests::initTestCase() {
    // before the process's first log line
    qputenv("DARKRIDE_LOG_MILLISECONDS", "1");
}

void LogMillisecondsOnTests::testLineTime() {
    const QString line = LogHandler::getInstance().printMessage(LogInfo, QMessageLogContext(), "probe");
    QVERIFY2(WITH_MILLISECONDS.match(line).hasMatch(), qPrintable(line));
}

void LogMillisecondsOnTests::testReadOnce() {
    qunsetenv("DARKRIDE_LOG_MILLISECONDS");
    const QString line = LogHandler::getInstance().printMessage(LogInfo, QMessageLogContext(), "probe again");
    QVERIFY2(WITH_MILLISECONDS.match(line).hasMatch(), qPrintable(line));
}
