//
//  EntityScriptingInterface.cpp
//  libraries/entities/src
//
//  Created by Brad Hefta-Gaub on 12/6/13.
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "EntityScriptingInterface.h"

#include "EntitySizeCheck.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/transform.hpp>

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>

#include <shared/QtHelpers.h>
#include <SharedUtil.h>
#include <SpatialParentFinder.h>
#include <AvatarHashMap.h>

#include "EntityItemID.h"
#include "EntitiesLogging.h"
#include "EntityDynamicFactoryInterface.h"
#include "EntityDynamicInterface.h"
#include "EntitySimulation.h"
#include "EntityTree.h"
#include "LightEntityItem.h"
#include "ModelEntityItem.h"
#include "QVariantGLM.h"
#include "SimulationOwner.h"
#include "ZoneEntityItem.h"
#include "WebEntityItem.h"
#include <EntityScriptClient.h>
#include <Profile.h>
#include "GrabPropertyGroup.h"
#include "ScriptCaller.h"
#include "WornChainDepth.h"
#include "WornItemNotices.h"
#include <QtCore/QSet>
#include <AvatarParentLoop.h>

#include <atomic>
#include <mutex>
#include <set>

const QString GRABBABLE_USER_DATA = "{\"grabbableKey\":{\"grabbable\":true}}";
const QString NOT_GRABBABLE_USER_DATA = "{\"grabbableKey\":{\"grabbable\":false}}";

EntityScriptingInterface::EntityScriptingInterface(bool bidOnSimulationOwnership) :
    _entityTree(nullptr), _bidOnSimulationOwnership(bidOnSimulationOwnership) {
    auto nodeList = DependencyManager::get<NodeList>();
    connect(nodeList.data(), &NodeList::isAllowedEditorChanged, this, &EntityScriptingInterface::canAdjustLocksChanged);
    connect(nodeList.data(), &NodeList::canRezChanged, this, &EntityScriptingInterface::canRezChanged);
    connect(nodeList.data(), &NodeList::canRezTmpChanged, this, &EntityScriptingInterface::canRezTmpChanged);
    connect(nodeList.data(), &NodeList::canRezCertifiedChanged, this, &EntityScriptingInterface::canRezCertifiedChanged);
    connect(nodeList.data(), &NodeList::canRezTmpCertifiedChanged, this, &EntityScriptingInterface::canRezTmpCertifiedChanged);
    connect(nodeList.data(), &NodeList::canWriteAssetsChanged, this, &EntityScriptingInterface::canWriteAssetsChanged);
    connect(nodeList.data(), &NodeList::canGetAndSetPrivateUserDataChanged, this,
            &EntityScriptingInterface::canGetAndSetPrivateUserDataChanged);

    auto& packetReceiver = nodeList->getPacketReceiver();
    packetReceiver.registerListener(PacketType::EntityScriptCallMethod, this, "handleEntityScriptCallMethodPacket", false,
                                    MessageLimit::fromNodeType(NodeType::EntityScriptServer,
                                                               message_limits::ENTITY_SCRIPT_CALL_BYTES,
                                                               message_limits::ENTITY_SCRIPT_CALL_SENDER_BYTES));
}

void EntityScriptingInterface::queueEntityMessage(PacketType packetType,
                                                  EntityItemID entityID,
                                                  const EntityItemProperties& properties) {
    getEntityPacketSender()->queueEditEntityMessage(packetType, _entityTree, entityID, properties);
}

void EntityScriptingInterface::resetActivityTracking() {
    _activityTracking.addedEntityCount = 0;
    _activityTracking.deletedEntityCount = 0;
    _activityTracking.editedEntityCount = 0;
}

bool EntityScriptingInterface::canAdjustLocks() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->isAllowedEditor();
}

bool EntityScriptingInterface::canRez() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->getThisNodeCanRez();
}

bool EntityScriptingInterface::canRezTmp() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->getThisNodeCanRezTmp();
}

bool EntityScriptingInterface::canRezCertified() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->getThisNodeCanRezCertified();
}

bool EntityScriptingInterface::canRezTmpCertified() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->getThisNodeCanRezTmpCertified();
}

bool EntityScriptingInterface::canWriteAssets() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->getThisNodeCanWriteAssets();
}

bool EntityScriptingInterface::canReplaceContent() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->getThisNodeCanReplaceContent();
}

bool EntityScriptingInterface::canGetAndSetPrivateUserData() {
    auto nodeList = DependencyManager::get<NodeList>();
    return nodeList->getThisNodeCanGetAndSetPrivateUserData();
}

void EntityScriptingInterface::setEntityTree(EntityTreePointer elementTree) {
    if (_entityTree) {
        disconnect(_entityTree.get(), &EntityTree::addingEntityPointer, this, &EntityScriptingInterface::onAddingEntity);
        disconnect(_entityTree.get(), &EntityTree::deletingEntityPointer, this, &EntityScriptingInterface::onDeletingEntity);
        disconnect(_entityTree.get(), &EntityTree::addingEntity, this, &EntityScriptingInterface::addingEntity);
        disconnect(_entityTree.get(), &EntityTree::deletingEntity, this, &EntityScriptingInterface::deletingEntity);
        disconnect(_entityTree.get(), &EntityTree::clearingEntities, this, &EntityScriptingInterface::clearingEntities);
    }

    _entityTree = elementTree;

    if (_entityTree) {
        connect(_entityTree.get(), &EntityTree::addingEntityPointer, this, &EntityScriptingInterface::onAddingEntity,
                Qt::DirectConnection);
        connect(_entityTree.get(), &EntityTree::deletingEntityPointer, this, &EntityScriptingInterface::onDeletingEntity,
                Qt::DirectConnection);
        connect(_entityTree.get(), &EntityTree::addingEntity, this, &EntityScriptingInterface::addingEntity);
        connect(_entityTree.get(), &EntityTree::deletingEntity, this, &EntityScriptingInterface::deletingEntity);
        connect(_entityTree.get(), &EntityTree::clearingEntities, this, &EntityScriptingInterface::clearingEntities);
    }
}

EntityItemProperties convertPropertiesToScriptSemantics(const EntityItemProperties& entitySideProperties,
                                                        bool scalesWithParent) {
    // In EntityTree code, properties.position and properties.rotation are relative to the parent.  In javascript,
    // they are in world-space.  The local versions are put into localPosition and localRotation and position and
    // rotation are converted from local to world space.
    EntityItemProperties scriptSideProperties = entitySideProperties;
    scriptSideProperties.setLocalPosition(entitySideProperties.getPosition());
    scriptSideProperties.setLocalRotation(entitySideProperties.getRotation());
    scriptSideProperties.setLocalVelocity(entitySideProperties.getVelocity());
    scriptSideProperties.setLocalAngularVelocity(entitySideProperties.getAngularVelocity());
    scriptSideProperties.setLocalDimensions(entitySideProperties.getDimensions());

    bool success;
    glm::vec3 worldPosition =
        SpatiallyNestable::localToWorld(entitySideProperties.getPosition(), entitySideProperties.getParentID(),
                                        entitySideProperties.getParentJointIndex(), scalesWithParent, success);
    glm::quat worldRotation =
        SpatiallyNestable::localToWorld(entitySideProperties.getRotation(), entitySideProperties.getParentID(),
                                        entitySideProperties.getParentJointIndex(), scalesWithParent, success);
    glm::vec3 worldVelocity =
        SpatiallyNestable::localToWorldVelocity(entitySideProperties.getVelocity(), entitySideProperties.getParentID(),
                                                entitySideProperties.getParentJointIndex(), scalesWithParent, success);
    glm::vec3 worldAngularVelocity =
        SpatiallyNestable::localToWorldAngularVelocity(entitySideProperties.getAngularVelocity(),
                                                       entitySideProperties.getParentID(),
                                                       entitySideProperties.getParentJointIndex(), scalesWithParent, success);
    glm::vec3 worldDimensions =
        SpatiallyNestable::localToWorldDimensions(entitySideProperties.getDimensions(), entitySideProperties.getParentID(),
                                                  entitySideProperties.getParentJointIndex(), scalesWithParent, success);

    scriptSideProperties.setPosition(worldPosition);
    scriptSideProperties.setRotation(worldRotation);
    scriptSideProperties.setVelocity(worldVelocity);
    scriptSideProperties.setAngularVelocity(worldAngularVelocity);
    scriptSideProperties.setDimensions(worldDimensions);

    return scriptSideProperties;
}

// TODO: this method looks expensive and should take properties by reference, update it, and return void
EntityItemProperties convertPropertiesFromScriptSemantics(const EntityItemProperties& scriptSideProperties,
                                                          bool scalesWithParent) {
    // convert position and rotation properties from world-space to local, unless localPosition and localRotation
    // are set.  If they are set, they overwrite position and rotation.
    EntityItemProperties entitySideProperties = scriptSideProperties;
    bool success;

    if (scriptSideProperties.localPositionChanged()) {
        entitySideProperties.setPosition(scriptSideProperties.getLocalPosition());
    } else if (scriptSideProperties.positionChanged()) {
        glm::vec3 localPosition =
            SpatiallyNestable::worldToLocal(entitySideProperties.getPosition(), entitySideProperties.getParentID(),
                                            entitySideProperties.getParentJointIndex(), scalesWithParent, success);
        entitySideProperties.setPosition(localPosition);
    }

    if (scriptSideProperties.localRotationChanged()) {
        entitySideProperties.setRotation(scriptSideProperties.getLocalRotation());
    } else if (scriptSideProperties.rotationChanged()) {
        glm::quat localRotation =
            SpatiallyNestable::worldToLocal(entitySideProperties.getRotation(), entitySideProperties.getParentID(),
                                            entitySideProperties.getParentJointIndex(), scalesWithParent, success);
        entitySideProperties.setRotation(localRotation);
    }

    if (scriptSideProperties.localVelocityChanged()) {
        entitySideProperties.setVelocity(scriptSideProperties.getLocalVelocity());
    } else if (scriptSideProperties.velocityChanged()) {
        glm::vec3 localVelocity =
            SpatiallyNestable::worldToLocalVelocity(entitySideProperties.getVelocity(), entitySideProperties.getParentID(),
                                                    entitySideProperties.getParentJointIndex(), scalesWithParent, success);
        entitySideProperties.setVelocity(localVelocity);
    }

    if (scriptSideProperties.localAngularVelocityChanged()) {
        entitySideProperties.setAngularVelocity(scriptSideProperties.getLocalAngularVelocity());
    } else if (scriptSideProperties.angularVelocityChanged()) {
        glm::vec3 localAngularVelocity =
            SpatiallyNestable::worldToLocalAngularVelocity(entitySideProperties.getAngularVelocity(),
                                                           entitySideProperties.getParentID(),
                                                           entitySideProperties.getParentJointIndex(), scalesWithParent,
                                                           success);
        entitySideProperties.setAngularVelocity(localAngularVelocity);
    }

    if (scriptSideProperties.localDimensionsChanged()) {
        entitySideProperties.setDimensions(scriptSideProperties.getLocalDimensions());
    } else if (scriptSideProperties.dimensionsChanged()) {
        glm::vec3 localDimensions =
            SpatiallyNestable::worldToLocalDimensions(entitySideProperties.getDimensions(), entitySideProperties.getParentID(),
                                                      entitySideProperties.getParentJointIndex(), scalesWithParent, success);
        entitySideProperties.setDimensions(localDimensions);
    }

    return entitySideProperties;
}

void synchronizeSpatialKey(const GrabPropertyGroup& grabProperties, QJsonObject& grabbableKey, bool& userDataChanged) {
    if (grabProperties.equippableLeftPositionChanged() || grabProperties.equippableRightPositionChanged() ||
        grabProperties.equippableRightRotationChanged() || grabProperties.equippableIndicatorURLChanged() ||
        grabProperties.equippableIndicatorScaleChanged() || grabProperties.equippableIndicatorOffsetChanged()) {
        QJsonObject spatialKey = grabbableKey["spatialKey"].toObject();

        if (grabProperties.equippableLeftPositionChanged()) {
            if (grabProperties.getEquippableLeftPosition() == INITIAL_LEFT_EQUIPPABLE_POSITION) {
                spatialKey.remove("leftRelativePosition");
            } else {
                spatialKey["leftRelativePosition"] =
                    QJsonValue::fromVariant(vec3ToQMap(grabProperties.getEquippableLeftPosition()));
            }
        }
        if (grabProperties.equippableRightPositionChanged()) {
            if (grabProperties.getEquippableRightPosition() == INITIAL_RIGHT_EQUIPPABLE_POSITION) {
                spatialKey.remove("rightRelativePosition");
            } else {
                spatialKey["rightRelativePosition"] =
                    QJsonValue::fromVariant(vec3ToQMap(grabProperties.getEquippableRightPosition()));
            }
        }
        if (grabProperties.equippableLeftRotationChanged()) {
            spatialKey["relativeRotation"] = QJsonValue::fromVariant(quatToQMap(grabProperties.getEquippableLeftRotation()));
        } else if (grabProperties.equippableRightRotationChanged()) {
            spatialKey["relativeRotation"] = QJsonValue::fromVariant(quatToQMap(grabProperties.getEquippableRightRotation()));
        }

        grabbableKey["spatialKey"] = spatialKey;
        userDataChanged = true;
    }
}

