//
//  WornNoticeLineTests.h
//  tests/worn-notice-line/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WornNoticeLineTests_h
#define hifi_WornNoticeLineTests_h

#include <QtCore/QObject>

class WornNoticeLineTests : public QObject {
    Q_OBJECT
private slots:
    void testLimitsAsWritten();
    void testWearLines();
    void testParentLines();
    void testSeveralWorn();
    void testFixedWordsOnly();
};

#endif // hifi_WornNoticeLineTests_h
