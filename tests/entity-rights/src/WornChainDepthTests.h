//
//  WornChainDepthTests.h
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WornChainDepthTests_h
#define hifi_WornChainDepthTests_h

#include <QtTest/QtTest>

// how far one avatar's worn items may stack (WornChainDepth)
class WornChainDepthTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void theLimitsAreFourDeepAndEightUnderOne();
    void aLineOfFourFitsAndTheFifthIsTooDeep();
    void theSelfIdAndNoParentStandForTheWearer();
    void eightUnderOneFitAndTheNinthIsTooMany();
    void aBroomOfSixteenKeepsEightUnderItsTop();
    void aMoveTakesItsItemsAlong();
    void aMoveInsideItsOwnBranchAddsNothing();
    void anItemSentAgainFindsTheItemsLeftUnderIt();
    void anUnchangedParentAlwaysFits();
    void bothLimitsBrokenIsTooDeep();
    void loopsAreTooDeep();
    void aParentNotAcceptedWaits();
    void outsideParentsCountThroughTheTree();
    void theLookupsAreBounded();
    void theSameItemsInTheSameOrderGiveTheSameItems();
    void theOutsideLookupAnswersUnderTheWriteLock();
};

#endif // hifi_WornChainDepthTests_h