void synchronizeGrabbableKey(const GrabPropertyGroup& grabProperties, QJsonObject& userData, bool& userDataChanged) {
    if (grabProperties.triggerableChanged() || grabProperties.grabbableChanged() ||
        grabProperties.grabFollowsControllerChanged() || grabProperties.grabKinematicChanged() ||
        grabProperties.equippableChanged() || grabProperties.equippableLeftPositionChanged() ||
        grabProperties.equippableRightPositionChanged() || grabProperties.equippableRightRotationChanged()) {
        QJsonObject grabbableKey = userData["grabbableKey"].toObject();

        if (grabProperties.triggerableChanged()) {
            if (grabProperties.getTriggerable()) {
                grabbableKey["triggerable"] = true;
            } else {
                grabbableKey.remove("triggerable");
            }
        }
        if (grabProperties.grabbableChanged()) {
            if (grabProperties.getGrabbable()) {
                grabbableKey.remove("grabbable");
            } else {
                grabbableKey["grabbable"] = false;
            }
        }
        if (grabProperties.grabFollowsControllerChanged()) {
            if (grabProperties.getGrabFollowsController()) {
                grabbableKey.remove("ignoreIK");
            } else {
                grabbableKey["ignoreIK"] = false;
            }
        }
        if (grabProperties.grabKinematicChanged()) {
            if (grabProperties.getGrabKinematic()) {
                grabbableKey.remove("kinematic");
            } else {
                grabbableKey["kinematic"] = false;
            }
        }
        if (grabProperties.equippableChanged()) {
            if (grabProperties.getEquippable()) {
                grabbableKey["equippable"] = true;
            } else {
                grabbableKey.remove("equippable");
            }
        }

        if (grabbableKey.contains("spatialKey")) {
            synchronizeSpatialKey(grabProperties, grabbableKey, userDataChanged);
        }

        userData["grabbableKey"] = grabbableKey;
        userDataChanged = true;
    }
}

void synchronizeGrabJoints(const GrabPropertyGroup& grabProperties, QJsonObject& joints) {
    QJsonArray rightHand = joints["RightHand"].toArray();
    QJsonObject rightHandPosition = rightHand.size() > 0 ? rightHand[0].toObject() : QJsonObject();
    QJsonObject rightHandRotation = rightHand.size() > 1 ? rightHand[1].toObject() : QJsonObject();
    QJsonArray leftHand = joints["LeftHand"].toArray();
    QJsonObject leftHandPosition = leftHand.size() > 0 ? leftHand[0].toObject() : QJsonObject();
    QJsonObject leftHandRotation = leftHand.size() > 1 ? leftHand[1].toObject() : QJsonObject();

    if (grabProperties.equippableLeftPositionChanged()) {
        leftHandPosition = QJsonValue::fromVariant(vec3ToQMap(grabProperties.getEquippableLeftPosition())).toObject();
    }
    if (grabProperties.equippableRightPositionChanged()) {
        rightHandPosition = QJsonValue::fromVariant(vec3ToQMap(grabProperties.getEquippableRightPosition())).toObject();
    }
    if (grabProperties.equippableLeftRotationChanged()) {
        leftHandRotation = QJsonValue::fromVariant(quatToQMap(grabProperties.getEquippableLeftRotation())).toObject();
    }
    if (grabProperties.equippableRightRotationChanged()) {
        rightHandRotation = QJsonValue::fromVariant(quatToQMap(grabProperties.getEquippableRightRotation())).toObject();
    }

    rightHand = QJsonArray();
    rightHand.append(rightHandPosition);
    rightHand.append(rightHandRotation);
    joints["RightHand"] = rightHand;
    leftHand = QJsonArray();
    leftHand.append(leftHandPosition);
    leftHand.append(leftHandRotation);
    joints["LeftHand"] = leftHand;
}

void synchronizeEquipHotspot(const GrabPropertyGroup& grabProperties, QJsonObject& userData, bool& userDataChanged) {
    if (grabProperties.equippableLeftPositionChanged() || grabProperties.equippableRightPositionChanged() ||
        grabProperties.equippableRightRotationChanged() || grabProperties.equippableIndicatorURLChanged() ||
        grabProperties.equippableIndicatorScaleChanged() || grabProperties.equippableIndicatorOffsetChanged()) {
        QJsonArray equipHotspots = userData["equipHotspots"].toArray();
        QJsonObject equipHotspot = equipHotspots[0].toObject();
        QJsonObject joints = equipHotspot["joints"].toObject();

        synchronizeGrabJoints(grabProperties, joints);

        if (grabProperties.equippableIndicatorURLChanged()) {
            equipHotspot["modelURL"] = grabProperties.getEquippableIndicatorURL();
        }
        if (grabProperties.equippableIndicatorScaleChanged()) {
            QJsonObject scale = QJsonValue::fromVariant(vec3ToQMap(grabProperties.getEquippableIndicatorScale())).toObject();
            equipHotspot["radius"] = scale;
            equipHotspot["modelScale"] = scale;
        }
        if (grabProperties.equippableIndicatorOffsetChanged()) {
            equipHotspot["position"] =
                QJsonValue::fromVariant(vec3ToQMap(grabProperties.getEquippableIndicatorOffset())).toObject();
        }

        equipHotspot["joints"] = joints;
        equipHotspots = QJsonArray();
        equipHotspots.append(equipHotspot);
        userData["equipHotspots"] = equipHotspots;
        userDataChanged = true;
    }
}

void synchronizeWearable(const GrabPropertyGroup& grabProperties, QJsonObject& userData, bool& userDataChanged) {
    if (grabProperties.equippableLeftPositionChanged() || grabProperties.equippableRightPositionChanged() ||
        grabProperties.equippableRightRotationChanged() || grabProperties.equippableIndicatorURLChanged() ||
        grabProperties.equippableIndicatorScaleChanged() || grabProperties.equippableIndicatorOffsetChanged()) {
        QJsonObject wearable = userData["wearable"].toObject();
        QJsonObject joints = wearable["joints"].toObject();

        synchronizeGrabJoints(grabProperties, joints);

        wearable["joints"] = joints;
        userData["wearable"] = wearable;
        userDataChanged = true;
    }
}

void synchronizeEditedGrabProperties(EntityItemProperties& properties, const QString& previousUserdata) {
    // After sufficient warning to content creators, we should be able to remove this.

    if (properties.grabbingRelatedPropertyChanged()) {
        // This edit touches a new-style grab property, so make userData agree...
        GrabPropertyGroup& grabProperties = properties.getGrab();

        bool userDataChanged{ false };

        // if the edit changed userData, use the updated version coming along with the edit.  If not, use
        // what was already in the entity.
        QByteArray userDataString;
        if (properties.userDataChanged()) {
            userDataString = properties.getUserData().toUtf8();
        } else {
            userDataString = previousUserdata.toUtf8();
            ;
        }
        QJsonObject userData = QJsonDocument::fromJson(userDataString).object();

        if (userData.contains("grabbableKey")) {
            synchronizeGrabbableKey(grabProperties, userData, userDataChanged);
        }
        if (userData.contains("equipHotspots")) {
            synchronizeEquipHotspot(grabProperties, userData, userDataChanged);
        }
        if (userData.contains("wearable")) {
            synchronizeWearable(grabProperties, userData, userDataChanged);
        }

        if (userDataChanged) {
            properties.setUserData(QJsonDocument(userData).toJson());
        }

    } else if (properties.userDataChanged()) {
        // This edit touches userData (and doesn't touch a new-style grab property).  Check for grabbableKey in the
        // userdata and make the new-style grab properties agree
        convertGrabUserDataToProperties(properties);
    }
}

namespace {

// The visitor's own worn items as the worn limits read them (WornChainDepth.h): every own worn item in this app's tree
// counts. Look-ups only, never the tree's own lock (as treeOutsideParent). The walk under an item stops once it is past
// either limit, within a level as soon as the count is past, which is all the rule needs to say no.
AcceptedWornItems ownWornItemsOf(const EntityTreePointer& tree) {
    AcceptedWornItems accepted;
    accepted.parentOf = [tree](const QUuid& id, QUuid& parentID) {
        if (!tree || id.isNull()) {
            return false;
        }
        EntityItemPointer entity = tree->findEntityByEntityItemID(EntityItemID(id));
        if (!entity || !entity->isMyAvatarEntity()) {
            return false;
        }
        parentID = entity->getParentID();
        return true;
    };
    accepted.under = [tree](const QUuid& id, int& countUnder, int& levelsUnder) {
        countUnder = 0;
        levelsUnder = 0;
        if (!tree || id.isNull()) {
            return;
        }
        EntityItemPointer top = tree->findEntityByEntityItemID(EntityItemID(id));
        if (!top) {
            return;
        }
        QSet<QUuid> seen { id };
        QList<SpatiallyNestablePointer> level { top };
        while (!level.isEmpty() && countUnder <= MAX_WORN_ITEMS_UNDER_ONE && levelsUnder <= MAX_WORN_CHAIN_DEPTH) {
            QList<SpatiallyNestablePointer> next;
            bool pastCount = false;
            for (const SpatiallyNestablePointer& nestable : level) {
                for (const SpatiallyNestablePointer& child : nestable->getChildren()) {
                    if (!child || child->getNestableType() != NestableType::Entity || seen.contains(child->getID())) {
                        continue;
                    }
                    if (!std::static_pointer_cast<EntityItem>(child)->isMyAvatarEntity()) {
                        continue;
                    }
                    seen.insert(child->getID());
                    next.push_back(child);
                    if (countUnder + (int)next.size() > MAX_WORN_ITEMS_UNDER_ONE) {
                        pastCount = true;  // past the limit already: the rule needs no more of this level
                        break;
                    }
                }
                if (pastCount) {
                    break;
                }
            }
            if (next.isEmpty()) {
                break;
            }
            ++levelsUnder;
            countUnder += next.size();
            level = next;
        }
    };
    return accepted;
}

// whether a judgement says the worn item doesn't go on, and why, for the notice
bool pastWornLimits(WornFit fit, WornItemNotices::Reason& reason) {
    if (fit == WornFit::TooDeep) {
        reason = WornItemNotices::Reason::TooDeep;
        return true;
    }
    if (fit == WornFit::TooMany) {
        reason = WornItemNotices::Reason::TooMany;
        return true;
    }
    return false;
}

// The parents refused for making a parenting loop that were logged: one line for each entity, in a set of its own so
// that the size check's lines and these never fill each other's room. Full, it logs no more, as the size check's set
// does, so no run of refusals writes to the log without end (the notice still goes every time). New entities have no
// id yet: their line comes no more than once in a few seconds.
std::mutex parentLoopReportedMutex;
std::set<QUuid> parentLoopReported;
const size_t MAX_PARENT_LOOP_REPORTED = 1000;
std::atomic<quint64> lastParentLoopAddReported { 0 };
const quint64 PARENT_LOOP_ADD_REPORT_EVERY_USECS = 5 * USECS_PER_SECOND;

// Logs that an add (`entityID` null) or an edit was refused for a parent that would make a parenting loop, with the
// rule only, and tells EntitySizeNotices as one more kind of refusal (its property "parentID", no size), so Build mode
// shows the person's own refusals on its status line and a world's script's stay in the log.
void reportParentLoopRefusal(const QUuid& entityID) {
    const bool isAdd = entityID.isNull();
    bool log = true;
    if (isAdd) {
        const quint64 now = usecTimestampNow();
        quint64 last = lastParentLoopAddReported.load();
        log = (last == 0 || now - last >= PARENT_LOOP_ADD_REPORT_EVERY_USECS) &&
            lastParentLoopAddReported.compare_exchange_strong(last, now);
    } else {
        std::lock_guard<std::mutex> lock(parentLoopReportedMutex);
        log = parentLoopReported.size() < MAX_PARENT_LOOP_REPORTED && parentLoopReported.insert(entityID).second;
    }
    if (log) {
        qCWarning(entities).noquote() << (isAdd ? "add of a new entity" : "edit of an entity")
            << "refused before it was applied: its parent would make a parenting loop";
    }
    emit EntitySizeNotices::instance()->refused(entityID, QString("parentID"), 0, 0,
                                                EntityScriptingInterface::parentingLoopSentence(),
                                                ScriptCaller::isWorld());
}

}  // namespace

bool EntityScriptingInterface::wouldMakeParentingLoop(const QUuid& entityID, const QUuid& parentID) const {
    if (parentID.isNull()) {
        return false;
    }
    // each step finds the thing by its id (an entity, or an avatar: AVATAR_SELF_ID and my session id are my avatar) and
    // reads only its parent's id: no transform and no parent pointer, so a loop already there is never walked through
    static const avatar_parent_loop::ParentOf parentOf = [](const QUuid& id, bool& found) {
        found = false;
        SpatiallyNestablePointer nestable = SpatiallyNestable::findByID(id, found);
        found = found && nestable;
        return found ? nestable->getParentID() : QUuid();
    };
    QVector<QUuid> targets;
    if (!entityID.isNull()) {
        targets << entityID;
    }
    return avatar_parent_loop::reachesAny(parentID, targets, parentOf);
}

QString EntityScriptingInterface::parentingLoopSentence() {
    // mary's words (11-29): what a person can see, not the structure
    return QString("Can't use that parent: it already moves with this entity. Nothing changed.");
}

