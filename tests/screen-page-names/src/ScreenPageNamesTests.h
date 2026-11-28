//
//  ScreenPageNamesTests.h
//  tests/screen-page-names/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ScreenPageNamesTests_h
#define hifi_ScreenPageNamesTests_h

#include <QtTest/QtTest>

class ScreenPageNamesTests : public QObject {
    Q_OBJECT
private slots:
    void testAPageNameIsOnlyOneOfTheAppsOwn();
    void testAWorldsTabletPageIsSaidAsAWorlds();
    void testAWorldsDialogOverTheMiddleIsSaidAsAWorlds();
    void testPanelsSetsTheSlotFromTheseDecisions();
    void testTheSlotHasTheProperties();
};

#endif // hifi_ScreenPageNamesTests_h
