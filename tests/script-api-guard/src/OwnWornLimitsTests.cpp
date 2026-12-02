//
//  OwnWornLimitsTests.cpp
//  tests/script-api-guard/src
//
//  Created by avatars on 2026-11-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The visitor's own worn items and the worn limits (WornChainDepth.h), through the script API: a worn item past them
//  is not made (no id), a new parent past them refuses the whole edit, and the app's notice comes at most once a
//  minute however many are refused.
//

#include "OwnWornLimitsTests.h"

#include <QtCore/QMetaMethod>
#include <QtTest/QSignalSpy>

#include <AccountManager.h>
#include <AddressManager.h>
#include <DependencyManager.h>
#include <EntityItemProperties.h>
#include <EntityScriptingInterface.h>
#include <EntityTree.h>
#include <NodeList.h>
#include <SpatialParentFinder.h>
#include <WornChainDepth.h>
#include <WornItemNotices.h>

QTEST_MAIN(OwnWornLimitsTests)

namespace {

class TreeParentFinder : public SpatialParentFinder {
public:
    explicit TreeParentFinder(std::weak_ptr<EntityTree> tree) : _tree(tree) {}
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestableWeakPointer parent;
        if (parentID.isNull()) {
            success = true;
            return parent;
        }
        if (entityTree) {
            parent = entityTree->findByID(parentID);
        } else if (auto tree = _tree.lock()) {
            parent = tree->findEntityByEntityItemID(parentID);
        }
        success = !parent.expired();
        return parent;
    }

private:
    std::weak_ptr<EntityTree> _tree;
};

EntityItemProperties box(const QString& name, const QUuid& parentID) {
    EntityItemProperties properties;
    properties.setType(EntityTypes::Box);
    properties.setName(name);
    properties.setColor(u8vec3(255, 0, 0));
    if (!parentID.isNull()) {
        properties.setParentID(parentID);
    }
    return properties;
}

EntityItemPointer find(const EntityTreePointer& tree, const QUuid& id) {
    return tree->findEntityByEntityItemID(EntityItemID(id));
}

QUuid addToTree(const EntityTreePointer& tree, const EntityItemProperties& properties) {
    const EntityItemID id(QUuid::createUuid());
    EntityItemPointer entity;
    tree->withWriteLock([&] { entity = tree->addEntity(id, properties); });
    return entity ? QUuid(id) : QUuid();
}

}  // namespace

void OwnWornLimitsTests::initTestCase() {
    DependencyManager::registerInheritance<LimitedNodeList, NodeList>();
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    // a session id of its own, so the session-id form of the wearer is told apart from no parent
    DependencyManager::get<NodeList>()->setSessionUUID(QUuid::createUuid());
    _tree = std::make_shared<EntityTree>();
    _tree->createRootElement();
    _tree->setIsServerlessMode(true);
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>(_tree);
    // the script API as the app makes it (ApplicationServices.cpp): bidding, so a script's new parent for one of the
    // visitor's own worn items is kept and reaches the limits. Without the bid, a parent change on an item with a
    // simulation owner (every worn item has one) is dropped before any check, and the edit rows would see no limits
    _entities = DependencyManager::set<EntityScriptingInterface>(true);
    _entities->setEntityTree(_tree);
    _packetSender = std::make_unique<EntityEditPacketSender>();
    _entities->setPacketSender(_packetSender.get());
    _session = DependencyManager::get<NodeList>()->getSessionUUID();
    QVERIFY(!_session.isNull());
    WornItemNotices::instance()->setClockForTests([this] { return _clockUsecs; });
}

void OwnWornLimitsTests::init() {
    // every row starts with no worn items and a fresh notice
    _tree->withWriteLock([&] { _tree->eraseAllOctreeElements(false); });
    _tree->createRootElement();
    WornItemNotices::instance()->resetForTests();
    _clockUsecs += 10 * WornItemNotices::GAP_USECS;
}

QUuid OwnWornLimitsTests::wear(const QUuid& parentID, const QString& name) {
    return _entities->addEntity(box(name.isEmpty() ? QString("worn") : name, parentID), QString("avatar"));
}

QUuid OwnWornLimitsTests::line(const QUuid& top, int length) {
    QUuid last = top;
    for (int i = 0; i < length; ++i) {
        last = wear(last);
        if (last.isNull()) {
            return last;
        }
    }
    return last;
}