QUuid EntityScriptingInterface::addEntityInternal(const EntityItemProperties& properties, entity::HostType entityHostType) {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    if (ScriptCaller::isRetired()) {
        ScriptCaller::logRetiredRefusal("Entities", "addEntity");
        return QUuid();
    }
    if (properties.parentIDChanged() && !worldMayParentTo(properties.getParentID(), "addEntity")) {
        return QUuid();
    }
    // a new entity has no children, so only a chain of parents past the steps refuses it: the whole add, since without
    // its parent its local place would be taken as a world one. The walk holds no tree or avatar lock (it takes and
    // releases their read locks itself)
    if (properties.parentIDChanged() && wouldMakeParentingLoop(QUuid(), properties.getParentID())) {
        reportParentLoopRefusal(QUuid());
        return QUuid();
    }

    _activityTracking.addedEntityCount++;

    EntityItemProperties propertiesWithSimID = properties;
    propertiesWithSimID.setEntityHostType(entityHostType);
    if (entityHostType == entity::HostType::AVATAR) {
        // only allow adding our own avatar entities from script
        propertiesWithSimID.setOwningAvatarID(AVATAR_SELF_ID);
    } else if (entityHostType == entity::HostType::LOCAL) {
        // For now, local entities are always collisionless
        // TODO: create a separate, local physics simulation that just handles local entities (and MyAvatar?)
        propertiesWithSimID.setCollisionless(true);
    }

    // the created time will be set in EntityTree::addEntity by recordCreationTime()
    auto nodeList = DependencyManager::get<NodeList>();
    auto sessionID = nodeList->getSessionUUID();
    propertiesWithSimID.setLastEditedBy(sessionID);

    bool scalesWithParent = propertiesWithSimID.getScalesWithParent();

    propertiesWithSimID = convertPropertiesFromScriptSemantics(propertiesWithSimID, scalesWithParent);
    propertiesWithSimID.setDimensionsInitialized(properties.dimensionsChanged());
    synchronizeEditedGrabProperties(propertiesWithSimID, QString());

    // a value too big for the world: refused before the entity is made, here as on the entity server
    if (entityHostType == entity::HostType::DOMAIN) {
        EntitySizeProblem problem = EntitySizeCheck::findProblem(propertiesWithSimID.getType(), propertiesWithSimID);
        if (!problem.isEmpty()) {
            EntitySizeCheck::reportRefusal(problem, QUuid(), true);
            return QUuid();
        }
    } else if (entityHostType == entity::HostType::AVATAR &&
               !EntitySizeCheck::wornItemFits(propertiesWithSimID.getType(), propertiesWithSimID)) {
        // a worn item holding more than an avatar can carry is not made: no one else would ever see it
        EntitySizeCheck::reportWornItemRefusal(QUuid());
        return QUuid();
    }

    // a worn item past the worn limits is not made: what the wearer sees stays what everyone else sees. A parent that
    // isn't the avatar or one of its own worn items is left to the avatar mixer, as before.
    if (entityHostType == entity::HostType::AVATAR && _entityTree) {
        WornItemNotices::Reason reason;
        if (pastWornLimits(judgeWornChange(sessionID, QUuid::createUuid(), propertiesWithSimID.getParentID(),
                                           ownWornItemsOf(_entityTree)),
                           reason)) {
            WornItemNotices::instance()->report(WornItemNotices::Action::Wear, reason);
            return QUuid();
        }
    }

    EntityItemID id;
    // If we have a local entity tree set, then also update it.
    bool success = addLocalEntityCopy(propertiesWithSimID, id);

    // queue the packet
    if (success) {
        queueEntityMessage(PacketType::EntityAdd, id, propertiesWithSimID);
        return id;
    } else {
        return QUuid();
    }
}

namespace {

// What a world's script may do with an entity it names (security #28).
enum class WorldReach { FULL, READ, HIDDEN };

WorldReach worldReachOf(const EntityItem& entity) {
    switch (entity.getEntityHostType()) {
        case entity::HostType::DOMAIN:
            return WorldReach::FULL;
        case entity::HostType::AVATAR:
            // the world may change the avatar entities a world's script made; others' and the visitor's own it reads
            return entity.getLocalOwner() == entity::LocalOwner::WORLD ? WorldReach::FULL : WorldReach::READ;
        case entity::HostType::LOCAL:
        default:
            // fail closed: only a local entity recorded as a world's script's is the world's
            return entity.getLocalOwner() == entity::LocalOwner::WORLD ? WorldReach::FULL : WorldReach::HIDDEN;
    }
}

void logWorldRefusal(const char* method, const char* what) {
    // once per method on this thread (each engine runs on its own thread): a world's script may call in a loop
    thread_local QSet<const char*> said;
    if (!said.contains(method)) {
        said.insert(method);
        qCWarning(entities).nospace() << "Entities." << method << ": a world's script may not " << what
                                      << "; refused (shown once)";
    }
}

} // namespace

QUuid EntityScriptingInterface::forWorldRead(const QUuid& id) const {
    if (!ScriptCaller::isWorld() || id.isNull()) {
        return id;
    }
    if (ScriptCaller::isRetired()) {
        ScriptCaller::logRetiredRefusal("Entities", "read");
        return QUuid();
    }
    if (!_entityTree) {
        return id;
    }
    EntityItemPointer entity;
    _entityTree->withReadLock([&] { entity = _entityTree->findEntityByEntityItemID(id); });
    return (entity && worldReachOf(*entity) == WorldReach::HIDDEN) ? QUuid() : id;
}

QVector<QUuid> EntityScriptingInterface::readableByWorld(const QVector<QUuid>& ids) const {
    if (!ScriptCaller::isWorld() || ids.isEmpty()) {
        return ids;
    }
    if (ScriptCaller::isRetired()) {
        ScriptCaller::logRetiredRefusal("Entities", "find");
        return QVector<QUuid>();
    }
    if (!_entityTree) {
        return ids;
    }
    QVector<QUuid> readable;
    readable.reserve(ids.size());
    _entityTree->withReadLock([&] {
        for (const auto& id : ids) {
            EntityItemPointer entity = _entityTree->findEntityByEntityItemID(id);
            if (!entity || worldReachOf(*entity) != WorldReach::HIDDEN) {
                readable.push_back(id);
            }
        }
    });
    return readable;
}

bool EntityScriptingInterface::worldMayUse(const QUuid& id) const {
    if (!ScriptCaller::isWorld()) {
        return true;
    }
    if (ScriptCaller::isRetired()) {
        return false;
    }
    if (!_entityTree || id.isNull()) {
        return true;
    }
    EntityItemPointer entity;
    _entityTree->withReadLock([&] { entity = _entityTree->findEntityByEntityItemID(id); });
    return !entity || worldReachOf(*entity) == WorldReach::FULL;
}

bool EntityScriptingInterface::worldMayChange(const QUuid& id, const char* method) const {
    if (worldMayUse(id)) {
        return true;
    }
    if (ScriptCaller::isRetired()) {
        ScriptCaller::logRetiredRefusal("Entities", method);
    } else {
        logWorldRefusal(method, "change the visitor's own entities or the app's");
    }
    return false;
}

bool EntityScriptingInterface::worldMaySend(const QUuid& id, const char* method) const {
    if (worldMayUse(id)) {
        return true;
    }
    if (ScriptCaller::isRetired()) {
        ScriptCaller::logRetiredRefusal("Entities", method);
    } else {
        logWorldRefusal(method, "send events or messages into an entity that isn't the world's");
    }
    return false;
}

// The pointer event a send passes on. A move into a Web entity keeps its held buttons only when the app or the
// visitor's own scripts send it; from other senders it arrives as a plain move, with no button held. The event's type
// is the sender's, whichever send carries it: every send that reaches a page passes its event through here.
static PointerEvent sentPointerEvent(const EntityTreePointer& tree, const QUuid& id, const PointerEvent& event) {
    if (!ScriptCaller::isWorld() || event.getType() != PointerEvent::Move ||
        (event.getButtons() == PointerEvent::NoButtons && event.getButton() == PointerEvent::NoButtons) || !tree) {
        return event;
    }
    EntityItemPointer entity;
    tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(id); });  // a look-up only, under the lock
    if (!entity || entity->getType() != EntityTypes::Web) {
        return event;
    }
    PointerEvent plain(event.getType(), event.getID(), event.getPos2D(), event.getPos3D(), event.getNormal(),
                       event.getDirection(), PointerEvent::NoButtons, PointerEvent::NoButtons,
                       event.getKeyboardModifiers());
    plain.setShouldFocus(event.shouldFocus());
    plain.setMoveOnHoverLeave(event.sendMoveOnHoverLeave());
    return plain;
}

bool EntityScriptingInterface::worldMayParentTo(const QUuid& parentID, const char* method) const {
    if (!forWorldRead(parentID).isNull() || parentID.isNull()) {
        return true;
    }
    logWorldRefusal(method, "attach things to the visitor's own entities or the app's");
    return false;
}

bool EntityScriptingInterface::addLocalEntityCopy(EntityItemProperties& properties, EntityItemID& id, bool isClone) {
    bool success = true;
    id = EntityItemID(QUuid::createUuid());

    if (_entityTree) {
        _entityTree->withWriteLock([&] {
            EntityItemPointer entity = _entityTree->addEntity(id, properties, isClone);
            if (entity) {
                if (properties.queryAACubeRelatedPropertyChanged()) {
                    // due to parenting, the server may not know where something is in world-space, so include the bounding cube.
                    bool success;
                    AACube queryAACube = entity->getQueryAACube(success);
                    if (success) {
                        properties.setQueryAACube(queryAACube);
                    }
                }

                entity->setLastBroadcast(usecTimestampNow());
                // since we're creating this object we will immediately volunteer to own its simulation
                entity->upgradeScriptSimulationPriority(VOLUNTEER_SIMULATION_PRIORITY);
                properties.setLastEdited(entity->getLastEdited());
            } else {
                qCDebug(entities) << "script failed to add new Entity to local Octree";
                success = false;
            }
        });
    }

    return success;
}

QUuid EntityScriptingInterface::addModelEntity(const QString& name,
                                               const QString& modelUrl,
                                               const QString& textures,
                                               const QString& shapeType,
                                               bool dynamic,
                                               bool collisionless,
                                               bool grabbable,
                                               const glm::vec3& position,
                                               const glm::vec3& gravity) {
    _activityTracking.addedEntityCount++;

    EntityItemProperties properties;
    properties.setType(EntityTypes::Model);
    properties.setName(name);
    properties.setModelURL(modelUrl);
    properties.setShapeTypeFromString(shapeType);
    properties.setDynamic(dynamic);
    properties.setCollisionless(collisionless);
    properties.setUserData(grabbable ? GRABBABLE_USER_DATA : NOT_GRABBABLE_USER_DATA);
    properties.setPosition(position);
    properties.setGravity(gravity);
    if (!textures.isEmpty()) {
        properties.setTextures(textures);
    }

    auto nodeList = DependencyManager::get<NodeList>();
    auto sessionID = nodeList->getSessionUUID();
    properties.setLastEditedBy(sessionID);

    return addEntity(properties);
}

QUuid EntityScriptingInterface::cloneEntity(const QUuid& entityIDToCloneAsNamed) {
    const QUuid entityIDToClone = forWorldRead(entityIDToCloneAsNamed);  // hidden from a world's script: as if it didn't exist
    if (entityIDToClone.isNull()) {
        return QUuid();
    }
    EntityItemID newEntityID;
    EntityItemProperties properties = getEntityProperties(entityIDToClone);
    bool cloneAvatarEntity = properties.getCloneAvatarEntity();
    properties.convertToCloneProperties(entityIDToClone);

    // a copy is the visitor's own only when its original is; anything else is the world's, whoever asks for it
    bool originMadeByWorld = true;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            originMadeByWorld = EntityTree::CopyOfWorldEntity::originIsWorlds(
                _entityTree->findEntityByEntityItemID(entityIDToClone));
        });
    }
    EntityTree::CopyOfWorldEntity copy(originMadeByWorld);

    if (properties.getEntityHostType() == entity::HostType::LOCAL) {
        // Local entities are only cloned locally
        return addEntityInternal(properties, entity::HostType::LOCAL);
    } else if (cloneAvatarEntity) {
        return addEntityInternal(properties, entity::HostType::AVATAR);
    } else {
        // setLastEdited timestamp to 0 to ensure this entity gets updated with the properties
        // from the server-created entity, don't change this unless you know what you are doing
        properties.setLastEdited(0);
        bool success = addLocalEntityCopy(properties, newEntityID, true);
        if (success) {
            getEntityPacketSender()->queueCloneEntityMessage(entityIDToClone, newEntityID);
            return newEntityID;
        } else {
            return QUuid();
        }
    }
}

EntityItemProperties EntityScriptingInterface::getEntityProperties(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    const EntityPropertyFlags noSpecificProperties;
    return getEntityProperties(entityID, noSpecificProperties);
}

