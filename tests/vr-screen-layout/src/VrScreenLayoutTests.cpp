//
//  VrScreenLayoutTests.cpp
//  tests/vr-screen-layout/src
//
//  Created by vr on 2026-11-26.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VrScreenLayoutTests.h"

#include <QtTest/QtTest>

#include <VrScreenLayout.h>

QTEST_GUILESS_MAIN(VrScreenLayoutTests)

using namespace vrscreen;

namespace {

const glm::vec2 MIDDLE_PIXELS { 760.0f, 720.0f };   // the middle slot's layout size (Panels::screenSlotSize)
const float METRES = 0.001f;                        // a millimetre: what the rows allow
const float DEGREES = 0.1f;

Arrangement arrangementFor(float leftWidth, float rightWidth, float rightHeight, float distance) {
    SlotPixels pixels;
    pixels.left = glm::vec2(leftWidth, MIDDLE_PIXELS.y);
    pixels.middle = MIDDLE_PIXELS;
    pixels.right = glm::vec2(rightWidth, rightHeight);
    return arrange(pixels, DEFAULT_DEGREES_PER_PIXEL, distance);
}

Arrangement rowArrangement() {
    QFETCH(float, leftWidth);
    QFETCH(float, rightWidth);
    QFETCH(float, rightHeight);
    QFETCH(float, distance);
    return arrangementFor(leftWidth, rightWidth, rightHeight, distance);
}

// side: +1 the left panel, -1 the right. Its inner edge (the one toward the middle), at its own middle's height
glm::vec3 innerEdge(const Pose& pose, float side) {
    return pose.position + pose.rotation * glm::vec3(side * pose.size.x * 0.5f, 0.0f, 0.0f);
}

// the middle panel's edge on that side
glm::vec3 middleEdge(const Pose& middle, float side) {
    return middle.position + glm::vec3(-side * middle.size.x * 0.5f, 0.0f, 0.0f);
}

float flatDistance(const glm::vec3& a, const glm::vec3& b) {
    return glm::length(glm::vec2(a.x - b.x, a.z - b.z));
}

// the screen's pieces in VrScreen's order (Left, Middle, Right, Bar), all there, and what a laser from the head through a
// point on one of them points at
enum { LEFT = 0, MIDDLE, RIGHT, BAR, COUNT };
const float POINT_MARGIN = 0.02f;   // VrScreen.cpp's

int pointedFromHead(const Arrangement& arrangement, const glm::vec3& through, RayHit& hit, bool rightThere = true) {
    const Pose pieces[COUNT] = { arrangement.left, arrangement.middle, arrangement.right, arrangement.bar };
    const bool there[COUNT] = { true, true, rightThere, true };
    return pointedAmong(pieces, there, COUNT, glm::vec3(0.0f), glm::normalize(through), POINT_MARGIN, hit);
}

// a point on a piece: across and up from its middle, in its own widths and heights
glm::vec3 onPiece(const Pose& pose, float across, float up) {
    return pose.position + pose.rotation * glm::vec3(across * pose.size.x, up * pose.size.y, 0.0f);
}

}   // namespace

void VrScreenLayoutTests::sidePanelRows() {
    QTest::addColumn<float>("leftWidth");
    QTest::addColumn<float>("rightWidth");
    QTest::addColumn<float>("rightHeight");
    QTest::addColumn<float>("distance");
    QTest::newRow("People 320, Radio 320 x 720, first show") << 320.0f << 320.0f << 720.0f << DEFAULT_DISTANCE;
    QTest::newRow("People 560, a 640 x 640 panel") << 560.0f << 640.0f << 640.0f << DISTANCE;
    QTest::newRow("narrow, pulled in") << 320.0f << 320.0f << 720.0f << MIN_DISTANCE;
    QTest::newRow("narrow, pushed away") << 320.0f << 320.0f << 720.0f << MAX_DISTANCE;
    QTest::newRow("as wide as the middle") << 760.0f << 760.0f << 720.0f << DISTANCE;
}

void VrScreenLayoutTests::testTheFirstPose() {
    // the "restaurant menu": low and tilted toward you, a little nearer than the arc's own distance (Caity, 11-25)
    QCOMPARE(DEFAULT_PITCH_DEGREES, -22.0f);
    QCOMPARE(DEFAULT_DISTANCE, 1.15f);
    QVERIFY(DEFAULT_DISTANCE >= MIN_DISTANCE && DEFAULT_DISTANCE <= MAX_DISTANCE);
    QVERIFY(DEFAULT_PITCH_DEGREES >= MIN_PITCH_DEGREES && DEFAULT_PITCH_DEGREES <= MAX_PITCH_DEGREES);
    QVERIFY(!isParked(DEFAULT_PITCH_DEGREES));
}

