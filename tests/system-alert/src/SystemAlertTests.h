//
//  SystemAlertTests.h
//  tests/system-alert/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_SystemAlertTests_h
#define hifi_SystemAlertTests_h

#include <QtCore/QObject>

class SystemAlertTests : public QObject {
    Q_OBJECT
private slots:
    void testTheWordsArriveAsGiven();
    void testOnlyAPressIsAnAnswer();
    void testRefusedTextsAreNeverShown_data();
    void testRefusedTextsAreNeverShown();
    void testRefusedWaitsAreNeverShown_data();
    void testRefusedWaitsAreNeverShown();
    void testNoDisplayIsNoAlert();
};

#endif // hifi_SystemAlertTests_h