EntityItemProperties EntityScriptingInterface::getEntityProperties(const QUuid& entityIDAsNamed,
                                                                   EntityPropertyFlags desiredProperties) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    PROFILE_RANGE(script_entities, __FUNCTION__);

    bool scalesWithParent{ false };
    EntityItemProperties results;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            EntityItemPointer entity = _entityTree->findEntityByEntityItemID(EntityItemID(entityID));
            if (entity) {
                scalesWithParent = entity->getScalesWithParent();
                if (desiredProperties.getHasProperty(PROP_POSITION) || desiredProperties.getHasProperty(PROP_ROTATION) ||
                    desiredProperties.getHasProperty(PROP_LOCAL_POSITION) ||
                    desiredProperties.getHasProperty(PROP_LOCAL_ROTATION) ||
                    desiredProperties.getHasProperty(PROP_LOCAL_VELOCITY) ||
                    desiredProperties.getHasProperty(PROP_LOCAL_ANGULAR_VELOCITY) ||
                    desiredProperties.getHasProperty(PROP_LOCAL_DIMENSIONS)) {
                    // if we are explicitly getting position or rotation, we need parent information to make sense of them.
                    desiredProperties.setHasProperty(PROP_PARENT_ID);
                    desiredProperties.setHasProperty(PROP_PARENT_JOINT_INDEX);
                }

                if (desiredProperties.isEmpty()) {
                    // these are left out of EntityItem::getEntityProperties so that localPosition and localRotation
                    // don't end up in json saves, etc.  We still want them here, though.
                    EncodeBitstreamParams params;  // unknown
                    desiredProperties = entity->getEntityProperties(params);
                    desiredProperties.setHasProperty(PROP_LOCAL_POSITION);
                    desiredProperties.setHasProperty(PROP_LOCAL_ROTATION);
                    desiredProperties.setHasProperty(PROP_LOCAL_VELOCITY);
                    desiredProperties.setHasProperty(PROP_LOCAL_ANGULAR_VELOCITY);
                    desiredProperties.setHasProperty(PROP_LOCAL_DIMENSIONS);
                }

                results = entity->getProperties(desiredProperties);
            }
        });
    }

    return convertPropertiesToScriptSemantics(results, scalesWithParent);
}

struct EntityPropertiesResult {
    EntityPropertiesResult(const EntityItemProperties& properties, bool scalesWithParent) :
        properties(properties), scalesWithParent(scalesWithParent) {}
    EntityPropertiesResult() = default;
    EntityItemProperties properties;
    bool scalesWithParent{ false };
};

// TIVOLI TODO: Add dot syntax to editEntity so you can do Entities.EditEntity("ID").name = "kitty";
// in addition to the current technique which would be Entities.EditEntity("ID",{"name":"kitty"});
QUuid EntityScriptingInterface::editEntity(const QUuid& id, const EntityItemProperties& scriptSideProperties) {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    if (!worldMayChange(id, "editEntity") ||
        (scriptSideProperties.parentIDChanged() && !worldMayParentTo(scriptSideProperties.getParentID(), "editEntity"))) {
        return QUuid();
    }
    // a parent that would make a parenting loop (the entity itself, a chain back to it through entities or avatars, or a
    // chain past the steps) is refused with the whole edit, after the world's reach and before the tree's write lock.
    // Only for an entity this app has: an id it doesn't have takes the no-entity path below, as before. The walk holds
    // no tree or avatar lock (the lookup's read lock is let go first; each step takes and releases its own)
    if (scriptSideProperties.parentIDChanged() && _entityTree) {
        bool knownHere = false;
        _entityTree->withReadLock([&] { knownHere = _entityTree->findEntityByEntityItemID(id) != nullptr; });
        if (knownHere && wouldMakeParentingLoop(id, scriptSideProperties.getParentID())) {
            reportParentLoopRefusal(id);
            return QUuid();
        }
    }

    _activityTracking.editedEntityCount++;

    const auto sessionID = DependencyManager::get<NodeList>()->getSessionUUID();

    EntityItemProperties properties = scriptSideProperties;

    // an edit made now: a script's properties are stamped as they are read, but ones built in C++ (build mode's)
    // were not, and an edit stamped 0 left the entity taking any update from the server over itself: a drag or
    // a scrub kept snapping back to the older sizes the server was still sending
    if (properties.getLastEdited() == 0) {
        properties.setLastEdited(usecTimestampNow());
    }

    EntityItemID entityID(id);
    if (!_entityTree) {
        properties.setLastEditedBy(sessionID);
        queueEntityMessage(PacketType::EntityEdit, entityID, properties);
        return id;
    }

    EntityItemPointer entity(nullptr);
    SimulationOwner simulationOwner;
    _entityTree->withReadLock([&] {
        // make a copy of entity for local logic outside of tree lock
        entity = _entityTree->findEntityByEntityItemID(entityID);
        if (!entity) {
            return;
        }

        if (entity->isAvatarEntity() && !entity->isMyAvatarEntity()) {
            // don't edit other avatar's avatarEntities
            properties = EntityItemProperties();
            return;
        }
        // make a copy of simulationOwner for local logic outside of tree lock
        simulationOwner = entity->getSimulationOwner();
    });

    QString previousUserdata;
    if (entity) {
        if (properties.hasTransformOrVelocityChanges() && entity->hasGrabs()) {
            // if an entity is grabbed, the grab will override any position changes
            properties.clearTransformOrVelocityChanges();
        }
        if (properties.hasSimulationRestrictedChanges()) {
            if (_bidOnSimulationOwnership) {
                // flag for simulation ownership, or upgrade existing ownership priority
                // (actual bids for simulation ownership are sent by the PhysicalEntitySimulation)
                entity->upgradeScriptSimulationPriority(properties.computeSimulationBidPriority());
                if (entity->isLocalEntity() || entity->isMyAvatarEntity() || simulationOwner.getID() == sessionID) {
                    // we own the simulation --> copy ALL restricted properties
                    properties.copySimulationRestrictedProperties(entity);
                } else {
                    // we don't own the simulation but think we would like to

                    uint8_t desiredPriority = entity->getScriptSimulationPriority();
                    if (simulationOwner.getPriority() == SERVER_SIMULATION_PRIORITY && entity->getTrackID().isNull()
                            && (properties.positionChanged() || properties.rotationChanged()
                                || properties.localPositionChanged() || properties.localRotationChanged())) {
                        // the physics server holds it, off a track: an explicit move is a teleport the entity server lets
                        // through and the physics server adopts (PHYSICS.md round 7), so the position and rotation go;
                        // everything else restricted is cleared as for any edit that cannot win
                        bool position = properties.positionChanged(), localPosition = properties.localPositionChanged();
                        bool rotation = properties.rotationChanged(), localRotation = properties.localRotationChanged();
                        properties.clearSimulationRestrictedProperties();
                        properties.setPositionChanged(position);
                        properties.setLocalPositionChanged(localPosition);
                        properties.setRotationChanged(rotation);
                        properties.setLocalRotationChanged(localRotation);
                    } else if (desiredPriority < simulationOwner.getPriority()) {
                        // the priority at which we'd like to own it is not high enough
                        // --> assume failure and clear all restricted property changes
                        properties.clearSimulationRestrictedProperties();
                    } else {
                        // the priority at which we'd like to own it is high enough to win.
                        // --> assume success and copy ALL restricted properties
                        properties.copySimulationRestrictedProperties(entity);
                    }
                }
            } else if (!simulationOwner.getID().isNull()) {
                // someone owns this but not us
                // clear restricted properties
                properties.clearSimulationRestrictedProperties();
            }
            // clear the cached simulationPriority level
            entity->upgradeScriptSimulationPriority(0);
        }

        // set these to make EntityItemProperties::getScalesWithParent() work correctly
        entity::HostType entityHostType = entity->getEntityHostType();
        properties.setEntityHostType(entityHostType);
        if (entityHostType == entity::HostType::LOCAL) {
            properties.setCollisionless(true);
        }
        properties.setOwningAvatarID(entity->getOwningAvatarID());

        // make sure the properties has a type, so that the encode can know which properties to include
        properties.setType(entity->getType());

        previousUserdata = entity->getUserData();
    } else if (_bidOnSimulationOwnership) {
        // bail when simulation participants don't know about entity
        return QUuid();
    }
    // TODO: it is possible there is no remaining useful changes in properties and we should bail early.
    // How to check for this cheaply?

    properties = convertPropertiesFromScriptSemantics(properties, properties.getScalesWithParent());
    synchronizeEditedGrabProperties(properties, previousUserdata);
    properties.setLastEditedBy(sessionID);

    // a value too big for the world: the whole edit is refused before any of it is applied, here as on the entity
    // server, so the sender's own copy never shows what no one else will
    if (entity && entity->getEntityHostType() == entity::HostType::DOMAIN) {
        EntitySizeProblem problem = EntitySizeCheck::findProblem(entity->getType(), properties);
        if (!problem.isEmpty()) {
            EntitySizeCheck::reportRefusal(problem, entityID, false);
            return QUuid();
        }
    } else if (entity && entity->isAvatarEntity() && entity->isMyAvatarEntity() &&
               EntitySizeCheck::mayCarryTooBigValue(properties)) {
        // a change that would leave the visitor's own worn item holding more than an avatar can carry is refused whole,
        // before any of it is applied. Only a change bringing a long value is measured (a moved or resized item never is).
        if (!EntitySizeCheck::wornItemFitsWith(entity, properties)) {
            EntitySizeCheck::reportWornItemRefusal(entityID);
            return QUuid();
        }
    }

    // a new parent that takes one of the visitor's own worn items past the worn limits: the whole edit is refused
    // before any of it is applied or sent. A parent that isn't the avatar or one of its own worn items is left to the
    // avatar mixer, as before.
    if (entity && entity->isMyAvatarEntity() && properties.parentIDChanged() &&
        properties.getParentID() != entity->getParentID()) {
        WornItemNotices::Reason reason;
        if (pastWornLimits(judgeWornChange(sessionID, entityID, properties.getParentID(), ownWornItemsOf(_entityTree)),
                           reason)) {
            WornItemNotices::instance()->report(WornItemNotices::Action::Reparent, reason);
            return QUuid();
        }
    }

    // A userData edit can change the query cube (a Material entity applied by tag has the whole domain's). The entity
    // server files an entity by the cube its edit gives, before it applies the edit: without the new cube the entity
    // stays in the element of its old one, judged by that element's size and sent only to those nearby
    const bool userDataEdit = entity && properties.userDataChanged();
    AACube queryAACubeBefore;
    if (userDataEdit) {
        queryAACubeBefore = entity->getQueryAACube();
    }

    // done reading and modifying properties --> start write
    bool updatedEntity = false;
    _entityTree->withWriteLock([&] { updatedEntity = _entityTree->updateEntity(entityID, properties); });

    // FIXME: We need to figure out a better way to handle this. Allowing these edits to go through potentially
    // breaks entities that are parented.
    //
    // To handle cases where a script needs to edit an entity with a _known_ entity id but doesn't exist
    // in the local entity tree, we need to allow those edits to go through to the server.
    // if (!updatedEntity) {
    //     return QUuid();
    // }

    bool hasQueryAACubeRelatedChanges = properties.queryAACubeRelatedPropertyChanged();
    // done writing, send update
    _entityTree->withReadLock([&] {
        // find the entity again: maybe it was removed since we last found it
        entity = _entityTree->findEntityByEntityItemID(entityID);
        if (entity) {
            uint64_t now = usecTimestampNow();
            entity->setLastBroadcast(now);

            if (hasQueryAACubeRelatedChanges) {
                properties.setQueryAACube(entity->getQueryAACube());

                // if we've moved an entity with children, check/update the queryAACube of all descendents and tell the server
                // if they've changed.
                entity->forEachDescendant([&](SpatiallyNestablePointer descendant) {
                    if (descendant->getNestableType() == NestableType::Entity) {
                        if (descendant->updateQueryAACube()) {
                            EntityItemPointer entityDescendant = std::static_pointer_cast<EntityItem>(descendant);
                            EntityItemProperties newQueryCubeProperties;
                            newQueryCubeProperties.setQueryAACube(descendant->getQueryAACube());
                            newQueryCubeProperties.setLastEdited(properties.getLastEdited());
                            queueEntityMessage(PacketType::EntityEdit, descendant->getID(), newQueryCubeProperties);
                            entityDescendant->setLastBroadcast(now);
                        }
                    }
                });
            } else if (userDataEdit && entity->getQueryAACube() != queryAACubeBefore) {
                properties.setQueryAACube(entity->getQueryAACube());
            }
        }
    });
    if (!entity) {
        if (hasQueryAACubeRelatedChanges) {
            // Sometimes ESS don't have the entity they are trying to edit in their local tree.  In this case,
            // convertPropertiesFromScriptSemantics doesn't get called and local* edits will get dropped.
            // This is because, on the script side, "position" is in world frame, but in the network
            // protocol and in the internal data-structures, "position" is "relative to parent".
            // Compensate here.  The local* versions will get ignored during the edit-packet encoding.
            if (properties.localPositionChanged()) {
                properties.setPosition(properties.getLocalPosition());
            }
            if (properties.localRotationChanged()) {
                properties.setRotation(properties.getLocalRotation());
            }
            if (properties.localVelocityChanged()) {
                properties.setVelocity(properties.getLocalVelocity());
            }
            if (properties.localAngularVelocityChanged()) {
                properties.setAngularVelocity(properties.getLocalAngularVelocity());
            }
            if (properties.localDimensionsChanged()) {
                properties.setDimensions(properties.getLocalDimensions());
            }
        }
        // we've made an edit to an entity we don't know about, or to a non-entity.  If it's a known non-entity,
        // print a warning and don't send an edit packet to the entity-server.
        QSharedPointer<SpatialParentFinder> parentFinder = DependencyManager::get<SpatialParentFinder>();
        if (parentFinder) {
            bool success;
            auto nestableWP = parentFinder->find(id, success, static_cast<SpatialParentTree*>(_entityTree.get()));
            if (success) {
                auto nestable = nestableWP.lock();
                if (nestable) {
                    NestableType nestableType = nestable->getNestableType();
                    if (nestableType == NestableType::Avatar) {
                        qCWarning(entities) << "attempted edit on non-entity: " << id << nestable->getName();
                        return QUuid();  // null script value to indicate failure
                    }
                }
            }
        }
    }
    // we queue edit packets even if we don't know about the entity.  This is to allow AC agents
    // to edit entities they know only by ID.
    queueEntityMessage(PacketType::EntityEdit, entityID, properties);
    return id;
}

