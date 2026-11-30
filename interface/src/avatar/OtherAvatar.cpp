//
//  Created by Bradley Austin Davis on 2017/04/27
//  Copyright 2013-2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "OtherAvatar.h"

#include <glm/gtx/norm.hpp>
#include <glm/gtx/vector_angle.hpp>

#include <AvatarLogging.h>

#include "Application.h"
#include "AvatarMotionState.h"
#include <PhysicsWorld.h>
#include "DetailedMotionState.h"
#include "OtherAvatarWornItems.h"
#include "DebugDraw.h"
#include <AvatarConstants.h>
#include <QTimer>

const float DISPLAYNAME_FADE_TIME = 0.5f;
const float DISPLAYNAME_FADE_FACTOR = pow(0.01f, 1.0f / DISPLAYNAME_FADE_TIME);

// While another person's avatar loads, a see-through silhouette with a cyan-to-violet rim stands where they are and
// pulses; when the model arrives, a shimmer of sparkles rises as the avatar fades in. The images come from
// tools/make-arrival-images.py; the silhouette is 0.4 as wide as it is tall and a little taller than an avatar.
static const float SILHOUETTE_HEIGHT = 1.8f;
static const float SILHOUETTE_ASPECT = 0.4f;
// before its model loads, an avatar's world position is its hips, about this far up its height
static const float HIPS_FRACTION_OF_HEIGHT = 0.54f;
static const glm::u8vec3 ARRIVAL_CYAN(0x00, 0xaf, 0xff);
static const glm::u8vec3 ARRIVAL_VIOLET(0xa5, 0x48, 0xff);

// the silhouette as drawn while loading; dimmed if the model could not be loaded
static glm::u8vec3 getLoadingOrbColor(Avatar::LoadingStatus loadingStatus) {
    const glm::u8vec3 LOADING_COLOR(0xff, 0xff, 0xff);
    const glm::u8vec3 LOAD_FAILURE_COLOR(0x6a, 0x70, 0x8c);
    return loadingStatus == Avatar::LoadingStatus::LoadFailure ? LOAD_FAILURE_COLOR : LOADING_COLOR;
}

static float silhouetteHeight(float scale) {
    return SILHOUETTE_HEIGHT * scale;
}

static glm::vec3 silhouetteCentre(const glm::vec3& hips, float scale) {
    const float feet = hips.y - HIPS_FRACTION_OF_HEIGHT * DEFAULT_AVATAR_HEIGHT * scale;
    return glm::vec3(hips.x, feet + 0.5f * silhouetteHeight(scale), hips.z);
}

OtherAvatar::OtherAvatar(QThread* thread) : Avatar(thread) {
    // give the pointer to our head to inherited _headData variable from AvatarData
    _headData = new Head(this);
    _skeletonModel = std::make_shared<SkeletonModel>(this, nullptr);
    _skeletonModel->setLoadingPriority(OTHERAVATAR_LOADING_PRIORITY);
    connect(_skeletonModel.get(), &Model::setURLFinished, this, &Avatar::setModelURLFinished);
    connect(_skeletonModel.get(), &Model::rigReady, this, &Avatar::rigReady);
    connect(_skeletonModel.get(), &Model::rigReset, this, &Avatar::rigReset);
}

OtherAvatar::~OtherAvatar() {
    removeOrb();
}

void OtherAvatar::removeOrb() {
    if (!_otherAvatarOrbMeshPlaceholderID.isNull()) {
        DependencyManager::get<EntityScriptingInterface>()->deleteEntity(_otherAvatarOrbMeshPlaceholderID);
        _otherAvatarOrbMeshPlaceholderID = UNKNOWN_ENTITY_ID;
    }
}

void OtherAvatar::setOrbVisible(bool isVisible) {
    if (!_otherAvatarOrbMeshPlaceholderID.isNull() && isVisible != _orbVisible) {
        _orbVisible = isVisible;
        EntityItemProperties properties;
        properties.setVisible(isVisible);
        DependencyManager::get<EntityScriptingInterface>()->editEntity(_otherAvatarOrbMeshPlaceholderID, properties);
    }
}

