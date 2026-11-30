//
//  PropertyFlagsTests.h
//  tests/shared/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PropertyFlagsTests_h
#define hifi_PropertyFlagsTests_h

#include <QtTest/QtTest>

class PropertyFlagsTests : public QObject {
    Q_OBJECT
private slots:
    void wholeFieldsReadBackByteForByte();
    void aWholeFieldReadsOnlyItsOwnBytes();
    void everyCutLengthTakesNothing();
    void aFieldWhoseLengthPassesTheBufferTakesNothing();
    void leadBitsThatNeverEndTakeNothing();
    void theParserMarksACutFieldAsPassingTheEnd();
};

#endif // hifi_PropertyFlagsTests_h