void VrScreenLayoutTests::testMiddleStraightAhead() {
    const Arrangement arrangement = arrangementFor(320.0f, 320.0f, 720.0f, DEFAULT_DISTANCE);
    QVERIFY(std::fabs(arrangement.middle.position.x) < METRES);
    QVERIFY(std::fabs(arrangement.middle.position.z + DEFAULT_DISTANCE) < METRES);
    QVERIFY(std::fabs(yawOf(arrangement.middle.rotation * glm::vec3(0.0f, 0.0f, -1.0f))) < DEGREES);
}

void VrScreenLayoutTests::testSidePanelsHangOnTheMiddlesEdge() {
    const Arrangement arrangement = rowArrangement();
    const float gap = metresForDegrees(GAP_DEGREES);
    QVERIFY2(std::fabs(flatDistance(innerEdge(arrangement.left, 1.0f), middleEdge(arrangement.middle, 1.0f)) - gap) < METRES,
             "the left panel's inner edge is the gap from the middle's edge");
    QVERIFY2(std::fabs(flatDistance(innerEdge(arrangement.right, -1.0f), middleEdge(arrangement.middle, -1.0f)) - gap) < METRES,
             "the right panel's inner edge is the gap from the middle's edge");
}

void VrScreenLayoutTests::testSidePanelsFaceTheHead() {
    const Arrangement arrangement = rowArrangement();
    for (const Pose* pose : { &arrangement.left, &arrangement.right }) {
        // its face (local +Z) points back at the head, which is the origin, from its own middle
        const glm::vec3 face = pose->rotation * glm::vec3(0.0f, 0.0f, 1.0f);
        const float faceYaw = glm::degrees(std::atan2(face.x, face.z));
        const float toHeadYaw = glm::degrees(std::atan2(-pose->position.x, -pose->position.z));
        QVERIFY2(std::fabs(yawDifference(faceYaw, toHeadYaw)) < DEGREES,
                 qPrintable(QString("faces %1 degrees off the head").arg(yawDifference(faceYaw, toHeadYaw))));
    }
}

void VrScreenLayoutTests::testNothingOverlapsTheMiddle() {
    const Arrangement arrangement = rowArrangement();
    const float gap = metresForDegrees(GAP_DEGREES);
    const glm::vec3 left = innerEdge(arrangement.left, 1.0f);
    const glm::vec3 right = innerEdge(arrangement.right, -1.0f);
    // beside the middle, never in front of it
    QVERIFY(left.x <= middleEdge(arrangement.middle, 1.0f).x + METRES);
    QVERIFY(right.x >= middleEdge(arrangement.middle, -1.0f).x - METRES);
    // and no nearer than the middle's edge by more than the gap (the "pulled forward" panel)
    const float middleDepth = arrangement.middle.position.z;
    QVERIFY(left.z - middleDepth <= gap + METRES);
    QVERIFY(right.z - middleDepth <= gap + METRES);
}

void VrScreenLayoutTests::testTopsLineUp() {
    const Arrangement arrangement = rowArrangement();
    const float top = arrangement.middle.position.y + arrangement.middle.size.y * 0.5f;
    QVERIFY(std::fabs(arrangement.left.position.y + arrangement.left.size.y * 0.5f - top) < METRES);
    QVERIFY(std::fabs(arrangement.right.position.y + arrangement.right.size.y * 0.5f - top) < METRES);
}

void VrScreenLayoutTests::testFoldedRightMovesNothing() {
    // the radio turned off folds the right panel away: the middle and the left stay where they were
    const Arrangement open = arrangementFor(320.0f, 320.0f, 720.0f, DEFAULT_DISTANCE);
    const Arrangement folded = arrangementFor(320.0f, 0.0f, 0.0f, DEFAULT_DISTANCE);
    QVERIFY(glm::length(open.middle.position - folded.middle.position) < METRES);
    QVERIFY(glm::length(open.left.position - folded.left.position) < METRES);
    QVERIFY(glm::length(open.bar.position - folded.bar.position) < METRES);
}

