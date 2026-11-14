//
//  PlaceDomainLookupTests.h
//
//  Created by servers on 2026-11-14.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_PlaceDomainLookupTests_h
#define hifi_PlaceDomainLookupTests_h

#include <QtTest/QtTest>

// The domain id and place name AddressManager keeps from a metaverse lookup's answer (Make's Always Allow keys on it):
// both from a place or domain-id answer, neither from a user's location, an offline place or a malformed answer.
class PlaceDomainLookupTests : public QObject {
    Q_OBJECT
private slots:
    void placeAnswerKeepsIdAndName();
    void placeRootIsRead();
    void domainIdAnswerKeepsItsPlaceName();
    void userLocationKeepsNothing();
    void offlinePlaceKeepsNothing();
    void noNameOrNoIdKeepsNothing();
};

#endif // hifi_PlaceDomainLookupTests_h