// no parent, AVATAR_SELF_ID and the session id each count as the wearer: one deep, and a line of the limit on each fits
void OwnWornLimitsTests::testSelfFormsAreTheWearer() {
    QSignalSpy refused(WornItemNotices::instance(), &WornItemNotices::refused);
    for (const QUuid& self : { QUuid(), AVATAR_SELF_ID, _session }) {
        const QUuid first = wear(self);
        QVERIFY(!first.isNull());
        const QUuid last = line(first, MAX_WORN_CHAIN_DEPTH - 1);
        QVERIFY2(!last.isNull(), "a line as deep as the limit fits");
        QVERIFY2(wear(last).isNull(), "one more is past the limit: no id");
    }
    QCOMPARE(refused.count(), 1);  // three refusals, one notice
    QCOMPARE(int(refused.at(0).at(1).value<WornItemNotices::Reason>()), int(WornItemNotices::Reason::TooDeep));
}

void OwnWornLimitsTests::testEightUnderOneThenTheNinth() {
    QSignalSpy refused(WornItemNotices::instance(), &WornItemNotices::refused);
    const QUuid top = wear(AVATAR_SELF_ID);
    // 4 straight under the top, and one under each of them: 8 under the top, every level counted
    QList<QUuid> under;
    for (int i = 0; i < 4; ++i) {
        under << wear(top);
    }
    for (int i = 0; i < 4; ++i) {
        QVERIFY(!wear(under.at(i)).isNull());
    }
    QVERIFY2(wear(top).isNull(), "a ninth under the top is past the limit");
    QCOMPARE(refused.count(), 1);
    QCOMPARE(int(refused.at(0).at(1).value<WornItemNotices::Reason>()), int(WornItemNotices::Reason::TooMany));
    QCOMPARE(int(refused.at(0).at(0).value<WornItemNotices::Action>()), int(WornItemNotices::Action::Wear));
    QVERIFY2(!wear(AVATAR_SELF_ID).isNull(), "items worn on the avatar itself are never counted under one item");
}

void OwnWornLimitsTests::testBothLimitsBrokenIsTooDeep() {
    QSignalSpy refused(WornItemNotices::instance(), &WornItemNotices::refused);
    const QUuid top = wear(AVATAR_SELF_ID);
    const QUuid deep = line(top, MAX_WORN_CHAIN_DEPTH - 1);  // 3 under the top
    for (int i = 0; i < MAX_WORN_ITEMS_UNDER_ONE - (MAX_WORN_CHAIN_DEPTH - 1); ++i) {
        QVERIFY(!wear(top).isNull());  // fill the top to 8
    }
    QVERIFY(wear(deep).isNull());  // past both
    QCOMPARE(refused.count(), 1);
    QCOMPARE(int(refused.at(0).at(1).value<WornItemNotices::Reason>()), int(WornItemNotices::Reason::TooDeep));
}

// a new parent and a colour in one edit: neither is applied, and the edit answers no id
void OwnWornLimitsTests::testEditPastTheLimitsIsRefusedWhole() {
    QSignalSpy refused(WornItemNotices::instance(), &WornItemNotices::refused);
    const QUuid deepest = line(wear(AVATAR_SELF_ID), MAX_WORN_CHAIN_DEPTH - 1);
    const QUuid item = wear(AVATAR_SELF_ID, "moved");
    EntityItemProperties change;
    change.setParentID(deepest);
    change.setColor(u8vec3(0, 0, 255));
    QVERIFY(_entities->editEntity(item, change).isNull());
    EntityItemPointer entity = find(_tree, item);
    QVERIFY(entity);
    QCOMPARE(entity->getParentID(), AVATAR_SELF_ID);
    QCOMPARE(entity->getProperties().getColor(), u8vec3(255, 0, 0));
    QCOMPARE(refused.count(), 1);
    QCOMPARE(int(refused.at(0).at(0).value<WornItemNotices::Action>()), int(WornItemNotices::Action::Reparent));
}

void OwnWornLimitsTests::testEditToTheSameParentIsNotJudged() {
    QSignalSpy refused(WornItemNotices::instance(), &WornItemNotices::refused);
    const QUuid top = wear(AVATAR_SELF_ID);
    const QUuid item = wear(top);
    EntityItemProperties change;
    change.setParentID(top);
    change.setColor(u8vec3(0, 255, 0));
    QCOMPARE(_entities->editEntity(item, change), item);
    QCOMPARE(find(_tree, item)->getProperties().getColor(), u8vec3(0, 255, 0));
    QCOMPARE(refused.count(), 0);
}

