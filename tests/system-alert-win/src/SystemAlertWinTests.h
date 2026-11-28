//
//  SystemAlertWinTests.h
//  tests/system-alert-win/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SystemAlertWinTests_h
#define hifi_SystemAlertWinTests_h

#include <QtCore/QObject>

class SystemAlertWinTests : public QObject {
    Q_OBJECT
private slots:
    void testTheWordsArriveAsGiven();
    void testOnlyAnAnswerIsAnAnswer();
    void testRefusedTextsAreNeverShown_data();
    void testRefusedTextsAreNeverShown();
    void testRefusedWaitsAreNeverShown_data();
    void testRefusedWaitsAreNeverShown();
    void testNoDisplayIsNoBox();
};

#endif // hifi_SystemAlertWinTests_h