void OtherAvatar::arrived() {
    if (_otherAvatarOrbMeshPlaceholderID.isNull() || !_orbVisible) {
        return;
    }
    setOrbVisible(false);

    const float scale = getTargetScale();
    const float height = silhouetteHeight(scale);

    EntityItemProperties properties;
    properties.setType(EntityTypes::ParticleEffect);
    properties.setName("Avatar Arrival " + getID().toString());
    properties.setIgnorePickIntersection(true);
    // the same place and height as the silhouette it replaces
    properties.setPosition(silhouetteCentre(getWorldPosition(), scale));
    properties.setTextures(PathUtils::resourcesUrl() + "images/avatar-arrival-sparkle.png");
    properties.setMaxParticles(150);
    properties.setLifespan(1.2f);
    properties.setEmitRate(120.0f);
    // from all through a column the size of the body (the emitter's z is up, its y is depth), drifting upward
    properties.setEmitDimensions(glm::vec3(0.5f * scale, 0.3f * scale, 0.9f * height));
    properties.setEmitRadiusStart(0.0f);
    properties.setEmitSpeed(0.04f * scale);
    properties.setSpeedSpread(0.03f * scale);
    properties.setEmitAcceleration(glm::vec3(0.0f, 0.35f, 0.0f) * scale);
    properties.setAccelerationSpread(glm::vec3(0.05f, 0.1f, 0.05f) * scale);
    properties.setParticleRadius(0.02f * scale);
    properties.setRadiusStart(0.03f * scale);
    properties.setRadiusFinish(0.0f);
    properties.setColor(ARRIVAL_VIOLET);
    properties.setColorStart(glm::vec3(ARRIVAL_CYAN));
    properties.setColorFinish(glm::vec3(235.0f, 225.0f, 255.0f));
    properties.setAlpha(0.9f);
    properties.setAlphaStart(0.0f);
    properties.setAlphaFinish(0.0f);
    const QUuid shimmerID = DependencyManager::get<EntityScriptingInterface>()->addEntityInternal(properties, entity::HostType::LOCAL);

    // it emits for a moment and is gone once its last sparkle has faded
    const int EMIT_MS = 600;
    const int REMOVE_MS = EMIT_MS + 1600;
    QTimer::singleShot(EMIT_MS, qApp, [shimmerID] {
        EntityItemProperties stop;
        stop.setIsEmitting(false);
        DependencyManager::get<EntityScriptingInterface>()->editEntity(shimmerID, stop);
    });
    QTimer::singleShot(REMOVE_MS, qApp, [shimmerID] {
        DependencyManager::get<EntityScriptingInterface>()->deleteEntity(shimmerID);
    });
}

void OtherAvatar::updateOrbPosition() {
    if (!_otherAvatarOrbMeshPlaceholderID.isNull()) {
        const glm::vec3 position = silhouetteCentre(getWorldPosition(), getTargetScale());
        if (glm::distance2(position, _orbPosition) < 0.0001f) {
            return;
        }
        _orbPosition = position;
        EntityItemProperties properties;
        properties.setPosition(position);
        DependencyManager::get<EntityScriptingInterface>()->editEntity(_otherAvatarOrbMeshPlaceholderID, properties);
    }
}

void OtherAvatar::createOrb() {
    if (_otherAvatarOrbMeshPlaceholderID.isNull()) {
        const float scale = getTargetScale();
        const float height = silhouetteHeight(scale);
        _orbPosition = silhouetteCentre(getWorldPosition(), scale);

        EntityItemProperties properties;
        properties.setType(EntityTypes::Image);
        properties.setImageURL(PathUtils::resourcesUrl() + "images/avatar-arrival-silhouette.png");
        properties.setEmissive(true);
        properties.setKeepAspectRatio(false);
        // turns about the vertical to face whoever looks, standing upright
        properties.setBillboardMode(BillboardMode::YAW);
        properties.setAlpha(1.0f);
        properties.setColor(getLoadingOrbColor(_loadingStatus));
        // breathes while it waits
        properties.getPulse().setMin(0.45f);
        properties.getPulse().setMax(1.0f);
        properties.getPulse().setPeriod(1.6f);
        properties.getPulse().setAlphaMode(PulseMode::IN_PHASE);
        properties.setName("Loading Avatar " + getID().toString());
        properties.setIgnorePickIntersection(true);

        properties.setPosition(_orbPosition);
        properties.setDimensions(glm::vec3(SILHOUETTE_ASPECT * height, height, 0.01f));
        properties.setVisible(true);
        _orbVisible = true;

        _otherAvatarOrbMeshPlaceholderID = DependencyManager::get<EntityScriptingInterface>()->addEntityInternal(properties, entity::HostType::LOCAL);
    }
}

