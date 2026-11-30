//
//  OwnWornLimitsTests.h
//  tests/script-api-guard/src
//
//  Created by avatars on 2026-11-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_OwnWornLimitsTests_h
#define hifi_OwnWornLimitsTests_h

#include <memory>

#include <QtCore/QSharedPointer>
#include <QtCore/QUuid>
#include <QtTest/QtTest>

#include <EntityEditPacketSender.h>

class EntityScriptingInterface;
class EntityTree;

class OwnWornLimitsTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void testSelfFormsAreTheWearer();
    void testEightUnderOneThenTheNinth();
    void testBothLimitsBrokenIsTooDeep();
    void testEditPastTheLimitsIsRefusedWhole();
    void testEditToTheSameParentIsNotJudged();
    void testMoveTakesItsItemsAlong();
    void testOtherParentsAreLeftToTheMixer();
    void testOtherAvatarsItemsDontCount();
    void testManyRefusalsOneNotice();
    void testNoScriptSurface();
    void cleanupTestCase();

private:
    QUuid wear(const QUuid& parentID, const QString& name = QString());
    QUuid line(const QUuid& top, int length);  // a line of `length` worn items under top; the last one's id

    std::unique_ptr<EntityEditPacketSender> _packetSender;
    std::shared_ptr<EntityTree> _tree;
    QSharedPointer<EntityScriptingInterface> _entities;
    QUuid _session;
    quint64 _clockUsecs { 1000000 };
};

#endif // hifi_OwnWornLimitsTests_h