void VrScreenLayoutTests::testStillHandSendsNothing_data() {
    // where the screen is now (yaw, pitch, distance) against where its pieces were last sent, and whether to send again
    QTest::addColumn<float>("yaw");
    QTest::addColumn<float>("pitch");
    QTest::addColumn<float>("distance");
    QTest::addColumn<float>("sentYaw");
    QTest::addColumn<float>("sentPitch");
    QTest::addColumn<float>("sentDistance");
    QTest::addColumn<bool>("send");
    // a step is RESEND_DEGREES or RESEND_METRES; the rows sit well clear of it either side (floats can't say exactly)
    const float d = DEFAULT_DISTANCE, p = DEFAULT_PITCH_DEGREES;
    const float step = RESEND_DEGREES * 1.5f, under = RESEND_DEGREES * 0.5f;
    const float push = RESEND_METRES * 1.5f, little = RESEND_METRES * 0.5f;
    QTest::newRow("held still") << 10.0f << p << d << 10.0f << p << d << false;
    QTest::newRow("a twitch's last ease, under a step") << 10.0f + under << p + under << d + little << 10.0f << p << d << false;
    QTest::newRow("turned a step") << 10.0f + step << p << d << 10.0f << p << d << true;
    QTest::newRow("turned a step the other way") << 10.0f - step << p << d << 10.0f << p << d << true;
    QTest::newRow("tilted a step") << 10.0f << p - step << d << 10.0f << p << d << true;
    QTest::newRow("pushed a step") << 10.0f << p << d + push << 10.0f << p << d << true;
    QTest::newRow("pulled a step") << 10.0f << p << d - push << 10.0f << p << d << true;
    QTest::newRow("still, behind you (yaw wraps)") << 180.0f - under * 0.5f << p << d << -180.0f + under * 0.5f << p << d << false;
    QTest::newRow("turned a step, behind you") << 180.0f - step * 0.5f << p << d << -180.0f + step * 0.5f << p << d << true;
    QTest::newRow("still, yaw counted past a turn") << 370.0f << p << d << 10.0f << p << d << false;
}

void VrScreenLayoutTests::testStillHandSendsNothing() {
    QFETCH(float, yaw);
    QFETCH(float, pitch);
    QFETCH(float, distance);
    QFETCH(float, sentYaw);
    QFETCH(float, sentPitch);
    QFETCH(float, sentDistance);
    QFETCH(bool, send);
    QCOMPARE(movedSinceSent(yaw, pitch, distance, sentYaw, sentPitch, sentDistance), send);
}

void VrScreenLayoutTests::testLaserFindsEachPiece() {
    const Arrangement arrangement = arrangementFor(320.0f, 320.0f, 720.0f, DEFAULT_DISTANCE);
    RayHit hit;
    QCOMPARE(pointedFromHead(arrangement, arrangement.middle.position, hit), (int)MIDDLE);
    QVERIFY(hit.inside);
    QVERIFY(glm::length(hit.spot) < 0.001f);
    QCOMPARE(pointedFromHead(arrangement, arrangement.left.position, hit), (int)LEFT);
    QCOMPARE(pointedFromHead(arrangement, arrangement.right.position, hit), (int)RIGHT);
    QCOMPARE(pointedFromHead(arrangement, arrangement.bar.position, hit), (int)BAR);
    // the spot: across to the right and up, as seen from the front (where a scroll or a click lands)
    QCOMPARE(pointedFromHead(arrangement, onPiece(arrangement.middle, 0.4f, 0.3f), hit), (int)MIDDLE);
    QVERIFY(std::fabs(hit.spot.x - 0.4f) < 0.001f && std::fabs(hit.spot.y - 0.3f) < 0.001f);
    QCOMPARE(pointedFromHead(arrangement, onPiece(arrangement.left, -0.45f, -0.45f), hit), (int)LEFT);
    QVERIFY(std::fabs(hit.spot.x + 0.45f) < 0.001f && std::fabs(hit.spot.y + 0.45f) < 0.001f);
    // the radio off: its piece isn't there, and nothing is where it was
    QCOMPARE(pointedFromHead(arrangement, arrangement.right.position, hit, false), -1);
}

void VrScreenLayoutTests::testLaserOnTheBarIsTheBar() {
    // the bar's top is within the margin under the middle panel; the bar is what the laser is on (first in order, the
    // middle won: a grip there was the middle's, and a scroll would have gone to the page)
    const Arrangement arrangement = arrangementFor(320.0f, 320.0f, 720.0f, DEFAULT_DISTANCE);
    RayHit hit;
    QCOMPARE(pointedFromHead(arrangement, onPiece(arrangement.bar, 0.0f, 0.45f), hit), (int)BAR);
    QVERIFY(hit.inside);
    // and just under the middle panel's bottom edge, above the bar: the middle's margin
    const glm::vec3 underMiddle = arrangement.middle.position -
        glm::vec3(0.0f, arrangement.middle.size.y * 0.5f + 0.003f, 0.0f);
    QCOMPARE(pointedFromHead(arrangement, underMiddle, hit), (int)MIDDLE);
    QVERIFY(!hit.inside);
}

