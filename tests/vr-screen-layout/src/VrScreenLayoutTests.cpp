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