void OtherAvatar::indicateLoadingStatus(LoadingStatus loadingStatus) {
    Avatar::indicateLoadingStatus(loadingStatus);

    if (_otherAvatarOrbMeshPlaceholderID != UNKNOWN_ENTITY_ID) {
        EntityItemProperties properties;
        properties.setColor(getLoadingOrbColor(_loadingStatus));
        DependencyManager::get<EntityScriptingInterface>()->editEntity(_otherAvatarOrbMeshPlaceholderID, properties);
    }
}

void OtherAvatar::setSpaceIndex(int32_t index) {
    assert(_spaceIndex == -1);
    _spaceIndex = index;
}

void OtherAvatar::updateSpaceProxy(workload::Transaction& transaction) const {
    if (_spaceIndex > -1) {
        float approximateBoundingRadius = glm::length(getTargetScale());
        workload::Sphere sphere(getWorldPosition(), approximateBoundingRadius);
        transaction.update(_spaceIndex, sphere);
    }
}

int OtherAvatar::parseDataFromBuffer(const QByteArray& buffer) {
    int32_t bytesRead = Avatar::parseDataFromBuffer(buffer);
    for (auto& detailedMotionState : _detailedMotionStates) {
        // NOTE: we activate _detailedMotionStates is because they are KINEMATIC
        // and Bullet will automagically call DetailedMotionState::getWorldTransform() when active.
        detailedMotionState->forceActive();
    }
    if (_moving && _motionState) {
        _motionState->addDirtyFlags(Simulation::DIRTY_POSITION);
    }
    return bytesRead;
}

const JPH::Shape* OtherAvatar::createCollisionShape(int32_t jointIndex, bool& isBound, std::vector<int32_t>& boundJoints) {
    ShapeInfo shapeInfo;
    isBound = false;
    QString jointName = "";
    if (jointIndex > -1 && jointIndex < (int32_t)_multiSphereShapes.size()) {
        jointName = _multiSphereShapes[jointIndex].getJointName();
    }
    switch (_bodyLOD) {
    case BodyLOD::Sphere:
        shapeInfo.setSphere(0.5f * getFitBounds().getDimensions().y);
        boundJoints.clear();
        for (auto &spheres : _multiSphereShapes) {
            if (spheres.isValid()) {
                boundJoints.push_back(spheres.getJointIndex());
            }
        }
        isBound = true;
        break;
    case BodyLOD::MultiSphereLow:
        if (jointName.contains("RightHand", Qt::CaseInsensitive) || jointName.contains("LeftHand", Qt::CaseInsensitive))  {
            if (jointName.size() <= QString("RightHand").size()) {
                AABox handBound;
                for (auto &spheres : _multiSphereShapes) {
                    if (spheres.isValid() && spheres.getJointName().contains(jointName, Qt::CaseInsensitive)) {
                        boundJoints.push_back(spheres.getJointIndex());
                        handBound += spheres.getBoundingBox();
                    }
                }
                shapeInfo.setSphere(0.5f * handBound.getLargestDimension());
                glm::vec3 jointPosition;
                glm::quat jointRotation;
                _skeletonModel->getJointPositionInWorldFrame(jointIndex, jointPosition);
                _skeletonModel->getJointRotationInWorldFrame(jointIndex, jointRotation);
                glm::vec3 positionOffset = glm::inverse(jointRotation) * (handBound.calcCenter() - jointPosition);
                shapeInfo.setOffset(positionOffset);
                isBound = true;
            }
            break;
        }
        // Note: MultiSphereLow case really means: "skip fingers and use spheres for hands,
        // else fall through to MultiSphereHigh case"
        // fall through
    case BodyLOD::MultiSphereHigh:
        computeDetailedShapeInfo(shapeInfo, jointIndex);
        break;
    default:
        assert(false); // should never reach here
        break;
    }
    return ObjectMotionState::getShapeManager()->getShape(shapeInfo);
}

void OtherAvatar::forgetDetailedMotionStates() {
    // NOTE: the DetailedMotionStates are deleted after being added to PhysicsEngine::Transaction::_objectsToRemove
    // See AvatarManager::handleProcessedPhysicsTransaction()
    _detailedMotionStates.clear();
}

