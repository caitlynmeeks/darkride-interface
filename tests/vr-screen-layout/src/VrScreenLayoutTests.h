//
//  VrScreenLayoutTests.h
//  tests/vr-screen-layout/src
//
//  Where the VR screen's pieces go (interface/src/ui/VrScreenLayout.h): each side panel hangs on the middle panel's
//  edge, the gap from it, and faces the head from its own middle, so a narrow panel's inner edge never stands nearer
//  than the middle's edge (Caity's finding in the headset, 11-25).
//
//  Created by vr on 2026-11-26.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_VrScreenLayoutTests_h
#define hifi_VrScreenLayoutTests_h

#include <QtTest/QtTest>

class VrScreenLayoutTests : public QObject {
    Q_OBJECT
private slots:
    void testTheFirstPose();
    void testMiddleStraightAhead();
    void testSidePanelsHangOnTheMiddlesEdge_data() { sidePanelRows(); }
    void testSidePanelsHangOnTheMiddlesEdge();
    void testSidePanelsFaceTheHead_data() { sidePanelRows(); }
    void testSidePanelsFaceTheHead();
    void testNothingOverlapsTheMiddle_data() { sidePanelRows(); }
    void testNothingOverlapsTheMiddle();
    void testTopsLineUp_data() { sidePanelRows(); }
    void testTopsLineUp();
    void testFoldedRightMovesNothing();
    void testStillHandSendsNothing_data();
    void testStillHandSendsNothing();
    void testLaserFindsEachPiece();
    void testLaserOnTheBarIsTheBar();
    void testNearerPieceWins();
    void testMarginOnlyAndMisses();
    void testWhenADragScrolls_data();
    void testWhenADragScrolls();
    void testStickScrollSpeed_data();
    void testStickScrollSpeed();
    void testRiderSeatChange_data();
    void testRiderSeatChange();

private:
    // the screens the rows are run on: side panels narrow and wide, at the first, middle and both far distances
    static void sidePanelRows();
};

#endif // hifi_VrScreenLayoutTests_h
