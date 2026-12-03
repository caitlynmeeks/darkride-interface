//
//  AvatarEntityRulesTests.h
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_AvatarEntityRulesTests_h
#define hifi_AvatarEntityRulesTests_h

#include <QtTest/QtTest>

class AvatarEntityRulesTests : public QObject {
    Q_OBJECT
private slots:
    void everyType_data();
    void everyType();
    void aTypeAddedLaterIsRefused();
    void materialParent_data();
    void materialParent();
    void aMaterialIsJudgedAgainWhenItsParentChanges();
    void aParentAcceptedLaterLetsTheMaterialIn();
    void physicsRole_data();
    void physicsRole();
    void versionRole_data();
    void versionRole();
    void typeChange_data();
    void typeChange();
    void aShapesTypeFollowsItsShape();
    void refusalTextNamesTheRuleOnly();
};

#endif  // hifi_AvatarEntityRulesTests_h