void EntityScriptingInterface::deleteEntity(const QUuid& id) {
    if (!worldMayChange(id, "deleteEntity")) {
        return;
    }
    PROFILE_RANGE(script_entities, __FUNCTION__);

    _activityTracking.deletedEntityCount++;

    if (!_entityTree) {
        return;
    }

    EntityItemID entityID(id);

    // If we have a local entity tree set, then also update it.
    std::vector<EntityItemPointer> entitiesToDeleteImmediately;
    _entityTree->withWriteLock([&] {
        EntityItemPointer entity = _entityTree->findEntityByEntityItemID(entityID);
        if (entity) {
            if (entity->isAvatarEntity() && !entity->isMyAvatarEntity()) {
                // don't delete other avatar's avatarEntities
                return;
            }
            if (entity->getLocked()) {
                return;
            }

            // Deleting an entity has consequences for linked children: some can be deleted but others can't.
            // Local- and my-avatar-entities can be deleted immediately, but other-avatar-entities can't be deleted
            // by this context, and a domain-entity must round trip through the entity-server for authorization.
            if (entity->isDomainEntity() && !_entityTree->isServerlessMode()) {
                getEntityPacketSender()->queueEraseEntityMessage(id);
            } else {
                entitiesToDeleteImmediately.push_back(entity);
                // A world's entity in a world loaded from a file: no server deletes its children, so all of them go
                // with it here (a null id collects every child). Otherwise only the local and my-avatar ones.
                const QUuid sessionID = entity->isDomainEntity() ? QUuid()
                                                                 : DependencyManager::get<NodeList>()->getSessionUUID();
                entity->collectChildrenForDelete(entitiesToDeleteImmediately, sessionID);
                _entityTree->deleteEntitiesByPointer(entitiesToDeleteImmediately);
            }
        }
    });

    for (auto entity : entitiesToDeleteImmediately) {
        if (entity->isMyAvatarEntity()) {
            getEntityPacketSender()->getMyAvatar()->clearAvatarEntity(entity->getID(), false);
        }
    }
}

QString EntityScriptingInterface::getEntityType(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    QString toReturn;
    _entityTree->withReadLock([&] {
        EntityItemPointer entity = _entityTree->findEntityByEntityItemID(entityID);
        if (entity) {
            toReturn = EntityTypes::getEntityTypeName(entity->getType());
        }
    });
    return toReturn;
}


QObject* EntityScriptingInterface::getEntityObject(const QUuid& idAsNamed) {
    const QUuid id = forWorldRead(idAsNamed);  // hidden from a world's script: as if it didn't exist
    return EntityTree::getEntityObject(id);
}

bool EntityScriptingInterface::isLoaded(const QUuid& idAsNamed) {
    const QUuid id = forWorldRead(idAsNamed);  // hidden from a world's script: as if it didn't exist
    bool toReturn = false;
    _entityTree->withReadLock([&] {
        EntityItemPointer entity = _entityTree->findEntityByEntityItemID(id);
        if (entity) {
            toReturn = entity->isVisuallyReady();
        }
    });
    return toReturn;
}

bool EntityScriptingInterface::isAddedEntity(const QUuid& idAsNamed) {
    const QUuid id = forWorldRead(idAsNamed);  // hidden from a world's script: as if it didn't exist
    bool toReturn = false;
    _entityTree->withReadLock([&] {
        EntityItemPointer entity = _entityTree->findEntityByEntityItemID(id);
        toReturn = (bool)entity;
    });
    return toReturn;
}

QSizeF EntityScriptingInterface::textSize(const QUuid& idAsNamed, const QString& text) {
    const QUuid id = forWorldRead(idAsNamed);  // hidden from a world's script: as if it didn't exist
    return EntityTree::textSize(id, text);
}

void EntityScriptingInterface::setEntitiesScriptEngine(QSharedPointer<EntitiesScriptEngineProvider> engine) {
    std::lock_guard<std::recursive_mutex> lock(_entitiesScriptEngineLock);
    _entitiesScriptEngine = engine;
}

void EntityScriptingInterface::callEntityMethod(const QUuid& id, const QString& method, const QStringList& params) {
    if (!worldMayChange(id, "callEntityMethod")) {
        return;
    }
    PROFILE_RANGE(script_entities, __FUNCTION__);

    std::lock_guard<std::recursive_mutex> lock(_entitiesScriptEngineLock);
    if (_entitiesScriptEngine) {
        EntityItemID entityID{ id };
        _entitiesScriptEngine->callEntityScriptMethod(entityID, method, params);
    }
}

void EntityScriptingInterface::callEntityServerMethod(const QUuid& id, const QString& method, const QStringList& params) {
    PROFILE_RANGE(script_entities, __FUNCTION__);
    if (ScriptCaller::isRetired()) {
        ScriptCaller::logRetiredRefusal("Entities", "callEntityServerMethod");
        return;
    }
    DependencyManager::get<EntityScriptClient>()->callEntityServerMethod(id, method, params);
}

void EntityScriptingInterface::callEntityClientMethod(const QUuid& clientSessionID,
                                                      const QUuid& entityID,
                                                      const QString& method,
                                                      const QStringList& params) {
    PROFILE_RANGE(script_entities, __FUNCTION__);
    auto scriptServerServices = DependencyManager::get<EntityScriptServerServices>();

    // this won't be available on clients
    if (scriptServerServices) {
        scriptServerServices->callEntityClientMethod(clientSessionID, entityID, method, params);
    } else {
        qWarning() << "Entities.callEntityClientMethod() not allowed in client";
    }
}

void EntityScriptingInterface::handleEntityScriptCallMethodPacket(QSharedPointer<ReceivedMessage> receivedMessage,
                                                                  SharedNodePointer senderNode) {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    auto nodeList = DependencyManager::get<NodeList>();
    SharedNodePointer entityScriptServer = nodeList->soloNodeOfType(NodeType::EntityScriptServer);

    if (entityScriptServer == senderNode) {
        auto entityID = QUuid::fromRfc4122(receivedMessage->read(NUM_BYTES_RFC4122_UUID));

        auto method = receivedMessage->readString();

        quint16 paramCount;
        receivedMessage->readPrimitive(&paramCount);

        QStringList params;
        for (int param = 0; param < paramCount; param++) {
            auto paramString = receivedMessage->readString();
            params << paramString;
        }

        std::lock_guard<std::recursive_mutex> lock(_entitiesScriptEngineLock);
        if (_entitiesScriptEngine) {
            _entitiesScriptEngine->callEntityScriptMethod(entityID, method, params, senderNode->getUUID());
        }
    }
}

void EntityScriptingInterface::onAddingEntity(EntityItem* entity) {
    if (entity->isWearable()) {
        QMetaObject::invokeMethod(this, "addingWearable", Q_ARG(EntityItemID, entity->getEntityItemID()));
    }
}

void EntityScriptingInterface::onDeletingEntity(EntityItem* entity) {
    if (entity->isWearable()) {
        QMetaObject::invokeMethod(this, "deletingWearable", Q_ARG(EntityItemID, entity->getEntityItemID()));
    }
}

QUuid EntityScriptingInterface::findClosestEntity(const glm::vec3& center, float radius) const {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    EntityItemID result;
    if (_entityTree) {
        unsigned int searchFilter = PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                                    PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES);
        _entityTree->withReadLock([&] { result = _entityTree->evalClosestEntity(center, radius, PickFilter(searchFilter)); });
    }
    return result;
}

void EntityScriptingInterface::dumpTree() const {
    if (_entityTree) {
        _entityTree->withReadLock([&] { _entityTree->dumpTree(); });
    }
}

QVector<QUuid> EntityScriptingInterface::findEntities(const glm::vec3& center, float radius) const {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    QVector<QUuid> result;
    if (_entityTree) {
        unsigned int searchFilter = PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                                    PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES);
        _entityTree->withReadLock([&] { _entityTree->evalEntitiesInSphere(center, radius, PickFilter(searchFilter), result); });
    }
    return result;
}

QVector<QUuid> EntityScriptingInterface::findEntitiesInBox(const glm::vec3& corner, const glm::vec3& dimensions) const {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    QVector<QUuid> result;
    if (_entityTree) {
        unsigned int searchFilter = PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                                    PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES);
        _entityTree->withReadLock([&] {
            AABox box(corner, dimensions);
            _entityTree->evalEntitiesInBox(box, PickFilter(searchFilter), result);
        });
    }
    return result;
}

QVector<QUuid> EntityScriptingInterface::findEntitiesInFrustum(QVariantMap frustum) const {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    QVector<QUuid> result;

    const QString POSITION_PROPERTY = "position";
    bool positionOK = frustum.contains(POSITION_PROPERTY);
    glm::vec3 position = positionOK ? qMapToVec3(frustum[POSITION_PROPERTY]) : glm::vec3();

    const QString ORIENTATION_PROPERTY = "orientation";
    bool orientationOK = frustum.contains(ORIENTATION_PROPERTY);
    glm::quat orientation = orientationOK ? qMapToQuat(frustum[ORIENTATION_PROPERTY]) : glm::quat();

    const QString PROJECTION_PROPERTY = "projection";
    bool projectionOK = frustum.contains(PROJECTION_PROPERTY);
    glm::mat4 projection = projectionOK ? qMapToMat4(frustum[PROJECTION_PROPERTY]) : glm::mat4();

    const QString CENTER_RADIUS_PROPERTY = "centerRadius";
    bool centerRadiusOK = frustum.contains(CENTER_RADIUS_PROPERTY);
    float centerRadius = centerRadiusOK ? frustum[CENTER_RADIUS_PROPERTY].toFloat() : 0.0f;

    if (positionOK && orientationOK && projectionOK && centerRadiusOK) {
        ViewFrustum viewFrustum;
        viewFrustum.setPosition(position);
        viewFrustum.setOrientation(orientation);
        viewFrustum.setProjection(projection);
        viewFrustum.setCenterRadius(centerRadius);
        viewFrustum.calculate();

        if (_entityTree) {
            unsigned int searchFilter = PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                                        PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES);
            _entityTree->withReadLock(
                [&] { _entityTree->evalEntitiesInFrustum(viewFrustum, PickFilter(searchFilter), result); });
        }
    }

    return result;
}

QVector<QUuid> EntityScriptingInterface::findEntitiesByType(const QString entityType,
                                                            const glm::vec3& center,
                                                            float radius) const {
    EntityTypes::EntityType type = EntityTypes::getEntityTypeFromName(entityType);

    QVector<QUuid> result;
    if (_entityTree) {
        unsigned int searchFilter = PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                                    PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES);
        _entityTree->withReadLock(
            [&] { _entityTree->evalEntitiesInSphereWithType(center, radius, type, PickFilter(searchFilter), result); });
    }
    return result;
}

QVector<QUuid> EntityScriptingInterface::findEntitiesByName(const QString entityName,
                                                            const glm::vec3& center,
                                                            float radius,
                                                            bool caseSensitiveSearch) const {
    QVector<QUuid> result;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            unsigned int searchFilter = PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                                        PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES);
            _entityTree->evalEntitiesInSphereWithName(center, radius, entityName, caseSensitiveSearch, PickFilter(searchFilter),
                                                      result);
        });
    }
    return result;
}

RayToEntityIntersectionResult EntityScriptingInterface::findRayIntersectionVector(const PickRay& ray, bool precisionPicking,
                                                                                  const QVector<QUuid>& entityIdsToInclude,
                                                                                  const QVector<QUuid>& entityIdsToDiscard,
                                                                                  bool visibleOnly, bool collidableOnly) const {
    PROFILE_RANGE(script_entities, __FUNCTION__);
    QVector<EntityItemID> entitiesToInclude;
    QVector<EntityItemID> entitiesToDiscard;
    for (const QUuid& id : entityIdsToInclude) {
        entitiesToInclude << EntityItemID(id);
    }
    for (const QUuid& id : entityIdsToDiscard) {
        entitiesToDiscard << EntityItemID(id);
    }
    return findRayIntersectionInLists(ray, precisionPicking, entitiesToInclude, entitiesToDiscard, visibleOnly, collidableOnly);
}

