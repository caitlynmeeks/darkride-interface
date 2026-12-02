//
//  WornChangeTurnsTests.h
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WornChangeTurnsTests_h
#define hifi_WornChangeTurnsTests_h

#include <QtTest/QtTest>

// how an app takes other avatars' worn-item changes, a few each frame (WornChangeTurns)
class WornChangeTurnsTests : public QObject {
    Q_OBJECT

private slots:
    void anEmptyLineCallsNothing();
    void theFirstChangeOfAPassIsAlwaysTaken();
    void aPassStopsAtItsBudget();
    void aChangeNeedingMoreRoomWaitsAtTheFront();
    void wearersTakeTurns();
    void aWearerWithNothingToTakeLeavesTheLine();
    void aFairWearerWaitsAtMostOnePassPerWearerAhead();
    void aNewerVersionKeepsItsPlace();
    void builtItemsKeepTheirIndexAsTheyMove();
    void removingAnItemTakesTheItemsUnderIt();
    void builtItemsAnswerAsAPlainMapDoes();
    void aParentThatIsNeitherOwnNorHereEndsTheLine();
    void anOwnParentNotBuiltWaits();
    void outsideParentsCountThroughTheTree();
    void theLineIsWrittenAtMostOnceAMinute();
};

#endif // hifi_WornChangeTurnsTests_h
