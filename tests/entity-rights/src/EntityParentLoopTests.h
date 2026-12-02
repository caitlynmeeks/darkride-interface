//
//  EntityParentLoopTests.h
//  tests/entity-rights/src
//
//  Parenting loops through this computer's own avatar, with real entities: a loop that reaches the tree is broken and
//  every walk ends, and the walks an entity's parent change makes visit each descendant once.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_EntityParentLoopTests_h
#define hifi_EntityParentLoopTests_h

#include <memory>

#include <QtCore/QSharedPointer>
#include <QtTest/QtTest>

#include <EntityEditPacketSender.h>

class EntityScriptingInterface;
class EntityTree;

class EntityParentLoopTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();

    // the walks a parent change makes on or off an avatar
    void eachDescendantIsFlaggedOnAnAvatarAndClearedOffIt();

    // the loop breaker, on a loop closed through my avatar
    void aLoopThroughMyAvatarIsBrokenAndEnds();

    // the parent setter's own walk, on a loop already listed both ways
    void theParentSetterEndsOnALoopAlreadyListed();

private:
    std::unique_ptr<EntityEditPacketSender> _packetSender;  // made after the NodeList it needs
    std::shared_ptr<EntityTree> _tree;
    QSharedPointer<EntityScriptingInterface> _entities;
};

#endif  // hifi_EntityParentLoopTests_h