// an item that moves takes its own items along: they count under the new parent and for depth
void OwnWornLimitsTests::testMoveTakesItsItemsAlong() {
    const QUuid carried = wear(AVATAR_SELF_ID);
    line(carried, 2);  // 2 under it: 3 deep with it
    const QUuid shallow = wear(AVATAR_SELF_ID);
    const QUuid twoDeep = wear(shallow);
    EntityItemProperties onto;
    onto.setParentID(twoDeep);  // 2 + 3 = 5 deep
    QVERIFY(_entities->editEntity(carried, onto).isNull());
    onto.setParentID(shallow);  // 1 + 3 = 4 deep, 1 + 3 = 4 under shallow: fits
    QCOMPARE(_entities->editEntity(carried, onto), carried);
    QCOMPARE(find(_tree, carried)->getParentID(), shallow);
}

// C1 judges only the limits among the wearer's own items: a world entity or an unknown id as parent goes on as before
void OwnWornLimitsTests::testOtherParentsAreLeftToTheMixer() {
    QSignalSpy refused(WornItemNotices::instance(), &WornItemNotices::refused);
    const QUuid world = addToTree(_tree, box("world", QUuid()));
    QVERIFY(!world.isNull());
    QVERIFY(!wear(world).isNull());
    QVERIFY(!wear(QUuid::createUuid()).isNull());
    QCOMPARE(refused.count(), 0);
}

void OwnWornLimitsTests::testOtherAvatarsItemsDontCount() {
    const QUuid other = QUuid::createUuid();
    QUuid parent = other;
    for (int i = 0; i < MAX_WORN_CHAIN_DEPTH + 2; ++i) {
        auto properties = box("theirs", parent);
        properties.setEntityHostType(entity::HostType::AVATAR);
        properties.setOwningAvatarID(other);
        parent = addToTree(_tree, properties);
        QVERIFY(!parent.isNull());
    }
    const QUuid mine = wear(AVATAR_SELF_ID);
    QVERIFY(!line(mine, MAX_WORN_CHAIN_DEPTH - 1).isNull());
}

// a script refusing itself in a loop: every add answers no id, one notice, and the log counts rather than repeats
void OwnWornLimitsTests::testManyRefusalsOneNotice() {
    QSignalSpy refused(WornItemNotices::instance(), &WornItemNotices::refused);
    const QUuid deepest = line(wear(AVATAR_SELF_ID), MAX_WORN_CHAIN_DEPTH - 1);
    int lines = 0;
    QString last;
    static int* linesSeen = nullptr;
    static QString* lastSeen = nullptr;
    linesSeen = &lines;
    lastSeen = &last;
    QtMessageHandler previous = qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString& message) {
        if (message.startsWith("Worn items that didn't go on")) {
            ++*linesSeen;
            *lastSeen = message;
        }
    });
    for (int i = 0; i < 100; ++i) {
        QVERIFY(wear(deepest).isNull());
    }
    QCOMPARE(refused.count(), 1);
    QCOMPARE(lines, 1);
    _clockUsecs += WornItemNotices::GAP_USECS;
    QVERIFY(wear(deepest).isNull());
    qInstallMessageHandler(previous);
    QCOMPARE(refused.count(), 2);
    QCOMPARE(lines, 2);
    QVERIFY2(last.contains("since the last line: 100 past"), qPrintable(last));
}

// the notices are C++ only: one signal, nothing a script or a web channel could call or read
void OwnWornLimitsTests::testNoScriptSurface() {
    const QMetaObject* meta = WornItemNotices::instance()->metaObject();
    QCOMPARE(meta->propertyCount() - meta->propertyOffset(), 0);
    int signals_ = 0;
    for (int i = meta->methodOffset(); i < meta->methodCount(); ++i) {
        const QMetaMethod method = meta->method(i);
        QVERIFY2(method.methodType() == QMetaMethod::Signal, method.methodSignature().constData());
        ++signals_;
    }
    QCOMPARE(signals_, 1);
}

void OwnWornLimitsTests::cleanupTestCase() {
    WornItemNotices::instance()->setClockForTests(nullptr);
    _entities->setEntityTree(nullptr);
    _entities.reset();
    _tree.reset();
    DependencyManager::destroy<EntityScriptingInterface>();
    DependencyManager::destroy<SpatialParentFinder>();
    DependencyManager::destroy<NodeList>();
}
