//
//  WorldEntitiesTests.cpp
//  tests/script-api-guard
//
//  Created by scripting on 2026-11-01.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Which entities a world's scripts may use (security finding #28). Each local entity records who made it when it is
//  added: a world's script, or the visitor's side (the app, the visitor's own scripts). A world's script (marked with
//  ScriptCaller, as the guards mark each of its calls) may use domain entities and the local entities a world's script
//  made, read avatar entities, and nothing else: any other local entity answers as if it didn't exist and can't be
//  changed, reparented onto or sent events. The app and the visitor's own scripts see and change everything as before.
//  An avatar entity a world's script made (a hat the world hands out) is the world's too: it may change it; the
//  visitor's own avatar entities it only reads.
//

#include "WorldEntitiesTests.h"

#include <AccountManager.h>
#include <AddressManager.h>
#include <DependencyManager.h>
#include <NodeList.h>
#include <PointerEvent.h>
#include <ScriptApiPolicy.h>
#include <ScriptEngine.h>
#include <ScriptEngines.h>
#include <controllers/UserInputMapper.h>
#include <WasmScriptEngine.h>
#include <ScriptCaller.h>
#include <SpatialParentFinder.h>

#include <QtCore/QThread>

#include <EntityItemProperties.h>
#include <EntityScriptingInterface.h>
#include <EntityTree.h>

QTEST_MAIN(WorldEntitiesTests)

namespace {

// the app's parent finder, for entities only (InterfaceParentFinder without the avatars)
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

EntityItemProperties box(const QString& name) {
    EntityItemProperties properties;
    properties.setType(EntityTypes::Box);
    properties.setName(name);
    properties.setPosition(glm::vec3(0.0f));
    properties.setDimensions(glm::vec3(1.0f));
    return properties;
}

EntityItemPointer find(const std::shared_ptr<EntityTree>& tree, const QUuid& id) {
    EntityItemPointer entity;
    tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(id); });
    return entity;
}

QUuid addToTree(const std::shared_ptr<EntityTree>& tree, const EntityItemProperties& properties) {
    EntityItemID id(QUuid::createUuid());
    EntityItemPointer entity;
    tree->withWriteLock([&] { entity = tree->addEntity(id, properties); });
    return entity ? QUuid(id) : QUuid();
}

QString nameOf(const std::shared_ptr<EntityTree>& tree, const QUuid& id) {
    auto entity = find(tree, id);
    return entity ? entity->getName() : QString();
}

} // namespace

void WorldEntitiesTests::initTestCase() {
    DependencyManager::registerInheritance<LimitedNodeList, NodeList>();
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    _tree = std::make_shared<EntityTree>();
    _tree->createRootElement();
    _tree->setIsServerlessMode(true);  // a local file world: domain entities are added straight to the tree
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>(_tree);
    _entities = DependencyManager::set<EntityScriptingInterface>(false);
    _entities->setEntityTree(_tree);
    _packetSender = std::make_unique<EntityEditPacketSender>();
    _entities->setPacketSender(_packetSender.get());  // as the app does (local entities are never sent)

    // as they arrive over the network: a domain entity, another person's avatar entity
    _domain = addToTree(_tree, box("domain"));
    auto avatarProperties = box("avatar");
    avatarProperties.setEntityHostType(entity::HostType::AVATAR);
    avatarProperties.setOwningAvatarID(QUuid::createUuid());
    _avatar = addToTree(_tree, avatarProperties);

    // made through the script API: by the visitor's own script, and by a world's script
    _visitorLocal = _entities->addEntity(box("visitor"), QString("local"));
    {
        ScriptCaller::WorldScope world(true);
        _worldLocal = _entities->addEntity(box("world"), QString("local"));
    }

    // put straight into the tree by C++ (the app's own UI entities may be made this way)
    auto straightProperties = box("straight");
    straightProperties.setEntityHostType(entity::HostType::LOCAL);
    _straightLocal = addToTree(_tree, straightProperties);

    // a local entity with no owner recorded: added as a domain entity, its host type changed afterwards
    _unownedLocal = addToTree(_tree, box("unowned"));
    QVERIFY(find(_tree, _unownedLocal));
    find(_tree, _unownedLocal)->setEntityHostType(entity::HostType::LOCAL);

    for (const auto& id : { _domain, _avatar, _visitorLocal, _worldLocal, _straightLocal, _unownedLocal }) {
        QVERIFY(!id.isNull());
        QVERIFY(find(_tree, id));
    }
}

