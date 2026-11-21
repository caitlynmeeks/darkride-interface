//
//  LogMillisecondsOffTests.h
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_LogMillisecondsOffTests_h
#define hifi_LogMillisecondsOffTests_h

#include <QtCore/QObject>

// DARKRIDE_LOG_MILLISECONDS unset: the log line's time is today's format, whole seconds.
// Its own program: the log handler is made once per process.
class LogMillisecondsOffTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testLineTime();
    void testReadOnce();
};

#endif // hifi_LogMillisecondsOffTests_h