void VrScreenLayoutTests::testNearerPieceWins() {
    // a small piece in front of a big one (the keyboard over the middle panel's lower edge, branch 3): the small one, in
    // either order
    Pose back, front;
    back.position = glm::vec3(0.0f, 0.0f, -1.2f);
    back.size = glm::vec2(1.0f, 1.0f);
    front.position = glm::vec3(0.0f, 0.0f, -0.6f);
    front.size = glm::vec2(0.2f, 0.2f);
    const bool there[2] = { true, true };
    const glm::vec3 ahead(0.0f, 0.0f, -1.0f);
    RayHit hit;
    const Pose backFirst[2] = { back, front };
    QCOMPARE(pointedAmong(backFirst, there, 2, glm::vec3(0.0f), ahead, POINT_MARGIN, hit), 1);
    QVERIFY(std::fabs(hit.along - 0.6f) < 0.001f);
    const Pose frontFirst[2] = { front, back };
    QCOMPARE(pointedAmong(frontFirst, there, 2, glm::vec3(0.0f), ahead, POINT_MARGIN, hit), 0);
    // just past the small one's edge, in its margin, the laser is on the big one behind it
    const glm::vec3 pastFront = glm::normalize(glm::vec3(0.11f, 0.0f, -0.6f));
    QCOMPARE(pointedAmong(backFirst, there, 2, glm::vec3(0.0f), pastFront, POINT_MARGIN, hit), 0);
    QVERIFY(hit.inside);
}

void VrScreenLayoutTests::testMarginOnlyAndMisses() {
    Pose piece;
    piece.position = glm::vec3(0.0f, 0.0f, -1.0f);
    piece.size = glm::vec2(0.4f, 0.3f);
    RayHit hit;
    // just past the right edge, within the margin: still the piece, not inside, spot past 0.5
    QVERIFY(rayHit(piece, glm::vec3(0.0f), glm::normalize(glm::vec3(0.21f, 0.0f, -1.0f)), POINT_MARGIN, hit));
    QVERIFY(!hit.inside);
    QVERIFY(hit.spot.x > 0.5f);
    // past the margin, behind the hand, edge on, or a piece folded to nothing: no
    QVERIFY(!rayHit(piece, glm::vec3(0.0f), glm::normalize(glm::vec3(0.23f, 0.0f, -1.0f)), POINT_MARGIN, hit));
    QVERIFY(!rayHit(piece, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 1.0f), POINT_MARGIN, hit));
    QVERIFY(!rayHit(piece, glm::vec3(0.0f), glm::vec3(1.0f, 0.0f, 0.0f), POINT_MARGIN, hit));
    Pose folded = piece;
    folded.size = glm::vec2(0.0f);
    QVERIFY(!rayHit(folded, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f), POINT_MARGIN, hit));
}

void VrScreenLayoutTests::testWhenADragScrolls_data() {
    // a press's move on a page, in its pixels (y down), and whether it's a scroll
    QTest::addColumn<float>("dx");
    QTest::addColumn<float>("dy");
    QTest::addColumn<bool>("scrolls");
    const float d = (float)SCREEN_DRAG_DISTANCE;
    QTest::newRow("still") << 0.0f << 0.0f << false;
    QTest::newRow("a trigger's pull, under the drag distance") << 6.0f << 30.0f << false;
    QTest::newRow("at the drag distance, not past it") << 0.0f << d << false;
    QTest::newRow("down past it") << 0.0f << d + 1.0f << true;
    QTest::newRow("up past it") << 0.0f << -(d + 1.0f) << true;
    QTest::newRow("down and a little sideways") << 25.0f << 60.0f << true;
    QTest::newRow("as much sideways as half the way down") << 30.0f << 60.0f << true;
    QTest::newRow("a slider's drag with a wobble") << 120.0f << 45.0f << false;
    QTest::newRow("diagonal") << 50.0f << 60.0f << false;
    QTest::newRow("only sideways") << 200.0f << 0.0f << false;
    QVERIFY(SCREEN_DRAG_DISTANCE == 40);   // Qt's while the screen is up (V7), the same number
}