RayToEntityIntersectionResult EntityScriptingInterface::findRayIntersectionInLists(const PickRay& ray, bool precisionPicking,
                                                                                   const QVector<EntityItemID>& entitiesToInclude,
                                                                                   const QVector<EntityItemID>& entitiesToDiscard,
                                                                                   bool visibleOnly, bool collidableOnly) const {
    unsigned int searchFilter = PickFilter::getBitMask(PickFilter::FlagBit::DOMAIN_ENTITIES) |
                                PickFilter::getBitMask(PickFilter::FlagBit::AVATAR_ENTITIES);

    if (!precisionPicking) {
        searchFilter = searchFilter | PickFilter::getBitMask(PickFilter::FlagBit::COARSE);
    }

    if (visibleOnly) {
        searchFilter = searchFilter | PickFilter::getBitMask(PickFilter::FlagBit::VISIBLE);
    }

    if (collidableOnly) {
        searchFilter = searchFilter | PickFilter::getBitMask(PickFilter::FlagBit::COLLIDABLE);
    }

    return evalRayIntersectionWorker(ray, Octree::Lock, PickFilter(searchFilter), entitiesToInclude, entitiesToDiscard);
}

RayToEntityIntersectionResult EntityScriptingInterface::evalRayIntersectionVector(
    const PickRay& ray,
    PickFilter searchFilter,
    const QVector<EntityItemID>& entityIdsToInclude,
    const QVector<EntityItemID>& entityIdsToDiscard) {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    return evalRayIntersectionWorker(ray, Octree::Lock, searchFilter, entityIdsToInclude, entityIdsToDiscard);
}

RayToEntityIntersectionResult EntityScriptingInterface::evalRayIntersectionWorker(
    const PickRay& ray,
    Octree::lockType lockType,
    PickFilter searchFilter,
    const QVector<EntityItemID>& entityIdsToInclude,
    const QVector<EntityItemID>& entityIdsToDiscard) const {
    RayToEntityIntersectionResult result;
    if (_entityTree) {
        OctreeElementPointer element;
        result.entityID = _entityTree->evalRayIntersection(ray.origin, ray.direction, entityIdsToInclude, entityIdsToDiscard,
                                                           searchFilter, element, result.distance, result.face,
                                                           result.surfaceNormal, result.extraInfo, lockType, &result.accurate);
        result.intersects = !result.entityID.isNull();
        if (result.intersects) {
            result.intersection = ray.origin + (ray.direction * result.distance);
        }
    }
    return result;
}

ParabolaToEntityIntersectionResult EntityScriptingInterface::evalParabolaIntersectionVector(
    const PickParabola& parabola,
    PickFilter searchFilter,
    const QVector<EntityItemID>& entityIdsToInclude,
    const QVector<EntityItemID>& entityIdsToDiscard) {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    return evalParabolaIntersectionWorker(parabola, Octree::Lock, searchFilter, entityIdsToInclude, entityIdsToDiscard);
}

ParabolaToEntityIntersectionResult EntityScriptingInterface::evalParabolaIntersectionWorker(
    const PickParabola& parabola,
    Octree::lockType lockType,
    PickFilter searchFilter,
    const QVector<EntityItemID>& entityIdsToInclude,
    const QVector<EntityItemID>& entityIdsToDiscard) const {
    ParabolaToEntityIntersectionResult result;
    if (_entityTree) {
        OctreeElementPointer element;
        result.entityID =
            _entityTree->evalParabolaIntersection(parabola, entityIdsToInclude, entityIdsToDiscard, searchFilter, element,
                                                  result.intersection, result.distance, result.parabolicDistance, result.face,
                                                  result.surfaceNormal, result.extraInfo, lockType, &result.accurate);
        result.intersects = !result.entityID.isNull();
    }
    return result;
}

bool EntityScriptingInterface::reloadServerScripts(const QUuid& entityID) {
    auto client = DependencyManager::get<EntityScriptClient>();
    return client->reloadServerScript(entityID);
}

bool EntityScriptingInterface::getServerScriptStatus(const QUuid& entityID, const ScriptCallback& callback) {
    auto client = DependencyManager::get<EntityScriptClient>();
    auto request = client->createScriptStatusRequest(entityID);
    connect(request, &GetScriptStatusRequest::finished, this, [callback](GetScriptStatusRequest* request) {
        const QString status = EntityScriptStatus_::valueToKey(request->getStatus()).toLower();
        callback.post({ request->getResponseReceived(), request->getIsRunning(), status, request->getErrorInfo() });
        request->deleteLater();
    });
    request->start();
    return true;
}

bool EntityScriptingInterface::queryPropertyMetadata(const QUuid& entityIDAsNamed, const QString& property, const ScriptCallback& callback) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    // as EntityPropertyMetadataRequest answers a QtScript handler, with the error's fields and the result as maps
    if (property == "script") {
        using LocalScriptStatusRequest = QFutureWatcher<QVariant>;
        LocalScriptStatusRequest* request = new LocalScriptStatusRequest;
        QObject::connect(request, &LocalScriptStatusRequest::finished, this, [request, callback]() {
            QVariantMap details = request->result().toMap();
            if (details.contains("isError")) {
                if (!details.contains("message")) {
                    details["message"] = details["errorInfo"];
                }
                callback.post({ details, QVariant() });
            } else {
                details["success"] = true;
                callback.post({ QVariant(), details });
            }
            request->deleteLater();
        });
        withEntitiesScriptEngine([&](QSharedPointer<EntitiesScriptEngineProvider> entitiesScriptEngine) {
            if (entitiesScriptEngine) {
                request->setFuture(entitiesScriptEngine->getLocalEntityScriptDetails(entityID));
            }
        });
        if (!request->isStarted()) {
            request->deleteLater();
            QVariantMap error;
            error["message"] = "Entities Scripting Provider unavailable";
            error["name"] = "InternalError";
            callback.post({ error, QVariant() });
            return false;
        }
        return true;
    }
    if (property == "serverScripts") {
        auto client = DependencyManager::get<EntityScriptClient>();
        auto request = client->createScriptStatusRequest(entityID);
        QObject::connect(request, &GetScriptStatusRequest::finished, this, [callback](GetScriptStatusRequest* request) {
            QVariantMap details;
            details["success"] = request->getResponseReceived();
            details["isRunning"] = request->getIsRunning();
            details["status"] = EntityScriptStatus_::valueToKey(request->getStatus()).toLower();
            details["errorInfo"] = request->getErrorInfo();
            if (!details["success"].toBool()) {
                if (!details.contains("message") && details.contains("errorInfo")) {
                    details["message"] = details["errorInfo"];
                }
                if (details["message"].toString().isEmpty()) {
                    details["message"] = "entity server script details not found";
                }
                callback.post({ details, QVariant() });
            } else {
                callback.post({ QVariant(), details });
            }
            request->deleteLater();
        });
        request->start();
        return true;
    }
    // any other property: the module's runtime throws before it calls this, as the QtScript form throws
    return false;
}

void EntityScriptingInterface::setLightsArePickable(bool value) {
    LightEntityItem::setLightsArePickable(value);
}

bool EntityScriptingInterface::getLightsArePickable() const {
    return LightEntityItem::getLightsArePickable();
}

void EntityScriptingInterface::setZonesArePickable(bool value) {
    ZoneEntityItem::setZonesArePickable(value);
}

bool EntityScriptingInterface::getZonesArePickable() const {
    return ZoneEntityItem::getZonesArePickable();
}

void EntityScriptingInterface::setDrawZoneBoundaries(bool value) {
    ZoneEntityItem::setDrawZoneBoundaries(value);
}

bool EntityScriptingInterface::getDrawZoneBoundaries() const {
    return ZoneEntityItem::getDrawZoneBoundaries();
}

bool EntityScriptingInterface::setPoints(QUuid entityID, std::function<bool(LineEntityItem&)> actor) {
    PROFILE_RANGE(script_entities, __FUNCTION__);

    if (!_entityTree) {
        return false;
    }

    EntityItemPointer entity = static_cast<EntityItemPointer>(_entityTree->findEntityByEntityItemID(entityID));
    if (!entity) {
        qCDebug(entities) << "EntityScriptingInterface::setPoints no entity with ID" << entityID;
    }

    EntityTypes::EntityType entityType = entity->getType();

    if (entityType != EntityTypes::Line) {
        return false;
    }

    auto now = usecTimestampNow();

    auto lineEntity = std::static_pointer_cast<LineEntityItem>(entity);
    bool success;
    _entityTree->withWriteLock([&] {
        success = actor(*lineEntity);
        entity->setLastEdited(now);
        entity->setLastBroadcast(now);
    });

    EntityItemProperties properties;
    _entityTree->withReadLock([&] { properties = entity->getProperties(); });

    properties.setLinePointsDirty();
    properties.setLastEdited(now);

    queueEntityMessage(PacketType::EntityEdit, entityID, properties);
    return success;
}

bool EntityScriptingInterface::setAllPoints(const QUuid& entityID, const QVector<glm::vec3>& points) {
    if (!worldMayChange(entityID, "setAllPoints")) {
        return false;
    }
    PROFILE_RANGE(script_entities, __FUNCTION__);

    EntityItemPointer entity = static_cast<EntityItemPointer>(_entityTree->findEntityByEntityItemID(entityID));
    if (!entity) {
        qCDebug(entities) << "EntityScriptingInterface::setPoints no entity with ID" << entityID;
    }

    EntityTypes::EntityType entityType = entity->getType();

    if (entityType == EntityTypes::Line) {
        return setPoints(entityID, [points](LineEntityItem& lineEntity) -> bool {
            return (LineEntityItem*)lineEntity.setLinePoints(points);
        });
    }

    return false;
}

bool EntityScriptingInterface::appendPoint(const QUuid& entityID, const glm::vec3& point) {
    if (!worldMayChange(entityID, "appendPoint")) {
        return false;
    }
    PROFILE_RANGE(script_entities, __FUNCTION__);

    EntityItemPointer entity = static_cast<EntityItemPointer>(_entityTree->findEntityByEntityItemID(entityID));
    if (!entity) {
        qCDebug(entities) << "EntityScriptingInterface::setPoints no entity with ID" << entityID;
        // There is no entity
        return false;
    }

    EntityTypes::EntityType entityType = entity->getType();

    if (entityType == EntityTypes::Line) {
        return setPoints(entityID, [point](LineEntityItem& lineEntity) -> bool {
            return (LineEntityItem*)lineEntity.appendPoint(point);
        });
    }

    return false;
}

bool EntityScriptingInterface::actionWorker(const QUuid& entityID,
                                            std::function<bool(EntitySimulationPointer, EntityItemPointer)> actor) {
    if (!_entityTree) {
        return false;
    }

    EntityItemPointer entity;
    bool doTransmit = false;
    _entityTree->withWriteLock([this, &entity, entityID, &doTransmit, actor] {
        EntitySimulationPointer simulation = _entityTree->getSimulation();
        entity = _entityTree->findEntityByEntityItemID(entityID);
        if (!entity) {
            qCDebug(entities) << "actionWorker -- unknown entity" << entityID;
            return;
        }

        if (!simulation) {
            qCDebug(entities) << "actionWorker -- no simulation" << entityID;
            return;
        }

        if (entity->isAvatarEntity() && !entity->isMyAvatarEntity()) {
            return;
        }

        doTransmit = actor(simulation, entity);
        _entityTree->entityChanged(entity);
    });

    // transmit the change
    if (doTransmit) {
        EntityItemProperties properties =
            _entityTree->resultWithReadLock<EntityItemProperties>([&] { return entity->getProperties(); });

        properties.setActionDataDirty();
        auto now = usecTimestampNow();
        properties.setLastEdited(now);
        queueEntityMessage(PacketType::EntityEdit, entityID, properties);
    }

    return doTransmit;
}

QUuid EntityScriptingInterface::addAction(const QString& actionTypeString,
                                          const QUuid& entityID,
                                          const QVariantMap& arguments) {
    if (!worldMayChange(entityID, "addAction")) {
        return QUuid();
    }
    PROFILE_RANGE(script_entities, __FUNCTION__);

    QUuid actionID = QUuid::createUuid();
    auto actionFactory = DependencyManager::get<EntityDynamicFactoryInterface>();
    bool success = false;
    actionWorker(entityID, [&](EntitySimulationPointer simulation, EntityItemPointer entity) {
        // create this action even if the entity doesn't have physics info.  it will often be the
        // case that a script adds an action immediately after an object is created, and the physicsInfo
        // is computed asynchronously.
        // if (!entity->getPhysicsInfo()) {
        //     return false;
        // }
        EntityDynamicType dynamicType = EntityDynamicInterface::dynamicTypeFromString(actionTypeString);
        if (dynamicType == DYNAMIC_TYPE_NONE) {
            return false;
        }
        EntityDynamicPointer action = actionFactory->factory(dynamicType, actionID, entity, arguments);
        if (!action) {
            return false;
        }
        action->setIsMine(true);
        success = entity->addAction(simulation, action);
        entity->upgradeScriptSimulationPriority(SCRIPT_GRAB_SIMULATION_PRIORITY);
        return false;  // Physics will cause a packet to be sent, so don't send from here.
    });
    if (success) {
        return actionID;
    }
    return QUuid();
}

bool EntityScriptingInterface::updateAction(const QUuid& entityID, const QUuid& actionID, const QVariantMap& arguments) {
    if (!worldMayChange(entityID, "updateAction")) {
        return false;
    }
    PROFILE_RANGE(script_entities, __FUNCTION__);

    return actionWorker(entityID, [&](EntitySimulationPointer simulation, EntityItemPointer entity) {
        bool success = entity->updateAction(simulation, actionID, arguments);
        if (success) {
            entity->upgradeScriptSimulationPriority(SCRIPT_GRAB_SIMULATION_PRIORITY);
        }
        return success;
    });
}

