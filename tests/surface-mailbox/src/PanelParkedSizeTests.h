//
//  PanelParkedSizeTests.h
//  tests/surface-mailbox/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PanelParkedSizeTests_h
#define hifi_PanelParkedSizeTests_h

#include <QtCore/QObject>

class PanelParkedSizeTests : public QObject {
    Q_OBJECT
private slots:
    void testWorkingPanel();
    void testFailedForLife();
    void testParkedUntilTheSizeChanges();
    void testNewSizeTriedOnce();
    void testSizeAwayAndBackInOneTurn_data();
    void testSizeAwayAndBackInOneTurn();
    void testSizeMovesAfterTheCountIsRead();
    void testMadeAfterParked();
};

#endif // hifi_PanelParkedSizeTests_h