void OtherAvatar::setWorkloadRegion(uint8_t region) {
    _workloadRegion = region;
    computeShapeLOD();
}

void OtherAvatar::computeShapeLOD() {
    // auto newBodyLOD = _workloadRegion < workload::Region::R3 ? BodyLOD::MultiSphereShapes : BodyLOD::CapsuleShape;
    // auto newBodyLOD = BodyLOD::CapsuleShape;
    BodyLOD newLOD;
    switch (_workloadRegion) {
    case workload::Region::R1:
        newLOD = BodyLOD::MultiSphereHigh;
        break;
    case workload::Region::R2:
        newLOD = BodyLOD::MultiSphereLow;
        break;
    case workload::Region::UNKNOWN:
    case workload::Region::INVALID:
    case workload::Region::R4:
    case workload::Region::R3:
    default:
        newLOD = BodyLOD::Sphere;
        break;
    }
    if (newLOD != _bodyLOD) {
        _bodyLOD = newLOD;
        if (isInPhysicsSimulation()) {
            _needsDetailedRebuild = true;
        }
    }
}

bool OtherAvatar::isInPhysicsSimulation() const {
    return _motionState && _motionState->getBody();
}

bool OtherAvatar::shouldBeInPhysicsSimulation() const {
    return !isDead() && _workloadRegion <= workload::Region::R3;
}

bool OtherAvatar::needsPhysicsUpdate() const {
    constexpr uint32_t FLAGS_OF_INTEREST = Simulation::DIRTY_SHAPE | Simulation::DIRTY_MASS | Simulation::DIRTY_POSITION | Simulation::DIRTY_COLLISION_GROUP;
    return (_needsDetailedRebuild || needsFrameChange() ||
            (_motionState && (bool)(_motionState->getIncomingDirtyFlags() & FLAGS_OF_INTEREST)));
}

// the avatar stepped on or off a moving reference frame: its bodies belong in another world
bool OtherAvatar::needsFrameChange() const {
    return _motionState && _motionState->getWorld() && _motionState->getWorld()->getFrameID() != _motionState->getFrameID();
}

void OtherAvatar::rebuildCollisionShape() {
    if (_motionState) {
        // do not actually rebuild here, instead flag for later
        _motionState->addDirtyFlags(Simulation::DIRTY_SHAPE | Simulation::DIRTY_MASS);
        _needsDetailedRebuild = true;
    }
}

void OtherAvatar::setCollisionWithOtherAvatarsFlags() {
    if (_motionState) {
        _motionState->addDirtyFlags(Simulation::DIRTY_COLLISION_GROUP);
    }
}

