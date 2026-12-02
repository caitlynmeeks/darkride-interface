//
//  HeldButtonsTests.h
//  tests/held-buttons/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_HeldButtonsTests_h
#define hifi_HeldButtonsTests_h

#include <QtCore/QObject>

class HeldButtonsTests : public QObject {
    Q_OBJECT
private slots:
    void testLosingTheFront();
    void testComingBack();
    void testEveryButton();
    void testAStaleReportedButtonDoesNotKeepIt();
    void testStayingKeepsADrag();
    void testNothingHeld();
};

#endif // hifi_HeldButtonsTests_h
