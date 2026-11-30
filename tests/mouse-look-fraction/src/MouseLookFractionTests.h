//
//  MouseLookFractionTests.h
//  tests/mouse-look-fraction/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_MouseLookFractionTests_h
#define hifi_MouseLookFractionTests_h

#include <QtCore/QObject>

class MouseLookFractionTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    // a move of part of a point comes out as that part, on each axis and in each direction
    void testPartPointMoves();
    // many small moves add up to the same travel as one whole move: the look turns as far as before
    void testSmallMovesAddUp();
    // the cursor's own position keeps its fraction too
    void testCursorPosition();
};

#endif // hifi_MouseLookFractionTests_h
