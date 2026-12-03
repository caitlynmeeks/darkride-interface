//
//  FloatingPanelOrderTests.h
//  tests/floating-panel-order/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_FloatingPanelOrderTests_h
#define hifi_FloatingPanelOrderTests_h

#include <QtCore/QObject>

class FloatingPanelOrderTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();

    // one floating panel used, then the main window made active (as a click on the bar does): the panel is in front
    // although it isn't the active window
    void testThePanelStaysInFrontWhenTheBarIsClicked();
    // two floating panels, A then B used: B in front, A not (A's button brings it forward first)
    void testTheLastPanelUsedIsInFront();
    // then B closed: A in front again
    void testClosingThePanelInFrontUncoversTheOneBehind();
    // a panel opened (by a script, say) while another was in front: the new one is in front
    void testAPanelOpenedLastIsInFront();
    // the panel in front docked: it's no longer counted, and the floating panel behind it is in front again
    void testADockedPanelIsNotCounted();
    // the panel's page is a window of its own inside the panel (as the app's panels on Qt 6): that window made active
    // counts for its panel
    void testThePagesOwnWindowCountsForItsPanel();
    // with a style that shares activation, Qt tells every floating panel it's active when the main window is: that
    // changes nothing about which panel is in front
    void testSharedActivationChangesNothing();
};

#endif  // hifi_FloatingPanelOrderTests_h