void OtherAvatar::simulate(float deltaTime, bool inView) {
    PROFILE_RANGE(simulation, "simulate");

    _globalPosition = _transit.isActive() ? _transit.getCurrentPosition() : _serverPosition;
    if (!hasParent()) {
        setLocalPosition(_globalPosition);
    }

    _simulationRate.increment();
    if (inView) {
        _simulationInViewRate.increment();
    }

    PerformanceTimer perfTimer("simulate");
    {
        PROFILE_RANGE(simulation, "updateJoints");
        updateAvatarMenu(deltaTime);
        if (inView) {
            Head* head = getHead();
            if (_hasNewJointData || _transit.isActive()) {
                _skeletonModel->getRig().copyJointsFromJointData(_jointData);
                glm::mat4 rootTransform = glm::scale(_skeletonModel->getScale()) * glm::translate(_skeletonModel->getOffset());
                _skeletonModel->getRig().computeExternalPoses(rootTransform);
                _jointDataSimulationRate.increment();

                head->simulate(deltaTime);
                _skeletonModel->simulate(deltaTime, true);

                locationChanged(); // joints changed, so if there are any children, update them.
                _hasNewJointData = false;

                glm::vec3 headPosition = getWorldPosition();
                if (!_skeletonModel->getHeadPosition(headPosition)) {
                    headPosition = getWorldPosition();
                }
                head->setPosition(headPosition);
            } else {
                head->simulate(deltaTime);
                _skeletonModel->simulate(deltaTime, false);
            }
            head->setScale(getModelScale());
            relayJointDataToChildren();
        } else {
            // a non-full update is still required so that the position, rotation, scale and bounds of the skeletonModel are updated.
            _skeletonModel->simulate(deltaTime, false);
        }
        _skeletonModelSimulationRate.increment();
    }

    // update animation for display name fade in/out
    if ( _displayNameTargetAlpha != _displayNameAlpha) {
        // the alpha function is
        // Fade out => alpha(t) = factor ^ t => alpha(t+dt) = alpha(t) * factor^(dt)
        // Fade in  => alpha(t) = 1 - factor^t => alpha(t+dt) = 1-(1-alpha(t))*coef^(dt)
        // factor^(dt) = coef
        float coef = pow(DISPLAYNAME_FADE_FACTOR, deltaTime);
        if (_displayNameTargetAlpha < _displayNameAlpha) {
            // Fading out
            _displayNameAlpha *= coef;
        } else {
            // Fading in
            _displayNameAlpha = 1.0f - (1.0f - _displayNameAlpha) * coef;
        }
        _displayNameAlpha = glm::abs(_displayNameAlpha - _displayNameTargetAlpha) < 0.01f ? _displayNameTargetAlpha : _displayNameAlpha;
    }

    {
        PROFILE_RANGE(simulation, "misc");
        measureMotionDerivatives(deltaTime);
        simulateAttachments(deltaTime);
        updatePalms();
    }
    {
        PROFILE_RANGE(simulation, "entities");
        handleChangedAvatarEntityData();
        updateAttachedAvatarEntities();
    }

    {
        PROFILE_RANGE(simulation, "grabs");
        applyGrabChanges();
    }
}

void OtherAvatar::debugJointData() const {
    // Get a copy of the joint data
    auto jointData = getJointData();
    auto skeletonData = getSkeletonData();
    if ((int)skeletonData.size() == jointData.size() && jointData.size() != 0) {
        const vec4 RED(1.0f, 0.0f, 0.0f, 1.0f);
        const vec4 GREEN(0.0f, 1.0f, 0.0f, 1.0f);
        const vec4 BLUE(0.0f, 0.0f, 1.0f, 1.0f);
        const vec4 LIGHT_RED(1.0f, 0.5f, 0.5f, 1.0f);
        const vec4 LIGHT_GREEN(0.5f, 1.0f, 0.5f, 1.0f);
        const vec4 LIGHT_BLUE(0.5f, 0.5f, 1.0f, 1.0f);
        const vec4 GREY(0.3f, 0.3f, 0.3f, 1.0f);
        const vec4 WHITE(1.0f, 1.0f, 1.0f, 1.0f);
        const float AXIS_LENGTH = 0.1f;
    
        AnimPoseVec absoluteJointPoses;
        AnimPose rigToAvatar = AnimPose(Quaternions::Y_180 * getWorldOrientation(), getWorldPosition());
        bool drawBones = false;
        for (int i = 0; i < jointData.size(); i++) {
            float jointScale = skeletonData[i].defaultScale * getTargetScale() * METERS_PER_CENTIMETER;
            auto absoluteRotation = jointData[i].rotationIsDefaultPose ? skeletonData[i].defaultRotation : jointData[i].rotation;
            auto localJointTranslation = jointScale * (jointData[i].translationIsDefaultPose ? skeletonData[i].defaultTranslation : jointData[i].translation);
            bool isHips = skeletonData[i].jointName == "Hips";
            if (isHips) { 
                localJointTranslation = glm::vec3(0.0f);
                drawBones = true;
            }
            AnimPose absoluteParentPose;
            int parentIndex = skeletonData[i].parentIndex;
            if (parentIndex != -1 && parentIndex < (int)absoluteJointPoses.size()) {
                absoluteParentPose = absoluteJointPoses[parentIndex];
            }
            AnimPose absoluteJointPose = AnimPose(absoluteRotation, absoluteParentPose.trans() + absoluteParentPose.rot() * localJointTranslation);
            auto jointPose = rigToAvatar * absoluteJointPose;
            auto parentPose = rigToAvatar * absoluteParentPose;
            if (drawBones) {
                glm::vec3 xAxis = jointPose.rot() * Vectors::UNIT_X;
                glm::vec3 yAxis = jointPose.rot() * Vectors::UNIT_Y;
                glm::vec3 zAxis = jointPose.rot() * Vectors::UNIT_Z;

                DebugDraw::getInstance().drawRay(jointPose.trans(), jointPose.trans() + AXIS_LENGTH * xAxis, jointData[i].rotationIsDefaultPose ? LIGHT_RED : RED);
                DebugDraw::getInstance().drawRay(jointPose.trans(), jointPose.trans() + AXIS_LENGTH * yAxis, jointData[i].rotationIsDefaultPose ? LIGHT_GREEN : GREEN);
                DebugDraw::getInstance().drawRay(jointPose.trans(), jointPose.trans() + AXIS_LENGTH * zAxis, jointData[i].rotationIsDefaultPose ? LIGHT_BLUE : BLUE);
                if (!isHips) {
                    DebugDraw::getInstance().drawRay(jointPose.trans(), parentPose.trans(), jointData[i].translationIsDefaultPose ? WHITE : GREY);
                }
            }
            absoluteJointPoses.push_back(absoluteJointPose);
        }
    }
}