void WorldEntitiesTests::testOwners() {
    QCOMPARE(int(find(_tree, _domain)->getLocalOwner()), int(entity::LocalOwner::NONE));
    QCOMPARE(int(find(_tree, _avatar)->getLocalOwner()), int(entity::LocalOwner::NONE));
    QCOMPARE(int(find(_tree, _visitorLocal)->getLocalOwner()), int(entity::LocalOwner::VISITOR));
    QCOMPARE(int(find(_tree, _worldLocal)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    QCOMPARE(int(find(_tree, _straightLocal)->getLocalOwner()), int(entity::LocalOwner::VISITOR));
    QCOMPARE(int(find(_tree, _unownedLocal)->getLocalOwner()), int(entity::LocalOwner::NONE));

    QVERIFY(find(_tree, _domain)->isMadeByWorld());
    QVERIFY(find(_tree, _worldLocal)->isMadeByWorld());
    QVERIFY(!find(_tree, _visitorLocal)->isMadeByWorld());
    QVERIFY(!find(_tree, _avatar)->isMadeByWorld());
    QVERIFY(!find(_tree, _unownedLocal)->isMadeByWorld());

    QVERIFY(find(_tree, _visitorLocal)->isVisitorsOwn());
    QVERIFY(find(_tree, _straightLocal)->isVisitorsOwn());
    QVERIFY(!find(_tree, _worldLocal)->isVisitorsOwn());
    QVERIFY(!find(_tree, _domain)->isVisitorsOwn());
    QVERIFY(!find(_tree, _avatar)->isVisitorsOwn());  // another person's
    QVERIFY(!find(_tree, _unownedLocal)->isVisitorsOwn());
}

void WorldEntitiesTests::testWorldReads() {
    ScriptCaller::WorldScope world(true);
    // the world's own and avatar entities: read as before
    QCOMPARE(_entities->forWorldRead(_domain), _domain);
    QCOMPARE(_entities->forWorldRead(_worldLocal), _worldLocal);
    QCOMPARE(_entities->forWorldRead(_avatar), _avatar);
    QCOMPARE(_entities->getEntityProperties(_worldLocal).getName(), QString("world"));
    QCOMPARE(_entities->getEntityProperties(_domain).getName(), QString("domain"));
    QCOMPARE(_entities->getEntityProperties(_avatar).getName(), QString("avatar"));
    QCOMPARE(_entities->getEntityType(_worldLocal), QString("Box"));
    // every other local entity: as if it didn't exist (fail closed: no owner recorded is not the world's)
    for (const auto& id : { _visitorLocal, _straightLocal, _unownedLocal }) {
        QVERIFY(_entities->forWorldRead(id).isNull());
        QCOMPARE(_entities->getEntityProperties(id).getName(), QString());
        QCOMPARE(_entities->getEntityType(id), QString());
        QVERIFY(!_entities->isAddedEntity(id));
    }
    // an id that isn't an entity is left to the call
    const QUuid notAnEntity = QUuid::createUuid();
    QCOMPARE(_entities->forWorldRead(notAnEntity), notAnEntity);

    const QVector<QUuid> all { _domain, _avatar, _visitorLocal, _worldLocal, _straightLocal, _unownedLocal };
    const QVector<QUuid> readable { _domain, _avatar, _worldLocal };
    QCOMPARE(_entities->readableByWorld(all), readable);
}

void WorldEntitiesTests::testVisitorSeesEverything() {
    // no mark: the app and the visitor's own scripts
    const QVector<QUuid> all { _domain, _avatar, _visitorLocal, _worldLocal, _straightLocal, _unownedLocal };
    for (const auto& id : all) {
        QCOMPARE(_entities->forWorldRead(id), id);
    }
    QCOMPARE(_entities->readableByWorld(all), all);
    QCOMPARE(_entities->getEntityProperties(_visitorLocal).getName(), QString("visitor"));
    QVERIFY(_entities->isAddedEntity(_straightLocal));
}

void WorldEntitiesTests::testWorldChanges() {
    EntityItemProperties rename;
    rename.setName("changed by a world");
    {
        ScriptCaller::WorldScope world(true);
        for (const auto& id : { _visitorLocal, _straightLocal, _unownedLocal, _avatar }) {
            QVERIFY(_entities->editEntity(id, rename).isNull());
            _entities->deleteEntity(id);
        }
        QCOMPARE(_entities->editEntity(_worldLocal, rename), _worldLocal);
    }
    QCOMPARE(nameOf(_tree, _visitorLocal), QString("visitor"));
    QCOMPARE(nameOf(_tree, _straightLocal), QString("straight"));
    QCOMPARE(nameOf(_tree, _unownedLocal), QString("unowned"));
    QCOMPARE(nameOf(_tree, _avatar), QString("avatar"));
    QCOMPARE(nameOf(_tree, _worldLocal), QString("changed by a world"));

    // the visitor's own scripts change the visitor's entity as before
    EntityItemProperties back;
    back.setName("visitor, renamed by the visitor");
    QCOMPARE(_entities->editEntity(_visitorLocal, back), _visitorLocal);
    QCOMPARE(nameOf(_tree, _visitorLocal), QString("visitor, renamed by the visitor"));

    // a world may delete its own
    QUuid worldsSecond;
    {
        ScriptCaller::WorldScope world(true);
        worldsSecond = _entities->addEntity(box("world's second"), QString("local"));
        QVERIFY(!worldsSecond.isNull());
        _entities->deleteEntity(worldsSecond);
    }
    QVERIFY(!find(_tree, worldsSecond));
}

void WorldEntitiesTests::testWorldKeyboardFocus() {
    // which entity has the keyboard follows the visitor's own action. A world's script gives it to no entity, its own
    // included, and takes it away (a null id) only from an entity of its own; the visitor's own scripts do both.
    // (Entities.setKeyboardFocusEntity, the keyboardFocusEntity property and Overlays.setKeyboardFocusOverlay all
    // go through the one method this rule is asked by.)
    const QUuid none;
    {
        ScriptCaller::WorldScope world(true);
        // no entity is given the keyboard, whatever has it now
        for (const auto& id : { _worldLocal, _visitorLocal, _straightLocal, _unownedLocal, _avatar, _domain }) {
            for (const auto& focused : { none, _worldLocal, _visitorLocal }) {
                QVERIFY2(!_entities->worldMaySetKeyboardFocus(id, focused), qPrintable(id.toString()));
            }
        }
        // taken away from the world's own entity, and when nothing has it
        QVERIFY(_entities->worldMaySetKeyboardFocus(none, _worldLocal));
        QVERIFY(_entities->worldMaySetKeyboardFocus(none, none));
        // not from the visitor's own entities, the app's or another person's
        for (const auto& focused : { _visitorLocal, _straightLocal, _unownedLocal, _avatar }) {
            QVERIFY2(!_entities->worldMaySetKeyboardFocus(none, focused), qPrintable(focused.toString()));
        }
    }
    // the visitor's own script: any entity, the world's included, and away from any
    for (const auto& id : { _worldLocal, _visitorLocal, none }) {
        for (const auto& focused : { none, _worldLocal, _visitorLocal }) {
            QVERIFY(_entities->worldMaySetKeyboardFocus(id, focused));
        }
    }
}

void WorldEntitiesTests::testWorldParents() {
    ScriptCaller::WorldScope world(true);
    // onto the visitor's local entity: refused, both when made and by an edit
    auto child = box("child");
    child.setParentID(_visitorLocal);
    QVERIFY(_entities->addEntity(child, QString("local")).isNull());
    EntityItemProperties reparent;
    reparent.setParentID(_straightLocal);
    QVERIFY(_entities->editEntity(_worldLocal, reparent).isNull());
    QVERIFY(find(_tree, _worldLocal)->getParentID().isNull());
    // onto the world's own entity: allowed
    auto ownChild = box("own child");
    ownChild.setParentID(_worldLocal);
    const QUuid ownChildID = _entities->addEntity(ownChild, QString("local"));
    QVERIFY(!ownChildID.isNull());
    QCOMPARE(find(_tree, ownChildID)->getParentID(), _worldLocal);
    // a hidden entity's children aren't listed to the world, nor is a hidden parent's
    QVERIFY(_entities->getChildrenIDs(_visitorLocal).isEmpty());
}

void WorldEntitiesTests::testWorldEvents() {
    QList<QUuid> pressed;
    auto connection = connect(_entities.data(), &EntityScriptingInterface::mousePressOnEntity, this,
                              [&](const EntityItemID& id, const PointerEvent&) { pressed.push_back(id); });
    {
        ScriptCaller::WorldScope world(true);
        _entities->sendMousePressOnEntity(EntityItemID(_visitorLocal), PointerEvent());
        _entities->sendMousePressOnEntity(EntityItemID(_straightLocal), PointerEvent());
        _entities->sendMousePressOnEntity(EntityItemID(_avatar), PointerEvent());
        _entities->sendMousePressOnEntity(EntityItemID(_worldLocal), PointerEvent());
        _entities->sendMousePressOnEntity(EntityItemID(_domain), PointerEvent());
    }
    _entities->sendMousePressOnEntity(EntityItemID(_visitorLocal), PointerEvent());  // the visitor's own script
    disconnect(connection);
    const QList<QUuid> expected { _worldLocal, _domain, _visitorLocal };
    QCOMPARE(pressed, expected);
}

// A move sent into a Web entity keeps its held buttons only from the app or the visitor's own scripts; from other
// senders it arrives as a plain move (everything else kept). The event's type decides, not the send that carries it.
// A press keeps its button, and a move into any other entity is passed on as sent.
void WorldEntitiesTests::testSentMoveButtons() {
    auto pageProperties = box("page");
    pageProperties.setType(EntityTypes::Web);
    const QUuid page = addToTree(_tree, pageProperties);
    QVERIFY(!page.isNull());

    QList<PointerEvent> passed;
    auto keep = [&](const EntityItemID&, const PointerEvent& event) { passed.push_back(event); };
    const QList<QMetaObject::Connection> connections {
        connect(_entities.data(), &EntityScriptingInterface::mousePressOnEntity, this, keep),
        connect(_entities.data(), &EntityScriptingInterface::mouseMoveOnEntity, this, keep),
        connect(_entities.data(), &EntityScriptingInterface::mouseReleaseOnEntity, this, keep),
        connect(_entities.data(), &EntityScriptingInterface::hoverEnterEntity, this, keep),
        connect(_entities.data(), &EntityScriptingInterface::hoverOverEntity, this, keep),
    };
    const glm::vec2 at(0.25f, 0.5f);
    PointerEvent heldMove(PointerEvent::Move, 7, at, glm::vec3(1.0f), glm::vec3(0.0f, 0.0f, 1.0f),
                          glm::vec3(0.0f, 0.0f, -1.0f), PointerEvent::PrimaryButton,
                          PointerEvent::PrimaryButton | PointerEvent::SecondaryButton, Qt::ShiftModifier);
    heldMove.setShouldFocus(false);
    heldMove.setMoveOnHoverLeave(false);
    const PointerEvent press(PointerEvent::Press, 7, at, glm::vec3(1.0f), glm::vec3(0.0f, 0.0f, 1.0f),
                             glm::vec3(0.0f, 0.0f, -1.0f), PointerEvent::PrimaryButton, PointerEvent::PrimaryButton);
    {
        ScriptCaller::WorldScope world(true);
        _entities->sendMouseMoveOnEntity(EntityItemID(page), heldMove);
        _entities->sendHoverOverEntity(EntityItemID(page), heldMove);
        _entities->sendHoverEnterEntity(EntityItemID(page), heldMove);
        _entities->sendMousePressOnEntity(EntityItemID(page), heldMove);
        _entities->sendMouseReleaseOnEntity(EntityItemID(page), heldMove);
        _entities->sendMousePressOnEntity(EntityItemID(page), press);
        _entities->sendMouseMoveOnEntity(EntityItemID(_domain), heldMove);  // a box, not a Web entity
    }
    _entities->sendMouseMoveOnEntity(EntityItemID(page), heldMove);  // the visitor's own script
    for (const auto& connection : connections) {
        disconnect(connection);
    }

    QCOMPARE(passed.size(), 8);
    for (int i = 0; i < 5; ++i) {
        const PointerEvent& plain = passed[i];
        QCOMPARE(int(plain.getButtons()), int(PointerEvent::NoButtons));
        QCOMPARE(int(plain.getButton()), int(PointerEvent::NoButtons));
        QCOMPARE(int(plain.getType()), int(PointerEvent::Move));
        QCOMPARE(plain.getID(), 7u);
        QVERIFY(plain.getPos2D() == at);
        QVERIFY(plain.getPos3D() == glm::vec3(1.0f));
        QVERIFY(plain.getNormal() == glm::vec3(0.0f, 0.0f, 1.0f));
        QVERIFY(plain.getDirection() == glm::vec3(0.0f, 0.0f, -1.0f));
        QVERIFY(plain.getKeyboardModifiers() == Qt::KeyboardModifiers(Qt::ShiftModifier));
        QVERIFY(!plain.shouldFocus());
        QVERIFY(!plain.sendMoveOnHoverLeave());
    }
    QCOMPARE(int(passed[5].getType()), int(PointerEvent::Press));
    QCOMPARE(int(passed[5].getButton()), int(PointerEvent::PrimaryButton));
    QCOMPARE(int(passed[5].getButtons()), int(PointerEvent::PrimaryButton));
    for (int i = 6; i < 8; ++i) {
        QCOMPARE(int(passed[i].getType()), int(PointerEvent::Move));
        QCOMPARE(int(passed[i].getButton()), int(PointerEvent::PrimaryButton));
        QCOMPARE(passed[i].getButtons(), uint32_t(PointerEvent::PrimaryButton | PointerEvent::SecondaryButton));
        QVERIFY(!passed[i].shouldFocus());
    }

    _entities->deleteEntity(page);
    QVERIFY(!find(_tree, page));
}

void WorldEntitiesTests::testOwnerKeptOnEdit() {
    EntityItemProperties edit;
    edit.setName("edited by the visitor");
    QCOMPARE(_entities->editEntity(_worldLocal, edit), _worldLocal);
    QCOMPARE(int(find(_tree, _worldLocal)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    {
        ScriptCaller::WorldScope world(true);
        edit.setName("edited by a world");
        QCOMPARE(_entities->editEntity(_worldLocal, edit), _worldLocal);
    }
    QCOMPARE(int(find(_tree, _worldLocal)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    QCOMPARE(int(find(_tree, _visitorLocal)->getLocalOwner()), int(entity::LocalOwner::VISITOR));
}

void WorldEntitiesTests::testWorldAvatarEntities() {
    // one the visitor's own script made (as the visitor's settings and favourites make them), one a world's script made
    const QUuid visitorHat = _entities->addEntity(box("visitor's hat"), QString("avatar"));
    QUuid worldHat;
    {
        ScriptCaller::WorldScope world(true);
        worldHat = _entities->addEntity(box("world's hat"), QString("avatar"));
    }
    QVERIFY(!visitorHat.isNull());
    QVERIFY(!worldHat.isNull());
    QVERIFY(find(_tree, worldHat)->isMyAvatarEntity());
    QCOMPARE(int(find(_tree, visitorHat)->getLocalOwner()), int(entity::LocalOwner::NONE));
    QCOMPARE(int(find(_tree, worldHat)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    QVERIFY(find(_tree, worldHat)->isMadeByWorld());
    QVERIFY(!find(_tree, worldHat)->isVisitorsOwn());
    QVERIFY(find(_tree, visitorHat)->isVisitorsOwn());
    QVERIFY(!find(_tree, visitorHat)->isMadeByWorld());

    EntityItemProperties rename;
    rename.setName("changed by a world");
    {
        ScriptCaller::WorldScope world(true);
        // the world reads both, changes its own and not the visitor's
        QCOMPARE(_entities->forWorldRead(visitorHat), visitorHat);
        QCOMPARE(_entities->getEntityProperties(visitorHat).getName(), QString("visitor's hat"));
        QVERIFY(_entities->editEntity(visitorHat, rename).isNull());
        _entities->deleteEntity(visitorHat);  // refused before anything is deleted
        QCOMPARE(_entities->editEntity(worldHat, rename), worldHat);
        // and may attach its own things to its hat
        auto feather = box("feather");
        feather.setParentID(worldHat);
        const QUuid featherID = _entities->addEntity(feather, QString("local"));
        QVERIFY(!featherID.isNull());
        QCOMPARE(find(_tree, featherID)->getParentID(), worldHat);
    }
    QCOMPARE(nameOf(_tree, visitorHat), QString("visitor's hat"));
    QCOMPARE(nameOf(_tree, worldHat), QString("changed by a world"));
    QCOMPARE(int(find(_tree, worldHat)->getLocalOwner()), int(entity::LocalOwner::WORLD));

    // the visitor's side changes either, and the owner stays
    EntityItemProperties back;
    back.setName("renamed by the visitor");
    QCOMPARE(_entities->editEntity(worldHat, back), worldHat);
    QCOMPARE(nameOf(_tree, worldHat), QString("renamed by the visitor"));
    QCOMPARE(int(find(_tree, worldHat)->getLocalOwner()), int(entity::LocalOwner::WORLD));
}

void WorldEntitiesTests::testWorldClones() {
    // a domain entity that clones as an avatar entity (a cloneable hat on a rack)
    auto rackHat = box("rack hat");
    rackHat.setCloneable(true);
    rackHat.setCloneAvatarEntity(true);
    const QUuid rack = addToTree(_tree, rackHat);
    QVERIFY(!rack.isNull());

    QUuid worldsCloneOfOwn, worldsCloneOfRack, worldsCloneOfVisitors;
    {
        ScriptCaller::WorldScope world(true);
        worldsCloneOfOwn = _entities->cloneEntity(_worldLocal);
        worldsCloneOfRack = _entities->cloneEntity(rack);
        worldsCloneOfVisitors = _entities->cloneEntity(_visitorLocal);  // hidden: as if it didn't exist
    }
    const QUuid visitorsCloneOfRack = _entities->cloneEntity(rack);
    const QUuid visitorsCloneOfOwn = _entities->cloneEntity(_visitorLocal);

    QVERIFY(worldsCloneOfVisitors.isNull());
    for (const auto& id : { worldsCloneOfOwn, worldsCloneOfRack, visitorsCloneOfRack, visitorsCloneOfOwn }) {
        QVERIFY(!id.isNull());
        QVERIFY(find(_tree, id));
    }
    QVERIFY(find(_tree, worldsCloneOfOwn)->isLocalEntity());
    QCOMPARE(int(find(_tree, worldsCloneOfOwn)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    QVERIFY(find(_tree, worldsCloneOfRack)->isMyAvatarEntity());
    QCOMPARE(int(find(_tree, worldsCloneOfRack)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    QVERIFY(find(_tree, visitorsCloneOfRack)->isMyAvatarEntity());
    // a copy of a world's entity is the world's, whoever asks for it
    QCOMPARE(int(find(_tree, visitorsCloneOfRack)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    QVERIFY(find(_tree, visitorsCloneOfOwn)->isLocalEntity());
    QCOMPARE(int(find(_tree, visitorsCloneOfOwn)->getLocalOwner()), int(entity::LocalOwner::VISITOR));
}

void WorldEntitiesTests::testWorldThread() {
    // a thread marked as a world's (the entities script engine's thread): every call on it is the world's, whether a
    // guard marked it or not, and no scope clears that; other threads stay unmarked
    bool before = true;
    bool after = false;
    bool afterScope = false;
    QUuid made;
    QUuid visitorsAsSeen;
    QThread* worldThread = QThread::create([&] {
        before = ScriptCaller::isWorld();
        ScriptCaller::markThreadAsWorld(7);
        after = ScriptCaller::isWorld();
        {
            ScriptCaller::WorldScope notWorld(false);
            afterScope = ScriptCaller::isWorld();
        }
        made = _entities->addEntity(box("made on the world's thread"), QString("local"));
        visitorsAsSeen = _entities->forWorldRead(_visitorLocal);
    });
    worldThread->start();
    QVERIFY(worldThread->wait(10000));
    delete worldThread;

    QVERIFY(!before);
    QVERIFY(after);
    QVERIFY(afterScope);
    QVERIFY(!ScriptCaller::isWorld());  // the test's own thread
    QVERIFY(!made.isNull());
    QCOMPARE(int(find(_tree, made)->getLocalOwner()), int(entity::LocalOwner::WORLD));
    QVERIFY(visitorsAsSeen.isNull());

    bool fresh = true;
    QThread* otherThread = QThread::create([&] { fresh = ScriptCaller::isWorld(); });
    otherThread->start();
    QVERIFY(otherThread->wait(10000));
    delete otherThread;
    QVERIFY(!fresh);
}

void WorldEntitiesTests::testWorldSignalDeliveries() {
    // a world's script hears an entity's signal only about the entities it may see, and a Web entity's events only
    // from the world's own; the ids as the WebAssembly host's relay carries them and as QtScript's text
    const QMetaObject* entities = &EntityScriptingInterface::staticMetaObject;
    auto held = [&](const char* signal, const QVariantList& arguments) {
        return ScriptApiPolicy::holdsBackDelivery(entities, signal, arguments);
    };
    auto id = [](const QUuid& uuid) { return QVariant::fromValue(EntityItemID(uuid)); };
    QVERIFY(ScriptApiPolicy::checksDelivery(entities, "mousePressOnEntity"));
    QVERIFY(ScriptApiPolicy::checksDelivery(entities, "hoverOverEntity"));
    QVERIFY(!ScriptApiPolicy::checksDelivery(entities, "clearingEntities"));
    QVERIFY(!ScriptApiPolicy::checksDelivery(entities, "addingWearable"));
    QVERIFY(ScriptApiPolicy::checksDelivery(&ScriptEngine::staticMetaObject, "entityScriptPreloadFinished"));
    QVERIFY(ScriptApiPolicy::holdsBackDelivery(&ScriptEngine::staticMetaObject, "entityScriptPreloadFinished",
                                               { QVariant::fromValue(EntityItemID(_visitorLocal)) }));
    QVERIFY(!ScriptApiPolicy::holdsBackDelivery(&ScriptEngine::staticMetaObject, "entityScriptPreloadFinished",
                                                { QVariant::fromValue(EntityItemID(_worldLocal)) }));
    for (const auto& hidden : { _visitorLocal, _straightLocal, _unownedLocal }) {
        QVERIFY(held("mousePressOnEntity", { id(hidden), QVariant() }));
        QVERIFY(held("hoverOverEntity", { hidden.toString(), QVariant() }));     // QtScript's form
        QVERIFY(held("addingEntity", { id(hidden) }));
        QVERIFY(held("collisionWithEntity", { id(_domain), id(hidden), QVariant() }));
        QVERIFY(held("webEventReceived", { id(hidden), QVariant("message") }));
    }
    for (const auto& seen : { _domain, _worldLocal, _avatar }) {
        QVERIFY(!held("mousePressOnEntity", { id(seen), QVariant() }));
        QVERIFY(!held("hoverOverEntity", { seen.toString(), QVariant() }));
        QVERIFY(!held("enterEntity", { id(seen) }));
    }
    QVERIFY(!held("collisionWithEntity", { id(_domain), id(_worldLocal), QVariant() }));
    // a Web entity's events: from the world's own only, not from an avatar entity it can only read
    QVERIFY(!held("webEventReceived", { id(_domain), QVariant("message") }));
    QVERIFY(!held("webEventReceived", { id(_worldLocal), QVariant("message") }));
    QVERIFY(held("webEventReceived", { id(_avatar), QVariant("message") }));
    QVERIFY(held("fromQml", { id(_avatar), QVariant("message") }));
    // an id that isn't an entity (gone already) and a signal not checked: delivered
    QVERIFY(!held("deletingEntity", { id(QUuid::createUuid()) }));
    QVERIFY(!held("clearingEntities", {}));
    // the check is the world's whatever the thread: the visitor's own scripts never go through it
    QVERIFY(!ScriptCaller::isWorld());
}

void WorldEntitiesTests::testWorldChangeErase() {
    // last: it empties the fixture's world. Leaving a world erases the domain entities, other people's avatar
    // entities and everything a world's script made (local and avatar entities); the visitor's own stay.
    const QUuid visitorHat = _entities->addEntity(box("visitor's hat, kept"), QString("avatar"));
    QUuid worldHat;
    {
        ScriptCaller::WorldScope world(true);
        worldHat = _entities->addEntity(box("world's hat, erased"), QString("avatar"));
    }
    const QVector<EntityItemID> worldsHats = _tree->getWorldsAvatarEntityIDs();
    QVERIFY(worldsHats.contains(EntityItemID(worldHat)));
    QVERIFY(!worldsHats.contains(EntityItemID(visitorHat)));
    QVERIFY(find(_tree, _visitorLocal)->isKeptOnWorldChange());
    QVERIFY(!find(_tree, _worldLocal)->isKeptOnWorldChange());
    QVERIFY(!find(_tree, worldHat)->isKeptOnWorldChange());
    QVERIFY(!find(_tree, _domain)->isKeptOnWorldChange());

    // the scripts started again in the next world's entities engine: the visitor's own, never the world's
    const QString SCRIPT = "https://example.invalid/entity.js";
    for (const auto& id : { _visitorLocal, visitorHat, _worldLocal, worldHat, _domain }) {
        find(_tree, id)->setScript(SCRIPT);
    }
    auto keptScripts = _tree->getKeptEntityIDsWithScripts();
    QCOMPARE(keptScripts.size(), 2);
    QVERIFY(keptScripts.contains(EntityItemID(_visitorLocal)));
    QVERIFY(keptScripts.contains(EntityItemID(visitorHat)));

    _tree->eraseDomainAndNonOwnedEntities();
    for (const auto& gone : { _domain, _avatar, _worldLocal, worldHat }) {
        QVERIFY2(!find(_tree, gone), qPrintable(gone.toString()));
    }
    for (const auto& kept : { _visitorLocal, _straightLocal, _unownedLocal, visitorHat }) {
        QVERIFY2(find(_tree, kept), qPrintable(kept.toString()));
    }
    QVERIFY(_tree->getWorldsAvatarEntityIDs().isEmpty());
    keptScripts = _tree->getKeptEntityIDsWithScripts();
    QCOMPARE(keptScripts.size(), 2);
    QVERIFY(keptScripts.contains(EntityItemID(_visitorLocal)));
    QVERIFY(keptScripts.contains(EntityItemID(visitorHat)));
}

void WorldEntitiesTests::testReplacedEngineIsFreed() {
    // at a world change the entities engine is replaced (EntityTreeRenderer::replaceEntitiesScriptEngine): once it
    // has finished, the engines' list lets go of it and it is freed, with whatever a world's scripts left in it
    auto scriptEngines = DependencyManager::set<ScriptEngines>(ScriptEngine::CLIENT_SCRIPT);
    auto makeEngine = [&](bool released) {
        ScriptEnginePointer engine(new WasmScriptEngine(ScriptEngine::ENTITY_CLIENT_SCRIPT, NO_SCRIPT, "about:Entities test"),
                                   &QObject::deleteLater);
        scriptEngines->addScriptEngine(engine);
        engine->setScriptEngines(scriptEngines);
        if (released) {
            scriptEngines->releaseWhenFinished(engine);
        }
        return engine;
    };
    ScriptEnginePointer released = makeEngine(true);
    ScriptEnginePointer kept = makeEngine(false);
    QWeakPointer<ScriptEngine> releasedWeak = released.toWeakRef();
    QWeakPointer<ScriptEngine> keptWeak = kept.toWeakRef();

    // as at the end of the engine's run
    emit released->finished(released->getFilename(), released);
    emit kept->finished(kept->getFilename(), kept);
    released.clear();
    kept.clear();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(releasedWeak.isNull());
    // an engine its maker runs itself, not released: still held by the list (the leak before)
    QVERIFY(!keptWeak.isNull());
    DependencyManager::destroy<ScriptEngines>();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void WorldEntitiesTests::testWorldMappingsGoWithEngine() {
    // a world's controller mappings go when that world's entities engine has stopped (removeWorldMappings with its
    // id, from EntityTreeRenderer::worldScriptsStopped); the visitor's own stay, and so do the next world's
    auto mapper = DependencyManager::set<controller::UserInputMapper>();
    QVERIFY(mapper->newMapping("visitor's mapping"));
    mapper->enableMapping("visitor's mapping");
    auto makeMapping = [&](int world, const QString& name) {
        ScriptCaller::WorldScope scope(world);
        QVERIFY(mapper->newMapping(name));
        mapper->enableMapping(name);
    };
    auto exists = [&](const QString& name) {
        // a world may not take the name of a mapping that exists and isn't its own world's
        ScriptCaller::WorldScope scope(99);
        return !mapper->newMapping(name);
    };

    makeMapping(5, "world 5's mapping");
    makeMapping(6, "world 6's mapping");
    QCOMPARE(mapper->removeWorldMappings(5), 1);
    QVERIFY(!exists("world 5's mapping"));
    QVERIFY(exists("world 6's mapping"));
    QVERIFY(exists("visitor's mapping"));
    {
        // a world switches only its own world's mappings
        ScriptCaller::WorldScope scope(7);
        mapper->enableMapping("world 6's mapping", false);
    }
    QCOMPARE(mapper->removeWorldMappings(6), 1);
    QCOMPARE(mapper->removeWorldMappings(6), 0);
    QVERIFY(exists("visitor's mapping"));

    // one a guard marked on a thread with no world of its own counts as every world's
    {
        ScriptCaller::WorldScope scope(true);
        QCOMPARE(ScriptCaller::world(), ScriptCaller::ANY_WORLD);
        QVERIFY(mapper->newMapping("any world's mapping"));
    }
    QCOMPARE(mapper->removeWorldMappings(8), 1);
    QVERIFY(exists("visitor's mapping"));
    DependencyManager::destroy<controller::UserInputMapper>();
}

void WorldEntitiesTests::testWorldIds() {
    QCOMPARE(ScriptCaller::world(), 0);
    {
        ScriptCaller::WorldScope outer(4);
        QCOMPARE(ScriptCaller::world(), 4);
        ScriptCaller::WorldScope inner(9);  // an outer scope's world stays
        QCOMPARE(ScriptCaller::world(), 4);
    }
    QCOMPARE(ScriptCaller::world(), 0);
    int onThread = 0, scopedOnThread = 0;
    QThread* worldThread = QThread::create([&] {
        ScriptCaller::markThreadAsWorld(12);
        onThread = ScriptCaller::world();
        ScriptCaller::WorldScope guard(true);  // a guard's mark on a world's own thread is that world's
        scopedOnThread = ScriptCaller::world();
    });
    worldThread->start();
    QVERIFY(worldThread->wait(5000));
    delete worldThread;
    QCOMPARE(onThread, 12);
    QCOMPARE(scopedOnThread, 12);
    QVERIFY(ScriptCaller::belongsTo(12, 12));
    QVERIFY(!ScriptCaller::belongsTo(12, 13));
    QVERIFY(ScriptCaller::belongsTo(ScriptCaller::ANY_WORLD, 13));
    QVERIFY(!ScriptCaller::belongsTo(0, 13));
}

void WorldEntitiesTests::testWorldLeft() {
    // security #32: a script of a world that was left gets nothing done: no new entity (whichever way it asks), no
    // change, no event, nothing read; another world's calls and the visitor's are untouched
    const int LEFT = 7001;
    QUuid made;
    {
        ScriptCaller::WorldScope world(LEFT);
        made = _entities->addEntity(box("made before leaving"), QString("local"));
        QVERIFY(!made.isNull());
    }
    QVERIFY(!ScriptCaller::isRetired(LEFT));
    ScriptCaller::retireWorld(LEFT);
    QVERIFY(ScriptCaller::isRetired(LEFT));
    QVERIFY(!ScriptCaller::isRetired(LEFT + 1));
    QVERIFY(!ScriptCaller::isRetired(6));  // older than the world left, never left itself
    QVERIFY(!ScriptCaller::isRetired(ScriptCaller::ANY_WORLD));
    QVERIFY(!ScriptCaller::isRetired(0));
    EntityItemProperties rename;
    rename.setName("changed after leaving");
    {
        ScriptCaller::WorldScope world(LEFT);
        QVERIFY(ScriptCaller::isRetired());
        QVERIFY(_entities->addEntity(box("after leaving"), QString("local")).isNull());
        QVERIFY(_entities->addEntity(box("domain, after leaving")).isNull());
        QVERIFY(_entities->cloneEntity(made).isNull());
        QVERIFY(_entities->editEntity(made, rename).isNull());
        QVERIFY(_entities->editEntity(_worldLocal, rename).isNull());
        _entities->deleteEntity(made);
        QVERIFY(_entities->forWorldRead(made).isNull());
        QVERIFY(_entities->readableByWorld({ made, _worldLocal }).isEmpty());
        QVERIFY(!_entities->worldMayUse(made));
        // the tree itself makes nothing for it (any other way of adding)
        EntityItemPointer straight;
        _tree->withWriteLock([&] { straight = _tree->addEntity(EntityItemID(QUuid::createUuid()), box("into the tree")); });
        QVERIFY(!straight);
    }
    QVERIFY(find(_tree, made));
    QCOMPARE(nameOf(_tree, made), QString("made before leaving"));
    QVERIFY(nameOf(_tree, _worldLocal) != QString("changed after leaving"));
    {
        ScriptCaller::WorldScope world(LEFT + 1);
        QVERIFY(!ScriptCaller::isRetired());
        QCOMPARE(_entities->forWorldRead(made), made);
        QCOMPARE(_entities->editEntity(made, rename), made);
    }
    QCOMPARE(nameOf(_tree, made), QString("changed after leaving"));
    _entities->deleteEntity(made);
    QVERIFY(!find(_tree, made));
}

void WorldEntitiesTests::cleanupTestCase() {
    _entities->setEntityTree(nullptr);
    _entities->setPacketSender(nullptr);
    _tree.reset();
    DependencyManager::destroy<EntityScriptingInterface>();
}
