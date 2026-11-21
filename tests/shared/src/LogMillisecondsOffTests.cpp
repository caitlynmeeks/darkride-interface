//
//  LogMillisecondsOffTests.cpp
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LogMillisecondsOffTests.h"

#include <QtCore/QRegularExpression>
#include <QtTest/QtTest>

#include <LogHandler.h>

QTEST_APPLESS_MAIN(LogMillisecondsOffTests)

namespace {
const QRegularExpression WHOLE_SECONDS("^\\[\\d\\d/\\d\\d \\d\\d:\\d\\d:\\d\\d\\] \\[INFO\\] ");
}

void LogMillisecondsOffTests::initTestCase() {
    // before the process's first log line
    qunsetenv("DARKRIDE_LOG_MILLISECONDS");
}

void LogMillisecondsOffTests::testLineTime() {
    const QString line = LogHandler::getInstance().printMessage(LogInfo, QMessageLogContext(), "probe");
    QVERIFY2(WHOLE_SECONDS.match(line).hasMatch(), qPrintable(line));
}

void LogMillisecondsOffTests::testReadOnce() {
    qputenv("DARKRIDE_LOG_MILLISECONDS", "1");
    const QString line = LogHandler::getInstance().printMessage(LogInfo, QMessageLogContext(), "probe again");
    QVERIFY2(WHOLE_SECONDS.match(line).hasMatch(), qPrintable(line));
}
