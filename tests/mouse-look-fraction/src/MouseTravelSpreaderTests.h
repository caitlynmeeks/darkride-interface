//
//  MouseTravelSpreaderTests.h
//  tests/mouse-look-fraction/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MouseTravelSpreaderTests_h
#define hifi_MouseTravelSpreaderTests_h

#include <QtCore/QObject>

// The look's travel spread in time by the mouse's raw counts (libraries/input-plugins MouseTravelSpreader), on a
// made-up mouse, cursor and frame clock: no window, no Windows, no GPU.
class MouseTravelSpreaderTests : public QObject {
    Q_OBJECT
private slots:
    // a slow glide: travel every frame instead of a whole point every ~33 ms, never more than a point from the cursor,
    // and nothing more once the hand stops (no turn back)
    void testSlowGlide_data();
    void testSlowGlide();
    // no counts: the cursor's travel exactly, as before
    void testNoCounts();
    // pointer acceleration changes mid-glide: still within a point, and the ratio follows
    void testAccelerationChange();
    // the cursor stops at the screen's edge while the counts go on: the look stops too
    void testScreenEdge();
    // a cursor jump is handed on in the same frame
    void testCursorJump();
    // a change of direction on one axis; the other axis is untouched
    void testReversalAndAxes();
    // a control: with the bound taken away, the screen edge row fails (so the row can fail)
    void testControlWithoutBound();
    // a new hold keeps the learned ratio and starts what is owed over
    void testStartKeepsRatio();
};

#endif // hifi_MouseTravelSpreaderTests_h
