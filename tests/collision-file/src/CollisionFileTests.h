//
//  CollisionFileTests.h
//  tests/collision-file/src
//
//  The collision file's reader and writer (hfm/CollisionFile.h): a file written is read back the same, and every
//  rule of the reader refuses the file that breaks it.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CollisionFileTests_h
#define hifi_CollisionFileTests_h

#include <QtTest/QtTest>

class CollisionFileTests : public QObject {
    Q_OBJECT
private slots:
    void writtenFileReadsBackTheSame();
    void lengthIsHeaderPlusTwelveAPointPlusTwelveATriangle();
    void weldJoinsSamePointsAndDropsFlatTrianglesAndUnusedPoints();
    void nameIsTheHashOfTheBytes();
    void refusesAFileShorterThanTheHeader();
    void refusesAFileLongerThanTheLimit();
    void refusesAnotherKindOfFile();
    void refusesAnUnknownVersion();
    void refusesNoTriangles();
    void refusesTooManyTriangles();
    void refusesMorePointsThanTrianglesCouldName();
    void refusesALengthThatIsNotWhatTheCountsGive();
    void refusesCountsThatWouldWrapAThirtyTwoBitLength();
    void refusesHeaderNumbersThatCannotBeRight();
    void refusesBoundsOutsideTheUnitBoxAndItsMargin();
    void refusesAPointThatIsNotANumberOrOutsideTheBounds();
    void refusesAnIndexPastThePoints();
    void refusesATriangleNamingAPointTwice();
    void everyCutOfAGoodFileIsRefused();
    void everySingleByteChangeIsReadSafely();
    void headerAloneGivesWhatTheFileWasBakedFrom();
    void headerIsRefusedAsReadRefusesIt();
};

#endif // hifi_CollisionFileTests_h