void OtherAvatar::handleChangedAvatarEntityData() {
    PerformanceTimer perfTimer("attachments");

    // AVATAR ENTITY UPDATE FLOW
    // - if queueEditEntityMessage() sees "AvatarEntity" HostType it calls _myAvatar->storeAvatarEntityDataPayload()
    // - storeAvatarEntityDataPayload() saves the payload and flags the trait instance for the entity as updated,
    // - ClientTraitsHandler::sendChangedTraitsToMixer() sends the entity bytes to the mixer which relays them to other interfaces
    // - AvatarHashMap::processBulkAvatarTraits() on other interfaces calls avatar->processTraitInstance()
    // - AvatarData::processTraitInstance() calls storeAvatarEntityDataPayload(), which sets _avatarEntityDataChanged = true
    // - (My)Avatar::simulate() calls handleChangedAvatarEntityData() every frame which checks _avatarEntityDataChanged
    // and here we are...

    // AVATAR ENTITY DELETE FLOW
    // - EntityScriptingInterface::deleteEntity() calls _myAvatar->clearAvatarEntity() for deleted avatar entities
    // - clearAvatarEntity() removes the avatar entity and flags the trait instance for the entity as deleted
    // - ClientTraitsHandler::sendChangedTraitsToMixer() sends a deletion to the mixer which relays to other interfaces
    // - AvatarHashMap::processBulkAvatarTraits() on other interfaces calls avatar->processDeletedTraitInstace()
    // - AvatarData::processDeletedTraitInstance() calls clearAvatarEntity()
    // - AvatarData::clearAvatarEntity() sets _avatarEntityDataChanged = true and adds the ID to the detached list
    // - (My)Avatar::simulate() calls handleChangedAvatarEntityData() every frame which checks _avatarEntityDataChanged
    // and here we are...

    if (!_avatarEntityDataChanged) {
        return;
    }

    // each item with a new version, and each one taken away, waits its turn: AvatarManager::updateOtherAvatars takes a
    // few each frame, over all avatars, and builds them (OtherAvatarWornItems.h)
    OtherAvatarWornItems::get().intake(*this);
    setAvatarEntityDataChanged(false);
}

void OtherAvatar::onAddAttachedAvatarEntity(const QUuid& id) {
    for (uint32_t i = 0; i < _attachedAvatarEntities.size(); ++i) {
        if (_attachedAvatarEntities[i] == id) {
            return;
        }
    }
    _attachedAvatarEntities.push_back(id);
}

void OtherAvatar::onRemoveAttachedAvatarEntity(const QUuid& id) {
    for (uint32_t i = 0; i < _attachedAvatarEntities.size(); ++i) {
        if (_attachedAvatarEntities[i] == id) {
            if (i != _attachedAvatarEntities.size() - 1) {
                _attachedAvatarEntities[i] = _attachedAvatarEntities.back();
            }
            _attachedAvatarEntities.pop_back();
            break;
        }
    }
}

void OtherAvatar::updateAttachedAvatarEntities() {
    if (!_attachedAvatarEntities.empty()) {
        auto treeRenderer = DependencyManager::get<EntityTreeRenderer>();
        if (!treeRenderer) {
            return;
        }
        for (const QUuid& id : _attachedAvatarEntities) {
            treeRenderer->onEntityChanged(id);
        }
    }
}