void VrScreenLayoutTests::testStickScrollSpeed_data() {
    // the stick (-1 pushed up, 1 pulled down) and the page's pixels a second (positive shows what's above)
    QTest::addColumn<float>("stick");
    QTest::addColumn<float>("pixelsPerSecond");
    QTest::newRow("at rest") << 0.0f << 0.0f;
    QTest::newRow("a resting stick's drift") << 0.15f << 0.0f;
    QTest::newRow("at the dead zone's edge") << -STICK_DEAD_ZONE << 0.0f;
    QTest::newRow("pushed all the way up") << -1.0f << STICK_PIXELS_PER_SECOND;
    QTest::newRow("pulled all the way down") << 1.0f << -STICK_PIXELS_PER_SECOND;
    // (0.6 - 0.2) / 0.8 = 0.5, to the power 1.5: 0.354
    QTest::newRow("pushed up a little over half") << -0.6f << 0.35355339f * STICK_PIXELS_PER_SECOND;
    QTest::newRow("past the end (a stick reads 1.02)") << -1.02f << STICK_PIXELS_PER_SECOND;
}

void VrScreenLayoutTests::testStickScrollSpeed() {
    QFETCH(float, stick);
    QFETCH(float, pixelsPerSecond);
    QVERIFY2(std::fabs(stickScrollSpeed(stick) - pixelsPerSecond) < 0.5f,
             qPrintable(QString("%1 px/s, wanted %2").arg(stickScrollSpeed(stick)).arg(pixelsPerSecond)));
}

void VrScreenLayoutTests::testWhenADragScrolls() {
    QFETCH(float, dx);
    QFETCH(float, dy);
    QFETCH(bool, scrolls);
    QCOMPARE(isScrollDrag(dx, dy), scrolls);
}

void VrScreenLayoutTests::testRiderSeatChange_data() {
    // the seat the stick scroll came on with (a), the seat at a later tick (b), and whether the scroll turns off (#368;
    // physics' rule: any change of seat turns it off, a change of parent included)
    QTest::addColumn<bool>("seatedA");
    QTest::addColumn<bool>("walkingOffA");
    QTest::addColumn<QUuid>("parentA");
    QTest::addColumn<bool>("seatedB");
    QTest::addColumn<bool>("walkingOffB");
    QTest::addColumn<QUuid>("parentB");
    QTest::addColumn<bool>("changed");
    const QUuid foot;
    const QUuid carA("{0a6c3c1e-0000-4000-8000-00000000000a}");
    const QUuid carB("{0a6c3c1e-0000-4000-8000-00000000000b}");
    const QUuid deck("{0a6c3c1e-0000-4000-8000-0000000000dc}");
    const QUuid kart("{0a6c3c1e-0000-4000-8000-0000000000ca}");
    QTest::newRow("on foot, nothing changed") << false << false << foot << false << false << foot << false;
    QTest::newRow("the same car, the same seat") << true << false << carA << true << false << carA << false;
    QTest::newRow("boarding (on foot to a car)") << false << false << foot << false << false << carA << true;
    QTest::newRow("getting off (a car to on foot)") << false << false << carA << false << false << foot << true;
    QTest::newRow("a ship's deck into a car aboard it (#368)") << false << false << deck << false << false << carA << true;
    QTest::newRow("one monorail car into the next (#368)") << false << false << carA << false << false << carB << true;
    QTest::newRow("sitting down on the same deck") << false << false << deck << true << false << deck << true;
    QTest::newRow("driving starts") << true << false << kart << true << true << kart << true;
    QTest::newRow("car A, then on foot (step 1 of 2)") << false << false << carA << false << false << foot << true;
    QTest::newRow("on foot, then car A again (step 2 of 2)") << false << false << foot << false << false << carA << true;
    QTest::newRow("seated on a kart on a deck, then standing on the deck") << true << false << kart << false << false << deck << true;
    // not seen, and accepted (physics): a leave and a return inside one 11 ms tick reads as the same seat
    QTest::newRow("off car A and back on inside one tick") << false << false << carA << false << false << carA << false;
}

void VrScreenLayoutTests::testRiderSeatChange() {
    QFETCH(bool, seatedA);
    QFETCH(bool, walkingOffA);
    QFETCH(QUuid, parentA);
    QFETCH(bool, seatedB);
    QFETCH(bool, walkingOffB);
    QFETCH(QUuid, parentB);
    QFETCH(bool, changed);
    RiderSeat a;
    a.seated = seatedA;
    a.walkingOff = walkingOffA;
    a.parent = parentA;
    RiderSeat b;
    b.seated = seatedB;
    b.walkingOff = walkingOffB;
    b.parent = parentB;
    QCOMPARE(a != b, changed);
    QCOMPARE(a == b, !changed);
    QCOMPARE(b != a, changed);   // the same answer whichever side the scroll's own seat is on
}
