//
//  LogMillisecondsOnTests.h
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LogMillisecondsOnTests_h
#define hifi_LogMillisecondsOnTests_h

#include <QtCore/QObject>

// DARKRIDE_LOG_MILLISECONDS=1: every log line's time carries milliseconds, read once at the handler's first use.
// Its own program: the log handler is made once per process.
class LogMillisecondsOnTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testLineTime();
    void testReadOnce();
};

#endif // hifi_LogMillisecondsOnTests_h