bool EntityScriptingInterface::deleteAction(const QUuid& entityID, const QUuid& actionID) {
    if (!worldMayChange(entityID, "deleteAction")) {
        return false;
    }
    PROFILE_RANGE(script_entities, __FUNCTION__);

    bool success = false;
    actionWorker(entityID, [&](EntitySimulationPointer simulation, EntityItemPointer entity) {
        success = entity->removeAction(simulation, actionID);
        if (success) {
            // reduce from grab to poke
            entity->upgradeScriptSimulationPriority(SCRIPT_POKE_SIMULATION_PRIORITY);
        }
        return false;  // Physics will cause a packet to be sent, so don't send from here.
    });
    return success;
}

QVector<QUuid> EntityScriptingInterface::getActionIDs(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    PROFILE_RANGE(script_entities, __FUNCTION__);

    QVector<QUuid> result;
    actionWorker(entityID, [&](EntitySimulationPointer simulation, EntityItemPointer entity) {
        QList<QUuid> actionIDs = entity->getActionIDs();
        result = QVector<QUuid>::fromList(actionIDs);
        return false;  // don't send an edit packet
    });
    return result;
}

QVariantMap EntityScriptingInterface::getActionArguments(const QUuid& entityIDAsNamed, const QUuid& actionID) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    PROFILE_RANGE(script_entities, __FUNCTION__);

    QVariantMap result;
    actionWorker(entityID, [&](EntitySimulationPointer simulation, EntityItemPointer entity) {
        result = entity->getActionArguments(actionID);
        return false;  // don't send an edit packet
    });
    return result;
}

EntityItemPointer EntityScriptingInterface::checkForTreeEntityAndTypeMatch(const QUuid& entityID,
                                                                           EntityTypes::EntityType entityType) {
    if (!_entityTree) {
        return EntityItemPointer();
    }

    EntityItemPointer entity = _entityTree->findEntityByEntityItemID(entityID);
    if (!entity) {
        qCDebug(entities) << "EntityScriptingInterface::checkForTreeEntityAndTypeMatch - no entity with ID" << entityID;
        return entity;
    }

    if (entityType != EntityTypes::Unknown && entity->getType() != entityType) {
        return EntityItemPointer();
    }

    return entity;
}

int EntityScriptingInterface::getJointParent(const QUuid& entityIDAsNamed, int index) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        return modelEntity->getJointParent(index);
    } else {
        return -1;
    }
}

glm::vec3 EntityScriptingInterface::getAbsoluteJointTranslationInObjectFrame(const QUuid& entityIDAsNamed, int jointIndex) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        return modelEntity->getAbsoluteJointTranslationInObjectFrame(jointIndex);
    } else {
        return glm::vec3(0.0f);
    }
}

glm::quat EntityScriptingInterface::getAbsoluteJointRotationInObjectFrame(const QUuid& entityIDAsNamed, int jointIndex) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        return modelEntity->getAbsoluteJointRotationInObjectFrame(jointIndex);
    } else {
        return glm::quat();
    }
}

bool EntityScriptingInterface::setAbsoluteJointTranslationInObjectFrame(const QUuid& entityID,
                                                                        int jointIndex,
                                                                        glm::vec3 translation) {
    if (!worldMayChange(entityID, "setAbsoluteJointTranslationInObjectFrame")) {
        return false;
    }
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto now = usecTimestampNow();
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        bool result = modelEntity->setAbsoluteJointTranslationInObjectFrame(jointIndex, translation);
        if (result) {
            EntityItemProperties properties;
            _entityTree->withWriteLock([&] {
                properties = entity->getProperties();
                entity->setLastBroadcast(now);
            });

            properties.setJointTranslationsDirty();
            properties.setLastEdited(now);
            queueEntityMessage(PacketType::EntityEdit, entityID, properties);
            return true;
        }
    }
    return false;
}

bool EntityScriptingInterface::setAbsoluteJointRotationInObjectFrame(const QUuid& entityID,
                                                                     int jointIndex,
                                                                     glm::quat rotation) {
    if (!worldMayChange(entityID, "setAbsoluteJointRotationInObjectFrame")) {
        return false;
    }
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto now = usecTimestampNow();
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        bool result = modelEntity->setAbsoluteJointRotationInObjectFrame(jointIndex, rotation);
        if (result) {
            EntityItemProperties properties;
            _entityTree->withWriteLock([&] {
                properties = entity->getProperties();
                entity->setLastBroadcast(now);
            });

            properties.setJointRotationsDirty();
            properties.setLastEdited(now);
            queueEntityMessage(PacketType::EntityEdit, entityID, properties);
            return true;
        }
    }
    return false;
}

glm::vec3 EntityScriptingInterface::getLocalJointTranslation(const QUuid& entityIDAsNamed, int jointIndex) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        return modelEntity->getLocalJointTranslation(jointIndex);
    } else {
        return glm::vec3(0.0f);
    }
}

glm::quat EntityScriptingInterface::getLocalJointRotation(const QUuid& entityIDAsNamed, int jointIndex) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        return modelEntity->getLocalJointRotation(jointIndex);
    } else {
        return glm::quat();
    }
}

bool EntityScriptingInterface::setLocalJointTranslation(const QUuid& entityID, int jointIndex, glm::vec3 translation) {
    if (!worldMayChange(entityID, "setLocalJointTranslation")) {
        return false;
    }
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto now = usecTimestampNow();
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        bool result = modelEntity->setLocalJointTranslation(jointIndex, translation);
        if (result) {
            EntityItemProperties properties;
            _entityTree->withWriteLock([&] {
                properties = entity->getProperties();
                entity->setLastBroadcast(now);
            });

            properties.setJointTranslationsDirty();
            properties.setLastEdited(now);
            queueEntityMessage(PacketType::EntityEdit, entityID, properties);
            return true;
        }
    }
    return false;
}

bool EntityScriptingInterface::setVehicleControls(const QUuid& entityID, const QVariantMap& controls) {
    EntityItemPointer entity = checkForTreeEntityAndTypeMatch(entityID);
    if (!entity || !entity->isVehicle()) {
        return false;
    }
    EntityItem::VehicleControls values;
    values.throttle = glm::clamp(controls.value("throttle", 0.0f).toFloat(), -1.0f, 1.0f);
    values.steering = glm::clamp(controls.value("steering", 0.0f).toFloat(), -1.0f, 1.0f);
    values.brake = glm::clamp(controls.value("brake", 0.0f).toFloat(), 0.0f, 1.0f);
    values.handBrake = glm::clamp(controls.value("handBrake", 0.0f).toFloat(), 0.0f, 1.0f);
    values.pitch = glm::clamp(controls.value("pitch", 0.0f).toFloat(), -1.0f, 1.0f);
    values.lift = glm::clamp(controls.value("lift", 0.0f).toFloat(), -1.0f, 1.0f);
    values.trim = glm::clamp(controls.value("trim", 0.0f).toFloat(), -1.0f, 1.0f);
    entity->setLocalVehicleControls(values);
    return true;
}

QVariantMap EntityScriptingInterface::getVehicleStats() {
    if (_entityTree) {
        if (EntitySimulationPointer simulation = _entityTree->getSimulation()) {
            return simulation->getVehicleStats();
        }
    }
    return QVariantMap();
}

void EntityScriptingInterface::clearVehicleControls(const QUuid& entityID) {
    if (EntityItemPointer entity = checkForTreeEntityAndTypeMatch(entityID)) {
        entity->clearLocalVehicleControls();
    }
}

bool EntityScriptingInterface::setLocalJointRotation(const QUuid& entityID, int jointIndex, glm::quat rotation) {
    if (!worldMayChange(entityID, "setLocalJointRotation")) {
        return false;
    }
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto now = usecTimestampNow();
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        bool result = modelEntity->setLocalJointRotation(jointIndex, rotation);
        if (result) {
            EntityItemProperties properties;
            _entityTree->withWriteLock([&] {
                properties = entity->getProperties();
                entity->setLastBroadcast(now);
            });

            properties.setJointRotationsDirty();
            properties.setLastEdited(now);
            queueEntityMessage(PacketType::EntityEdit, entityID, properties);
            return true;
        }
    }
    return false;
}

bool EntityScriptingInterface::setLocalJointRotations(const QUuid& entityID, const QVector<glm::quat>& rotations) {
    if (!worldMayChange(entityID, "setLocalJointRotations")) {
        return false;
    }
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto now = usecTimestampNow();
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);

        bool result = false;
        for (int index = 0; index < rotations.size(); index++) {
            result |= modelEntity->setLocalJointRotation(index, rotations[index]);
        }
        if (result) {
            EntityItemProperties properties;
            _entityTree->withWriteLock([&] {
                entity->setLastEdited(now);
                entity->setLastBroadcast(now);
                properties = entity->getProperties();
            });

            properties.setJointRotationsDirty();
            properties.setLastEdited(now);
            queueEntityMessage(PacketType::EntityEdit, entityID, properties);
            return true;
        }
    }
    return false;
}

bool EntityScriptingInterface::setLocalJointTranslations(const QUuid& entityID, const QVector<glm::vec3>& translations) {
    if (!worldMayChange(entityID, "setLocalJointTranslations")) {
        return false;
    }
    if (auto entity = checkForTreeEntityAndTypeMatch(entityID, EntityTypes::Model)) {
        auto now = usecTimestampNow();
        auto modelEntity = std::dynamic_pointer_cast<ModelEntityItem>(entity);

        bool result = false;
        for (int index = 0; index < translations.size(); index++) {
            result |= modelEntity->setLocalJointTranslation(index, translations[index]);
        }
        if (result) {
            EntityItemProperties properties;
            _entityTree->withWriteLock([&] {
                entity->setLastEdited(now);
                entity->setLastBroadcast(now);
                properties = entity->getProperties();
            });

            properties.setJointTranslationsDirty();
            properties.setLastEdited(now);
            queueEntityMessage(PacketType::EntityEdit, entityID, properties);
            return true;
        }
    }
    return false;
}

bool EntityScriptingInterface::setLocalJointsData(const QUuid& entityID,
                                                  const QVector<glm::quat>& rotations,
                                                  const QVector<glm::vec3>& translations) {
    if (!worldMayChange(entityID, "setLocalJointsData")) {
        return false;
    }
    // for a model with 80 joints, sending both these in one edit packet causes the packet to be too large.
    return setLocalJointRotations(entityID, rotations) || setLocalJointTranslations(entityID, translations);
}

int EntityScriptingInterface::getJointIndex(const QUuid& entityIDAsNamed, const QString& name) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (!_entityTree) {
        return -1;
    }
    int result;
    _entityTree->withReadLock([&] { result = _entityTree->getJointIndex(entityID, name); });
    return result;
}

QStringList EntityScriptingInterface::getJointNames(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (!_entityTree) {
        return QStringList();
    }
    QStringList result;
    _entityTree->withReadLock([&] { result = _entityTree->getJointNames(entityID); });
    return result;
}

QVariantMap EntityScriptingInterface::getModelExtras(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    if (!_entityTree) {
        return QVariantMap();
    }
    QVariantMap result;
    _entityTree->withReadLock([&] { result = _entityTree->getModelExtras(entityID); });
    return result;
}

QVector<QUuid> EntityScriptingInterface::getChildrenIDs(const QUuid& parentIDAsNamed) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    QVector<QUuid> result;
    if (!_entityTree) {
        return result;
    }
    _entityTree->withReadLock([&] {
        QSharedPointer<SpatialParentFinder> parentFinder = DependencyManager::get<SpatialParentFinder>();
        if (!parentFinder) {
            return;
        }
        bool success;
        SpatiallyNestableWeakPointer parentWP = parentFinder->find(parentID, success);
        if (!success) {
            return;
        }
        SpatiallyNestablePointer parent = parentWP.lock();
        if (!parent) {
            return;
        }
        parent->forEachChild([&](SpatiallyNestablePointer child) { result.push_back(child->getID()); });
    });

    return readableByWorld(result);  // a world's script doesn't see the visitor's or the app's local children
}

bool EntityScriptingInterface::isChildOfParent(const QUuid& childIDAsNamed, const QUuid& parentIDAsNamed) {
    const QUuid childID = forWorldRead(childIDAsNamed);  // hidden from a world's script: as if it didn't exist
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool isChild = false;

    if (!_entityTree) {
        return isChild;
    }

    _entityTree->withReadLock([&] {
        EntityItemPointer parent = _entityTree->findEntityByEntityItemID(parentID);
        if (parent) {
            parent->forEachDescendant([&](SpatiallyNestablePointer descendant) {
                if (descendant->getID() == childID) {
                    isChild = true;
                    return;
                }
            });
        }
    });

    return isChild;
}

