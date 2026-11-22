//
//  FiniteEditTests.h
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_FiniteEditTests_h
#define hifi_FiniteEditTests_h

#include <QtTest/QtTest>

class FiniteEditTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    // the edit reader: every kind of float property, with +infinity, -infinity and NaN, is refused; finite is read
    void testReaderRefusesEachKind();
    // the entity server: an edit or an add holding one changes nothing, from every sender, and is counted
    void testMoveOnlySenderChangesNothing();
    void testEditorChangesNothing();
    void testAddNotMade();
    // the named exception: the particle effect's unset values (NaN) are taken and kept, an infinity there refused
    void testUnsetParticleValuesTaken();
    // a paste (every property marked changed) of an entity of each type, with its default values, is made
    void testPastedEntitiesTaken();
    // an edit refused for a number that isn't finite takes its own bytes only: the next edit in the packet is read
    void testNotFiniteEditRefusedAlone();
    // the same in the physics server's own packets of many bodies' updates
    void testPhysicsServerPacketRefusedAlone();
    // the Create menu's Go-kart pasted as the menu makes it: all of it is made
    void testPastedVehicleTaken();
};

#endif  // hifi_FiniteEditTests_h
