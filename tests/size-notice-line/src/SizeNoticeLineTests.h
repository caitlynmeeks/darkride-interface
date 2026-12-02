//
//  SizeNoticeLineTests.h
//  tests/size-notice-line/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SizeNoticeLineTests_h
#define hifi_SizeNoticeLineTests_h

#include <QtCore/QObject>

class SizeNoticeLineTests : public QObject {
    Q_OBJECT
private slots:
    void testWorldScriptSaysNothing();
    void testPropertySentenceAsGiven();
    void testWornItemLines();
    void testKeys();
    void testParentLoopLines();
};

#endif // hifi_SizeNoticeLineTests_h