QString EntityScriptingInterface::getNestableType(const QUuid& idAsNamed) {
    const QUuid id = forWorldRead(idAsNamed);  // hidden from a world's script: as if it didn't exist
    QSharedPointer<SpatialParentFinder> parentFinder = DependencyManager::get<SpatialParentFinder>();
    if (!parentFinder) {
        return "unknown";
    }
    bool success;
    SpatiallyNestableWeakPointer objectWP = parentFinder->find(id, success);
    if (!success) {
        return "unknown";
    }
    SpatiallyNestablePointer object = objectWP.lock();
    if (!object) {
        return "unknown";
    }
    NestableType nestableType = object->getNestableType();
    return SpatiallyNestable::nestableTypeToString(nestableType);
}

QVector<QUuid> EntityScriptingInterface::getChildrenIDsOfJoint(const QUuid& parentIDAsNamed, int jointIndex) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    QVector<QUuid> result;
    if (!_entityTree) {
        return result;
    }
    _entityTree->withReadLock([&] {
        QSharedPointer<SpatialParentFinder> parentFinder = DependencyManager::get<SpatialParentFinder>();
        if (!parentFinder) {
            return;
        }
        bool success;
        SpatiallyNestableWeakPointer parentWP = parentFinder->find(parentID, success);
        if (!success) {
            return;
        }
        SpatiallyNestablePointer parent = parentWP.lock();
        if (!parent) {
            return;
        }
        parent->forEachChild([&](SpatiallyNestablePointer child) {
            if (child->getParentJointIndex() == jointIndex) {
                result.push_back(child->getID());
            }
        });
    });
    return readableByWorld(result);  // a world's script doesn't see the visitor's or the app's local children
}

QUuid EntityScriptingInterface::getKeyboardFocusEntity() const {
    QUuid result;
    QMetaObject::invokeMethod(qApp, "getKeyboardFocusEntity", Qt::DirectConnection, Q_RETURN_ARG(QUuid, result));
    return forWorldRead(result);
}

bool EntityScriptingInterface::worldMaySetKeyboardFocus(const QUuid& id, const QUuid& focused) const {
    if (!ScriptCaller::isWorld()) {
        return true;
    }
    if (ScriptCaller::isRetired()) {
        ScriptCaller::logRetiredRefusal("Entities", "setKeyboardFocusEntity");
        return false;
    }
    if (!id.isNull()) {
        logWorldRefusal("setKeyboardFocusEntity", "give an entity the keyboard: a page gets it when the visitor clicks it");
        return false;
    }
    // taking the keyboard away: only from an entity of the world's own (nothing focused: nothing to take)
    if (!focused.isNull() && !worldMayUse(focused)) {
        logWorldRefusal("setKeyboardFocusEntity", "take the keyboard from the visitor's own entities or the app's");
        return false;
    }
    return true;
}

void EntityScriptingInterface::setKeyboardFocusEntity(const QUuid& id) {
    // (Overlays.setKeyboardFocusOverlay and the keyboardFocusEntity property come through here too)
    if (!ScriptCaller::isWorld()) {
        QMetaObject::invokeMethod(qApp, "setKeyboardFocusEntity", Qt::DirectConnection, Q_ARG(const QUuid&, id));
        return;
    }
    QUuid focused;
    QMetaObject::invokeMethod(qApp, "getKeyboardFocusEntity", Qt::DirectConnection, Q_RETURN_ARG(QUuid, focused));
    if (!worldMaySetKeyboardFocus(id, focused) || focused.isNull()) {
        return;
    }
    // a world's script takes the keyboard from its own entity: only if that entity still has it when the change is
    // made, on the main thread (the visitor may have clicked another page meanwhile)
    QMetaObject::invokeMethod(qApp, "clearKeyboardFocusEntityIf", Qt::DirectConnection, Q_ARG(const QUuid&, focused));
}

void EntityScriptingInterface::sendMousePressOnEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendMousePressOnEntity")) {
        return;
    }
    emit mousePressOnEntity(id, sentPointerEvent(_entityTree, id, event));
}

void EntityScriptingInterface::sendMouseMoveOnEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendMouseMoveOnEntity")) {
        return;
    }
    emit mouseMoveOnEntity(id, sentPointerEvent(_entityTree, id, event));
}

void EntityScriptingInterface::sendMouseReleaseOnEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendMouseReleaseOnEntity")) {
        return;
    }
    emit mouseReleaseOnEntity(id, sentPointerEvent(_entityTree, id, event));
}

void EntityScriptingInterface::sendClickDownOnEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendClickDownOnEntity")) {
        return;
    }
    emit clickDownOnEntity(id, event);
}

void EntityScriptingInterface::sendHoldingClickOnEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendHoldingClickOnEntity")) {
        return;
    }
    emit holdingClickOnEntity(id, event);
}

void EntityScriptingInterface::sendClickReleaseOnEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendClickReleaseOnEntity")) {
        return;
    }
    emit clickReleaseOnEntity(id, event);
}

void EntityScriptingInterface::sendHoverEnterEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendHoverEnterEntity")) {
        return;
    }
    emit hoverEnterEntity(id, sentPointerEvent(_entityTree, id, event));
}

void EntityScriptingInterface::sendHoverOverEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendHoverOverEntity")) {
        return;
    }
    emit hoverOverEntity(id, sentPointerEvent(_entityTree, id, event));
}

void EntityScriptingInterface::sendHoverLeaveEntity(const EntityItemID& id, const PointerEvent& event) {
    if (!worldMaySend(id, "sendHoverLeaveEntity")) {
        return;
    }
    emit hoverLeaveEntity(id, event);
}

bool EntityScriptingInterface::wantsHandControllerPointerEvents(const QUuid& idAsNamed) {
    const QUuid id = forWorldRead(idAsNamed);  // hidden from a world's script: as if it didn't exist
    bool result = false;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            EntityItemPointer entity = _entityTree->findEntityByEntityItemID(EntityItemID(id));
            if (entity) {
                result = entity->wantsHandControllerPointerEvents();
            }
        });
    }
    return result;
}

void EntityScriptingInterface::emitScriptEvent(const EntityItemID& entityID, const QVariant& message) {
    if (!worldMaySend(entityID, "emitScriptEvent")) {
        return;
    }
    EntityTree::emitScriptEvent(entityID, message);
}

void EntityScriptingInterface::sendToQml(const EntityItemID& entityID, const QVariant& message) {
    if (!worldMaySend(entityID, "sendToQml")) {
        return;
    }
    EntityTree::sendToQml(entityID, message);
}

// TODO move this someplace that makes more sense...
bool EntityScriptingInterface::AABoxIntersectsCapsule(const glm::vec3& low,
                                                      const glm::vec3& dimensions,
                                                      const glm::vec3& start,
                                                      const glm::vec3& end,
                                                      float radius) {
    glm::vec3 penetration;
    AABox aaBox(low, dimensions);
    return aaBox.findCapsulePenetration(start, end, radius, penetration);
}

void EntityScriptingInterface::getMeshes(const QUuid& entityIDAsNamed, const ScriptCallback& callback) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    PROFILE_RANGE(script_entities, __FUNCTION__);
    EntityItemPointer entity = static_cast<EntityItemPointer>(_entityTree->findEntityByEntityItemID(entityID));
    MeshProxyList result;
    if (!entity) {
        qCDebug(entities) << "EntityScriptingInterface::getMeshes no entity with ID" << entityID;
    }
    if (entity && entity->getMeshes(result)) {
        callback.call({ QVariant::fromValue(result), true });
    } else {
        callback.call({ QVariant(), false });
    }
}

glm::mat4 EntityScriptingInterface::getEntityTransform(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    glm::mat4 result;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            EntityItemPointer entity = _entityTree->findEntityByEntityItemID(EntityItemID(entityID));
            if (entity) {
                glm::mat4 translation = glm::translate(entity->getWorldPosition());
                glm::mat4 rotation = glm::mat4_cast(entity->getWorldOrientation());
                result = translation * rotation;
            }
        });
    }
    return result;
}

glm::mat4 EntityScriptingInterface::getEntityLocalTransform(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    glm::mat4 result;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            EntityItemPointer entity = _entityTree->findEntityByEntityItemID(EntityItemID(entityID));
            if (entity) {
                glm::mat4 translation = glm::translate(entity->getLocalPosition());
                glm::mat4 rotation = glm::mat4_cast(entity->getLocalOrientation());
                result = translation * rotation;
            }
        });
    }
    return result;
}

QString EntityScriptingInterface::getStaticCertificateJSON(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    QByteArray result;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            EntityItemPointer entity = _entityTree->findEntityByEntityItemID(EntityItemID(entityID));
            if (entity) {
                result = entity->getProperties().getStaticCertificateJSON();
            }
        });
    }
    return result;
}

bool EntityScriptingInterface::verifyStaticCertificateProperties(const QUuid& entityIDAsNamed) {
    const QUuid entityID = forWorldRead(entityIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool result = false;
    if (_entityTree) {
        _entityTree->withReadLock([&] {
            EntityItemPointer entity = _entityTree->findEntityByEntityItemID(EntityItemID(entityID));
            if (entity) {
                result = entity->getProperties().verifyStaticCertificateProperties();
            }
        });
    }
    return result;
}

const EntityPropertyInfo EntityScriptingInterface::getPropertyInfo(const QString& propertyName) const {
    EntityPropertyInfo propertyInfo;
    EntityItemProperties::getPropertyInfo(propertyName, propertyInfo);
    return propertyInfo;
}

glm::vec3 EntityScriptingInterface::worldToLocalPosition(glm::vec3 worldPosition,
                                                         const QUuid& parentIDAsNamed,
                                                         int parentJointIndex,
                                                         bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 localPosition =
        SpatiallyNestable::worldToLocal(worldPosition, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return localPosition;
    } else {
        return glm::vec3(0.0f);
    }
}

glm::quat EntityScriptingInterface::worldToLocalRotation(glm::quat worldRotation,
                                                         const QUuid& parentIDAsNamed,
                                                         int parentJointIndex,
                                                         bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::quat localRotation =
        SpatiallyNestable::worldToLocal(worldRotation, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return localRotation;
    } else {
        return glm::quat();
    }
}

glm::vec3 EntityScriptingInterface::worldToLocalVelocity(glm::vec3 worldVelocity,
                                                         const QUuid& parentIDAsNamed,
                                                         int parentJointIndex,
                                                         bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 localVelocity =
        SpatiallyNestable::worldToLocalVelocity(worldVelocity, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return localVelocity;
    } else {
        return glm::vec3(0.0f);
    }
}

glm::vec3 EntityScriptingInterface::worldToLocalAngularVelocity(glm::vec3 worldAngularVelocity,
                                                                const QUuid& parentIDAsNamed,
                                                                int parentJointIndex,
                                                                bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 localAngularVelocity =
        SpatiallyNestable::worldToLocalAngularVelocity(worldAngularVelocity, parentID, parentJointIndex, scalesWithParent,
                                                       success);
    if (success) {
        return localAngularVelocity;
    } else {
        return glm::vec3(0.0f);
    }
}

glm::vec3 EntityScriptingInterface::worldToLocalDimensions(glm::vec3 worldDimensions,
                                                           const QUuid& parentIDAsNamed,
                                                           int parentJointIndex,
                                                           bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 localDimensions =
        SpatiallyNestable::worldToLocalDimensions(worldDimensions, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return localDimensions;
    } else {
        return glm::vec3(0.0f);
    }
}

glm::vec3 EntityScriptingInterface::localToWorldPosition(glm::vec3 localPosition,
                                                         const QUuid& parentIDAsNamed,
                                                         int parentJointIndex,
                                                         bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 worldPosition =
        SpatiallyNestable::localToWorld(localPosition, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return worldPosition;
    } else {
        return glm::vec3(0.0f);
    }
}

glm::quat EntityScriptingInterface::localToWorldRotation(glm::quat localRotation,
                                                         const QUuid& parentIDAsNamed,
                                                         int parentJointIndex,
                                                         bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::quat worldRotation =
        SpatiallyNestable::localToWorld(localRotation, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return worldRotation;
    } else {
        return glm::quat();
    }
}

glm::vec3 EntityScriptingInterface::localToWorldVelocity(glm::vec3 localVelocity,
                                                         const QUuid& parentIDAsNamed,
                                                         int parentJointIndex,
                                                         bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 worldVelocity =
        SpatiallyNestable::localToWorldVelocity(localVelocity, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return worldVelocity;
    } else {
        return glm::vec3(0.0f);
    }
}

glm::vec3 EntityScriptingInterface::localToWorldAngularVelocity(glm::vec3 localAngularVelocity,
                                                                const QUuid& parentIDAsNamed,
                                                                int parentJointIndex,
                                                                bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 worldAngularVelocity =
        SpatiallyNestable::localToWorldAngularVelocity(localAngularVelocity, parentID, parentJointIndex, scalesWithParent,
                                                       success);
    if (success) {
        return worldAngularVelocity;
    } else {
        return glm::vec3(0.0f);
    }
}

glm::vec3 EntityScriptingInterface::localToWorldDimensions(glm::vec3 localDimensions,
                                                           const QUuid& parentIDAsNamed,
                                                           int parentJointIndex,
                                                           bool scalesWithParent) {
    const QUuid parentID = forWorldRead(parentIDAsNamed);  // hidden from a world's script: as if it didn't exist
    bool success;
    glm::vec3 worldDimensions =
        SpatiallyNestable::localToWorldDimensions(localDimensions, parentID, parentJointIndex, scalesWithParent, success);
    if (success) {
        return worldDimensions;
    } else {
        return glm::vec3(0.0f);
    }
}
