//
//  Model.cpp
//  interface/src/renderer
//
//  Created by Andrzej Kapolka on 10/18/13.
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "Model.h"

#include <QMetaType>
#include <QRunnable>
#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>

#include <mutex>
#include <set>
#include <unordered_map>

#include <glm/gtx/transform.hpp>
#include <glm/gtx/norm.hpp>
#include <glm/gtx/hash.hpp>

#include <shared/QtHelpers.h>
#include <GeometryUtil.h>
#include <PathUtils.h>
#include <SharedUtil.h>
#include <PerfStat.h>
#include <ViewFrustum.h>
#include <GLMHelpers.h>
#include <TBBHelpers.h>

#include <model-networking/SimpleMeshProxy.h>
#include <graphics-scripting/Forward.h>
#include <graphics/BufferViewHelpers.h>
#include <DualQuaternion.h>
#include <gpu/BackendChoice.h>
#include <procedural/Procedural.h>
#include <procedural/OneFetchWait.h>

#include <glm/gtc/packing.hpp>

#include "AbstractViewStateInterface.h"
#include "MeshPartPayload.h"

#include "RenderUtilsLogging.h"
#include <Trace.h>

#include <BlendshapeConstants.h>

using namespace std;

int nakedModelPointerTypeId = qRegisterMetaType<ModelPointer>();
int weakGeometryResourceBridgePointerTypeId = qRegisterMetaType<NetworkModel::WeakPointer>();
int vec3VectorTypeId = qRegisterMetaType<QVector<glm::vec3>>();
int normalTypeVecTypeId = qRegisterMetaType<QVector<NormalType>>("QVector<NormalType>");
float Model::FAKE_DIMENSION_PLACEHOLDER = -1.0f;
#define HTTP_INVALID_COM "http://invalid.com"

Model::Model(QObject* parent, SpatiallyNestable* spatiallyNestableOverride, uint64_t created) :
    QObject(parent),
    _renderGeometry(),
    _renderWatcher(_renderGeometry),
    _spatiallyNestableOverride(spatiallyNestableOverride),
    _translation(0.0f),
    _rotation(),
    _scale(1.0f, 1.0f, 1.0f),
    _scaleToFit(false),
    _scaleToFitDimensions(1.0f),
    _scaledToFit(false),
    _snapModelToRegistrationPoint(false),
    _snappedToRegistrationPoint(false),
    _url(HTTP_INVALID_COM),
    _renderItemKeyGlobalFlags(render::ItemKey::Builder().withVisible().withTagBits(render::hifi::TAG_ALL_VIEWS).build()),
    _created(created)
{
    // we may have been created in the network thread, but we live in the main thread
    if (_viewState) {
        moveToThread(_viewState->getMainThread());
    }

    setSnapModelToRegistrationPoint(true, glm::vec3(0.5f));

    connect(&_renderWatcher, &ModelResourceWatcher::finished, this, &Model::loadURLFinished);
}

Model::~Model() {
    deleteGeometry();
}

AbstractViewStateInterface* Model::_viewState = NULL;

QStringList Model::loadFailures() const {
    QStringList failures;
    if (_visualGeometryRequestFailed) {
        QString reason = _renderWatcher.getFailureReason();
        failures << "model " + _url.fileName() + ": " + (reason.isEmpty() ? QString("could not be loaded") : reason);
    } else if (_renderGeometry) {
        for (const auto& texture : _renderGeometry->failedTextures()) {
            failures << "texture " + texture;
        }
    }
    return failures;
}

bool Model::needsFixupInScene() const {
    return (_needsFixupInScene || !_addedToScene) && !_needsReload && isLoaded();
}

void Model::setTranslation(const glm::vec3& translation) {
    _translation = translation;
    updateRenderItems();
}

void Model::setRotation(const glm::quat& rotation) {
    _rotation = rotation;
    updateRenderItems();
}

// temporary HACK: set transform while avoiding implicit calls to updateRenderItems()
// TODO: make setRotation() and friends set flag to be used later to decide to updateRenderItems()
void Model::setTransformNoUpdateRenderItems(const Transform& transform) {
    _translation = transform.getTranslation();
    _rotation = transform.getRotation();
    // DO NOT call updateRenderItems() here!
}

Transform Model::getTransform() const {
    if (_overrideModelTransform) {
        Transform transform;
        transform.setTranslation(getOverrideTranslation());
        transform.setRotation(getOverrideRotation());
        transform.setScale(getScale());
        return transform;
    } else if (_spatiallyNestableOverride) {
        bool success;
        Transform transform = _spatiallyNestableOverride->getTransform(success);
        if (success) {
            transform.setScale(getScale());
            return transform;
        }
    }

    Transform transform;
    transform.setScale(getScale());
    transform.setTranslation(getTranslation());
    transform.setRotation(getRotation());
    return transform;
}

void Model::setScale(const glm::vec3& scale) {
    setScaleInternal(scale);
    // if anyone sets scale manually, then we are no longer scaled to fit
    _scaleToFit = false;
    _scaledToFit = false;
}

const float SCALE_CHANGE_EPSILON = 0.0000001f;

void Model::setScaleInternal(const glm::vec3& scale) {
    if (glm::distance(_scale, scale) > SCALE_CHANGE_EPSILON) {
        _scale = scale;
        assert(_scale.x != 0.0f && scale.y != 0.0f && scale.z != 0.0f);
        simulate(0.0f, true);
    }
}

void Model::setOffset(const glm::vec3& offset) {
    _offset = offset;

    // if someone manually sets our offset, then we are no longer snapped to center
    _snapModelToRegistrationPoint = false;
    _snappedToRegistrationPoint = false;
}

// main thread only: it walks the materials, which the main thread changes (a script's textures edit, the opacity check
// in areTexturesLoaded). Called from a script thread it raced those changes and could corrupt a material's texture map.
void Model::calculateTextureInfo() {
    _textureInfoRequested = false;
    if (!_hasCalculatedTextureInfo && isLoaded() && getNetworkModel()->areTexturesLoaded() && !_modelMeshRenderItems.isEmpty()) {
        size_t textureSize = 0;
        int textureCount = 0;
        bool allTexturesLoaded = true;
        foreach(auto renderItem, _modelMeshRenderItems) {
            auto meshPart = renderItem.get();
            textureSize += meshPart->getMaterialTextureSize();
            textureCount += meshPart->getMaterialTextureCount();
            allTexturesLoaded = allTexturesLoaded & meshPart->hasTextureInfo();
        }
        _renderInfoTextureSize = textureSize;
        _renderInfoTextureCount = textureCount;
        _hasCalculatedTextureInfo = allTexturesLoaded; // only do this once
    }
}

// off the main thread: the last values, and one queued request to work them out again if they aren't final
void Model::requestTextureInfo() {
    if (_hasCalculatedTextureInfo) {
        return;
    }
    if (QThread::currentThread() == thread()) {
        calculateTextureInfo();
    } else if (!_textureInfoRequested.exchange(true)) {
        // a weak pointer, not this: the caller's ModelPointer may be the last one, so the Model can go on the caller's
        // thread while the main thread runs the request; locked there, the main thread holds it while it works
        QMetaObject::invokeMethod(QCoreApplication::instance(), [weakModel = weak_from_this()] {
            if (auto model = weakModel.lock()) {
                model->calculateTextureInfo();
            }
        }, Qt::QueuedConnection);
    }
}

size_t Model::getRenderInfoTextureSize() {
    requestTextureInfo();
    return _renderInfoTextureSize;
}

int Model::getRenderInfoTextureCount() {
    requestTextureInfo();
    return _renderInfoTextureCount;
}

bool Model::shouldInvalidatePayloadShapeKey(int meshIndex) {
    if (!getNetworkModel()) {
        return true;
    }

    const HFMModel& hfmModel = getHFMModel();
    const auto& networkMeshes = getNetworkModel()->getMeshes();
    // if our index is ever out of range for either meshes or networkMeshes, then skip it, and set our _meshGroupsKnown
    // to false to rebuild out mesh groups.
    if (meshIndex < 0 || meshIndex >= (int)networkMeshes.size() || meshIndex >= (int)hfmModel.meshes.size()) {
        _needsFixupInScene = true;     // trigger remove/add cycle
        invalidCalculatedMeshBoxes();  // if we have to reload, we need to assume our mesh boxes are all invalid
        return true;
    }

    return false;
}

void Model::updateRenderItems() {
    if (!_addedToScene) {
        return;
    }

    _needsUpdateClusterMatrices = true;
    _renderItemsNeedUpdate = false;

    // queue up this work for later processing, at the end of update and just before rendering.
    // the application will ensure only the last lambda is actually invoked.
    void* key = (void*)this;
    std::weak_ptr<Model> weakSelf = shared_from_this();
    AbstractViewStateInterface::instance()->pushPostUpdateLambda(key, [weakSelf]() {

        // do nothing, if the model has already been destroyed.
        auto self = weakSelf.lock();
        if (!self || !self->isLoaded()) {
            return;
        }

        // lazy update of cluster matrices used for rendering.
        // We need to update them here so we can correctly update the bounding box.
        self->updateClusterMatrices();

        Transform modelTransform = self->getTransform();
        modelTransform.setScale(glm::vec3(1.0f));

        PrimitiveMode primitiveMode = self->getPrimitiveMode();
        auto renderItemKeyGlobalFlags = self->getRenderItemKeyGlobalFlags();
        bool cauterized = self->isCauterized();

        render::Transaction transaction;
        for (int i = 0; i < (int) self->_modelMeshRenderItemIDs.size(); i++) {
            auto itemID = self->_modelMeshRenderItemIDs[i];

            const auto& shapeState = self->getShapeState(i);

            auto skinDeformerIndex = shapeState._skinDeformerIndex;

            bool invalidatePayloadShapeKey = self->shouldInvalidatePayloadShapeKey(shapeState._meshIndex);

            if (skinDeformerIndex != hfm::UNDEFINED_KEY) {
                const auto& meshState = self->getMeshState(skinDeformerIndex);
                bool useDualQuaternionSkinning = self->getUseDualQuaternionSkinning();

                transaction.updateItem<ModelMeshPartPayload>(itemID, [modelTransform, meshState, useDualQuaternionSkinning,
                                                                      invalidatePayloadShapeKey, primitiveMode, renderItemKeyGlobalFlags, cauterized](ModelMeshPartPayload& data) {
                    if (useDualQuaternionSkinning) {
                        data.updateClusterBuffer(meshState.clusterDualQuaternions);
                    } else {
                        data.updateClusterBuffer(meshState.clusterMatrices);
                    }

                    Transform renderTransform = modelTransform;
                    data.updateTransform(renderTransform);
                    if (useDualQuaternionSkinning) {
                        data.updateSkinnedBound(modelTransform, meshState.clusterDualQuaternions);
                    } else {
                        data.updateSkinnedBound(modelTransform, meshState.clusterMatrices);
                    }

                    data.setCauterized(cauterized);
                    data.updateKey(renderItemKeyGlobalFlags);
                    data.setShapeKey(invalidatePayloadShapeKey, primitiveMode, useDualQuaternionSkinning);
                });
            } else {
                transaction.updateItem<ModelMeshPartPayload>(itemID, [modelTransform, shapeState, invalidatePayloadShapeKey, primitiveMode, renderItemKeyGlobalFlags](ModelMeshPartPayload& data) {
                    
                    Transform renderTransform = modelTransform;
                    renderTransform = modelTransform.worldTransform(shapeState._rootFromJointTransform);
                    data.updateTransform(renderTransform);

                    data.updateKey(renderItemKeyGlobalFlags);
                    data.setShapeKey(invalidatePayloadShapeKey, primitiveMode, false);
                }); 
            }
        }

        AbstractViewStateInterface::instance()->getMain3DScene()->enqueueTransaction(transaction);
    });
}

void Model::setRenderItemsNeedUpdate() {
    _renderItemsNeedUpdate = true;
    emit requestRenderUpdate();
}

void Model::reset() {
    if (isLoaded()) {
        const HFMModel& hfmModel = getHFMModel();
        _rig.reset(hfmModel);
        emit rigReset();
        emit rigReady();
    }
}

void Model::updateShapeStatesFromRig() {
    for (auto& shape : _shapeStates) {
        uint32_t jointId = shape._jointIndex;
        if (jointId < (uint32_t) _rig.getJointStateCount()) {
            shape._rootFromJointTransform = _rig.getJointTransform(jointId);
        }
    }
}

bool Model::updateGeometry() {
    bool needFullUpdate = false;

    if (!isLoaded()) {
        return false;
    }

    _needsReload = false;

    // TODO: should all Models have a valid _rig?
    if (_rig.jointStatesEmpty() && getHFMModel().joints.size() > 0) {
        initJointStates();
        assert(_meshStates.empty());

        const HFMModel& hfmModel = getHFMModel();

        const auto& shapes = hfmModel.shapes;
        _shapeStates.resize(shapes.size());
        for (uint32_t s = 0; s < (uint32_t) shapes.size(); ++s) {
            auto& shapeState = _shapeStates[s];
            shapeState._jointIndex = shapes[s].joint;
            shapeState._meshIndex = shapes[s].mesh;
            shapeState._meshPartIndex = shapes[s].meshPart;
            shapeState._skinDeformerIndex = shapes[s].skinDeformer;
        }
        updateShapeStatesFromRig();

        const auto& hfmSkinDeformers = hfmModel.skinDeformers;
        for (uint32_t i = 0; i < (uint32_t) hfmSkinDeformers.size(); i++) {
            const auto& dynT =  hfmSkinDeformers[i];
            MeshState state;
            state.clusterDualQuaternions.resize(dynT.clusters.size());
            state.clusterMatrices.resize(dynT.clusters.size());
            _meshStates.push_back(state);
        }

        needFullUpdate = true;
        emit rigReady();
    }

    return needFullUpdate;
}

// virtual
void Model::initJointStates() {
    const HFMModel& hfmModel = getHFMModel();
    glm::mat4 modelOffset = glm::scale(_scale) * glm::translate(_offset);

    _rig.initJointStates(hfmModel, modelOffset);
}

// whether a shape's material is drawn on both sides (a cull mode of none), so its faces can be picked from either side
static bool shapeIsDoubleSided(const HFMModel& hfmModel, int shapeID) {
    if (shapeID < 0 || shapeID >= (int)hfmModel.shapes.size()) {
        return false;
    }
    const uint32_t materialIndex = hfmModel.shapes[shapeID].material;
    if (materialIndex >= hfmModel.materials.size()) {
        return false;
    }
    const auto& material = hfmModel.materials[materialIndex]._material;
    return material && material->getCullFaceMode() == graphics::MaterialKey::CULL_NONE;
}

bool Model::findRayIntersectionAgainstSubMeshes(const glm::vec3& origin, const glm::vec3& direction, float& distance,
                                                BoxFace& face, glm::vec3& surfaceNormal, QVariantMap& extraInfo,
                                                bool pickAgainstTriangles, bool allowBackface) {
    bool intersectedSomething = false;

    // if we aren't active, we can't pick yet...
    if (!isActive()) {
        return intersectedSomething;
    }

    // extents is the entity relative, scaled, centered extents of the entity
    glm::mat4 modelToWorldMatrix = createMatFromQuatAndPos(_rotation, _translation);
    glm::mat4 worldToModelMatrix = glm::inverse(modelToWorldMatrix);

    Extents modelExtents = getMeshExtents(); // NOTE: unrotated

    glm::vec3 dimensions = modelExtents.maximum - modelExtents.minimum;
    glm::vec3 corner = -(dimensions * _registrationPoint); // since we're going to do the picking in the model frame of reference
    AABox modelFrameBox(corner, dimensions);

    glm::vec3 modelFrameOrigin = glm::vec3(worldToModelMatrix * glm::vec4(origin, 1.0f));
    glm::vec3 modelFrameDirection = glm::vec3(worldToModelMatrix * glm::vec4(direction, 0.0f));

    // we can use the AABox's intersection by mapping our origin and direction into the model frame
    // and testing intersection there.
    if (modelFrameBox.findRayIntersection(modelFrameOrigin, modelFrameDirection, 1.0f / modelFrameDirection, distance, face, surfaceNormal)) {
        QMutexLocker locker(&_mutex);

        float bestDistance = FLT_MAX;
        BoxFace bestFace;
        Triangle bestModelTriangle;
        Triangle bestWorldTriangle;
        glm::vec3 bestWorldIntersectionPoint;
        glm::vec3 bestMeshIntersectionPoint;
        int bestPartIndex = 0;
        int bestShapeID = 0;
        int bestSubMeshIndex = 0;

        const HFMModel& hfmModel = getHFMModel();
        if (!_triangleSetsValid) {
            calculateTriangleSets(hfmModel);
        }

        glm::mat4 meshToModelMatrix = glm::scale(_scale) * glm::translate(_offset);
        glm::mat4 meshToWorldMatrix = modelToWorldMatrix * meshToModelMatrix;
        glm::mat4 worldToMeshMatrix = glm::inverse(meshToWorldMatrix);

        glm::vec3 meshFrameOrigin = glm::vec3(worldToMeshMatrix * glm::vec4(origin, 1.0f));
        glm::vec3 meshFrameDirection = glm::vec3(worldToMeshMatrix * glm::vec4(direction, 0.0f));
        glm::vec3 meshFrameInvDirection = 1.0f / meshFrameDirection;

        int shapeID = 0;
        int subMeshIndex = 0;

        std::vector<SortedTriangleSet> sortedTriangleSets;
        for (auto& meshTriangleSets : _modelSpaceMeshTriangleSets) {
            int partIndex = 0;
            for (auto& partTriangleSet : meshTriangleSets) {
                float priority = FLT_MAX;
                if (partTriangleSet.getBounds().contains(meshFrameOrigin)) {
                    priority = 0.0f;
                } else {
                    float partBoundDistance = FLT_MAX;
                    BoxFace partBoundFace;
                    glm::vec3 partBoundNormal;
                    if (partTriangleSet.getBounds().findRayIntersection(meshFrameOrigin, meshFrameDirection, meshFrameInvDirection,
                                                                        partBoundDistance, partBoundFace, partBoundNormal)) {
                        priority = partBoundDistance;
                    }
                }

                if (priority < FLT_MAX) {
                    sortedTriangleSets.emplace_back(priority, &partTriangleSet, partIndex, shapeID, subMeshIndex);
                }
                partIndex++;
                shapeID++;
            }
            subMeshIndex++;
        }

        if (sortedTriangleSets.size() > 1) {
            static auto comparator = [](const SortedTriangleSet& left, const SortedTriangleSet& right) { return left.distance < right.distance; };
            std::sort(sortedTriangleSets.begin(), sortedTriangleSets.end(), comparator);
        }

        for (auto it = sortedTriangleSets.begin(); it != sortedTriangleSets.end(); ++it) {
            const SortedTriangleSet& sortedTriangleSet = *it;
            // We can exit once triangleSetDistance > bestDistance
            if (sortedTriangleSet.distance > bestDistance) {
                break;
            }
            float triangleSetDistance = FLT_MAX;
            BoxFace triangleSetFace;
            Triangle triangleSetTriangle;
            // a part drawn on both sides (a double-sided material: glTF's doubleSided, a cull mode of none) is picked
            // on both sides too; a face the visitor sees is a face they can click
            const bool bothSides = allowBackface || shapeIsDoubleSided(hfmModel, sortedTriangleSet.shapeID);
            if (sortedTriangleSet.triangleSet->findRayIntersection(meshFrameOrigin, meshFrameDirection, meshFrameInvDirection, triangleSetDistance, triangleSetFace,
                                                                   triangleSetTriangle, pickAgainstTriangles, bothSides)) {
                if (triangleSetDistance < bestDistance) {
                    bestDistance = triangleSetDistance;
                    intersectedSomething = true;
                    bestFace = triangleSetFace;
                    bestModelTriangle = triangleSetTriangle;
                    bestWorldTriangle = triangleSetTriangle * meshToWorldMatrix;
                    glm::vec3 meshIntersectionPoint = meshFrameOrigin + (meshFrameDirection * triangleSetDistance);
                    glm::vec3 worldIntersectionPoint = glm::vec3(meshToWorldMatrix * glm::vec4(meshIntersectionPoint, 1.0f));
                    bestWorldIntersectionPoint = worldIntersectionPoint;
                    bestMeshIntersectionPoint = meshIntersectionPoint;
                    bestPartIndex = sortedTriangleSet.partIndex;
                    bestShapeID = sortedTriangleSet.shapeID;
                    bestSubMeshIndex = sortedTriangleSet.subMeshIndex;
                }
            }
        }

        /**jsdoc
         * A submesh intersection point.
         * @typedef {object} SubmeshIntersection
         * @property {Vec3} worldIntersectionPoint - The intersection point in world coordinates.
         * @property {Vec3} meshIntersectionPoint - The intersection point in model coordinates.
         * @property {number} partIndex - The index of the intersected mesh part within the submesh.
         * @property {number} shapeID - The index of the mesh part within the model.
         * @property {number} subMeshIndex - The index of the intersected submesh within the model.
         * @property {string} subMeshName - The name of the intersected submesh.
         * @property {Triangle} subMeshTriangleWorld - The vertices of the intersected mesh part triangle in world coordinates.
         * @property {Vec3} subMeshNormal - The normal of the intersected mesh part triangle in model coordinates.
         * @property {Triangle} subMeshTriangle - The vertices of the intersected mesh part triangle in model coordinates.
         */
        // TIVOLI_PICK_DIAG in the environment: a precise pick that passes the model's box but no triangle logs what it
        // saw (the sets' bounds in the mesh frame, the ray there, and whether the other side of the faces would have
        // been hit), to tell a misplaced set from reversed winding (the unclickable models of 2026-10-30)
        static const bool PICK_DIAG = qEnvironmentVariableIsSet("TIVOLI_PICK_DIAG");
        if (PICK_DIAG && pickAgainstTriangles && !intersectedSomething) {
            qDebug() << "PICKDIAG miss" << _url.toString() << "modelExtents" << modelExtents.minimum << modelExtents.maximum
                     << "meshFrameOrigin" << meshFrameOrigin << "dir" << meshFrameDirection << "sets" << sortedTriangleSets.size()
                     << "of" << _modelSpaceMeshTriangleSets.size() << "meshes";
            for (const auto& set : sortedTriangleSets) {
                float backDistance = FLT_MAX;
                BoxFace backFace;
                Triangle backTriangle;
                bool backHit = set.triangleSet->findRayIntersection(meshFrameOrigin, meshFrameDirection, meshFrameInvDirection,
                                                                     backDistance, backFace, backTriangle, true, true);
                // brute force over the set's triangles, past the tree: how many a ray through them would hit (either
                // side), how many are degenerate, and how close the ray line passes to any vertex
                int bruteHits = 0, degenerate = 0;
                float nearestVertex = FLT_MAX, bruteDistance = FLT_MAX;
                const glm::vec3 unitDir = glm::normalize(meshFrameDirection);
                for (const auto& tri : set.triangleSet->getTriangles()) {
                    if (glm::length(glm::cross(tri.v1 - tri.v0, tri.v2 - tri.v0)) < 1.0e-12f) {
                        degenerate++;
                    }
                    float d;
                    if (findRayTriangleIntersection(meshFrameOrigin, meshFrameDirection, tri, d, true)) {
                        bruteHits++;
                        bruteDistance = std::min(bruteDistance, d);
                    }
                    for (const glm::vec3& v : { tri.v0, tri.v1, tri.v2 }) {
                        glm::vec3 toV = v - meshFrameOrigin;
                        nearestVertex = std::min(nearestVertex, glm::length(toV - unitDir * glm::dot(toV, unitDir)));
                    }
                }
                // an aimed ray, straight down at the first triangle's centre through the tree: proves the set itself is
                // pickable where it has a surface (a hollow shape's bounds are mostly empty space)
                bool aimedHit = false;
                float aimedDistance = FLT_MAX;
                if (!set.triangleSet->getTriangles().empty()) {
                    const Triangle& first = set.triangleSet->getTriangles().front();
                    const glm::vec3 centre = (first.v0 + first.v1 + first.v2) / 3.0f;
                    const float above = set.triangleSet->getBounds().getDimensions().y + 1.0f;
                    const glm::vec3 aimedOrigin = centre + glm::vec3(0.0f, above, 0.0f);
                    const glm::vec3 aimedDir(0.0f, -1.0f, 0.0f);
                    BoxFace aimedFace;
                    Triangle aimedTriangle;
                    aimedHit = set.triangleSet->findRayIntersection(aimedOrigin, aimedDir, 1.0f / aimedDir, aimedDistance, aimedFace, aimedTriangle, true, true);
                }
                qDebug() << "PICKDIAG   set shape" << set.shapeID << "aimedRayAtFirstTriangle" << aimedHit << (aimedHit ? aimedDistance : -1.0f)
                         << "bounds" << set.triangleSet->getBounds().getCorner()
                         << set.triangleSet->getBounds().getDimensions() << "triangles" << set.triangleSet->size()
                         << "boundsDistance" << set.distance << "treeHitWithBackfaces" << backHit << (backHit ? backDistance : -1.0f)
                         << "bruteHits" << bruteHits << bruteDistance << "degenerate" << degenerate << "nearestVertexToRayLine" << nearestVertex
                         << "doubleSided" << shapeIsDoubleSided(hfmModel, set.shapeID);
            }
        }

        if (intersectedSomething) {
            distance = bestDistance;
            face = bestFace;
            surfaceNormal = bestWorldTriangle.getNormal();
            extraInfo["worldIntersectionPoint"] = vec3toVariant(bestWorldIntersectionPoint);
            extraInfo["meshIntersectionPoint"] = vec3toVariant(bestMeshIntersectionPoint);
            extraInfo["partIndex"] = bestPartIndex;
            extraInfo["shapeID"] = bestShapeID;
            if (pickAgainstTriangles) {
                extraInfo["subMeshIndex"] = bestSubMeshIndex;
                extraInfo["subMeshName"] = hfmModel.getModelNameOfMesh(bestSubMeshIndex);
                extraInfo["subMeshTriangleWorld"] = QVariantMap{
                    { "v0", vec3toVariant(bestWorldTriangle.v0) },
                    { "v1", vec3toVariant(bestWorldTriangle.v1) },
                    { "v2", vec3toVariant(bestWorldTriangle.v2) },
                };
                extraInfo["subMeshNormal"] = vec3toVariant(bestModelTriangle.getNormal());
                extraInfo["subMeshTriangle"] = QVariantMap{
                    { "v0", vec3toVariant(bestModelTriangle.v0) },
                    { "v1", vec3toVariant(bestModelTriangle.v1) },
                    { "v2", vec3toVariant(bestModelTriangle.v2) },
                };
            }
        }
    }

    return intersectedSomething;
}

bool Model::findParabolaIntersectionAgainstSubMeshes(const glm::vec3& origin, const glm::vec3& velocity, const glm::vec3& acceleration,
                                                     float& parabolicDistance, BoxFace& face, glm::vec3& surfaceNormal, QVariantMap& extraInfo,
                                                     bool pickAgainstTriangles, bool allowBackface) {
    bool intersectedSomething = false;

    // if we aren't active, we can't pick yet...
    if (!isActive()) {
        return intersectedSomething;
    }

    // extents is the entity relative, scaled, centered extents of the entity
    glm::mat4 modelToWorldMatrix = createMatFromQuatAndPos(_rotation, _translation);
    glm::mat4 worldToModelMatrix = glm::inverse(modelToWorldMatrix);

    Extents modelExtents = getMeshExtents(); // NOTE: unrotated

    glm::vec3 dimensions = modelExtents.maximum - modelExtents.minimum;
    glm::vec3 corner = -(dimensions * _registrationPoint); // since we're going to do the picking in the model frame of reference
    AABox modelFrameBox(corner, dimensions);

    glm::vec3 modelFrameOrigin = glm::vec3(worldToModelMatrix * glm::vec4(origin, 1.0f));
    glm::vec3 modelFrameVelocity = glm::vec3(worldToModelMatrix * glm::vec4(velocity, 0.0f));
    glm::vec3 modelFrameAcceleration = glm::vec3(worldToModelMatrix * glm::vec4(acceleration, 0.0f));

    // we can use the AABox's intersection by mapping our origin and direction into the model frame
    // and testing intersection there.
    if (modelFrameBox.findParabolaIntersection(modelFrameOrigin, modelFrameVelocity, modelFrameAcceleration, parabolicDistance, face, surfaceNormal)) {
        QMutexLocker locker(&_mutex);

        float bestDistance = FLT_MAX;
        BoxFace bestFace;
        Triangle bestModelTriangle;
        Triangle bestWorldTriangle;
        glm::vec3 bestWorldIntersectionPoint;
        glm::vec3 bestMeshIntersectionPoint;
        int bestPartIndex = 0;
        int bestShapeID = 0;
        int bestSubMeshIndex = 0;

        const HFMModel& hfmModel = getHFMModel();
        if (!_triangleSetsValid) {
            calculateTriangleSets(hfmModel);
        }

        glm::mat4 meshToModelMatrix = glm::scale(_scale) * glm::translate(_offset);
        glm::mat4 meshToWorldMatrix = modelToWorldMatrix * meshToModelMatrix;
        glm::mat4 worldToMeshMatrix = glm::inverse(meshToWorldMatrix);

        glm::vec3 meshFrameOrigin = glm::vec3(worldToMeshMatrix * glm::vec4(origin, 1.0f));
        glm::vec3 meshFrameVelocity = glm::vec3(worldToMeshMatrix * glm::vec4(velocity, 0.0f));
        glm::vec3 meshFrameAcceleration = glm::vec3(worldToMeshMatrix * glm::vec4(acceleration, 0.0f));

        int shapeID = 0;
        int subMeshIndex = 0;

        std::vector<SortedTriangleSet> sortedTriangleSets;
        for (auto& meshTriangleSets : _modelSpaceMeshTriangleSets) {
            int partIndex = 0;
            for (auto& partTriangleSet : meshTriangleSets) {
                float priority = FLT_MAX;
                if (partTriangleSet.getBounds().contains(meshFrameOrigin)) {
                    priority = 0.0f;
                } else {
                    float partBoundDistance = FLT_MAX;
                    BoxFace partBoundFace;
                    glm::vec3 partBoundNormal;
                    if (partTriangleSet.getBounds().findParabolaIntersection(meshFrameOrigin, meshFrameVelocity, meshFrameAcceleration,
                                                                             partBoundDistance, partBoundFace, partBoundNormal)) {
                        priority = partBoundDistance;
                    }
                }

                if (priority < FLT_MAX) {
                    sortedTriangleSets.emplace_back(priority, &partTriangleSet, partIndex, shapeID, subMeshIndex);
                }
                partIndex++;
                shapeID++;
            }
            subMeshIndex++;
        }

        if (sortedTriangleSets.size() > 1) {
            static auto comparator = [](const SortedTriangleSet& left, const SortedTriangleSet& right) { return left.distance < right.distance; };
            std::sort(sortedTriangleSets.begin(), sortedTriangleSets.end(), comparator);
        }

        for (auto it = sortedTriangleSets.begin(); it != sortedTriangleSets.end(); ++it) {
            const SortedTriangleSet& sortedTriangleSet = *it;
            // We can exit once triangleSetDistance > bestDistance
            if (sortedTriangleSet.distance > bestDistance) {
                break;
            }
            float triangleSetDistance = FLT_MAX;
            BoxFace triangleSetFace;
            Triangle triangleSetTriangle;
            if (sortedTriangleSet.triangleSet->findParabolaIntersection(meshFrameOrigin, meshFrameVelocity, meshFrameAcceleration,
                                                                        triangleSetDistance, triangleSetFace, triangleSetTriangle,
                                                                        pickAgainstTriangles, allowBackface)) {
                if (triangleSetDistance < bestDistance) {
                    bestDistance = triangleSetDistance;
                    intersectedSomething = true;
                    bestFace = triangleSetFace;
                    bestModelTriangle = triangleSetTriangle;
                    bestWorldTriangle = triangleSetTriangle * meshToWorldMatrix;
                    glm::vec3 meshIntersectionPoint = meshFrameOrigin + meshFrameVelocity * triangleSetDistance +
                        0.5f * meshFrameAcceleration * triangleSetDistance * triangleSetDistance;
                    glm::vec3 worldIntersectionPoint = origin + velocity * triangleSetDistance +
                        0.5f * acceleration * triangleSetDistance * triangleSetDistance;
                    bestWorldIntersectionPoint = worldIntersectionPoint;
                    bestMeshIntersectionPoint = meshIntersectionPoint;
                    bestPartIndex = sortedTriangleSet.partIndex;
                    bestShapeID = sortedTriangleSet.shapeID;
                    bestSubMeshIndex = sortedTriangleSet.subMeshIndex;
                    // These sets can overlap, so we can't exit early if we find something
                }
            }
        }

        if (intersectedSomething) {
            parabolicDistance = bestDistance;
            face = bestFace;
            surfaceNormal = bestWorldTriangle.getNormal();
            extraInfo["worldIntersectionPoint"] = vec3toVariant(bestWorldIntersectionPoint);
            extraInfo["meshIntersectionPoint"] = vec3toVariant(bestMeshIntersectionPoint);
            extraInfo["partIndex"] = bestPartIndex;
            extraInfo["shapeID"] = bestShapeID;
            if (pickAgainstTriangles) {
                extraInfo["subMeshIndex"] = bestSubMeshIndex;
                extraInfo["subMeshName"] = hfmModel.getModelNameOfMesh(bestSubMeshIndex);
                extraInfo["subMeshTriangleWorld"] = QVariantMap{
                    { "v0", vec3toVariant(bestWorldTriangle.v0) },
                    { "v1", vec3toVariant(bestWorldTriangle.v1) },
                    { "v2", vec3toVariant(bestWorldTriangle.v2) },
                };
                extraInfo["subMeshNormal"] = vec3toVariant(bestModelTriangle.getNormal());
                extraInfo["subMeshTriangle"] = QVariantMap{
                    { "v0", vec3toVariant(bestModelTriangle.v0) },
                    { "v1", vec3toVariant(bestModelTriangle.v1) },
                    { "v2", vec3toVariant(bestModelTriangle.v2) },
                };
            }
        }
    }

    return intersectedSomething;
}

glm::mat4 Model::getWorldToHFMMatrix() const {
    glm::mat4 hfmToModelMatrix = glm::scale(_scale) * glm::translate(_offset);
    glm::mat4 modelToWorldMatrix = createMatFromQuatAndPos(_rotation, _translation);
    glm::mat4 worldToHFMMatrix = glm::inverse(modelToWorldMatrix * hfmToModelMatrix);
    return worldToHFMMatrix;
}

// TODO: deprecate and remove
MeshProxyList Model::getMeshes() const {
    MeshProxyList result;
    const NetworkModel::Pointer& renderGeometry = getNetworkModel();
    const NetworkModel::GeometryMeshes& meshes = renderGeometry->getMeshes();

    if (!isLoaded()) {
        return result;
    }

    Transform offset;
    offset.setScale(_scale);
    offset.postTranslate(_offset);
    glm::mat4 offsetMat = offset.getMatrix();

    for (std::shared_ptr<const graphics::Mesh> mesh : meshes) {
        if (!mesh) {
            continue;
        }

        MeshProxy* meshProxy = new SimpleMeshProxy(
            mesh->map(
                [=](glm::vec3 position) {
                    return glm::vec3(offsetMat * glm::vec4(position, 1.0f));
                },
                [=](glm::vec3 color) { return color; },
                [=](glm::vec3 normal) {
                    return glm::normalize(glm::vec3(offsetMat * glm::vec4(normal, 0.0f)));
                },
                [&](uint32_t index) { return index; }));
        meshProxy->setObjectName(mesh->displayName.c_str());
        result << meshProxy;
    }

    return result;
}

bool Model::replaceScriptableModelMeshPart(scriptable::ScriptableModelBasePointer newModel, int meshIndex, int partIndex) {
    QMutexLocker lock(&_mutex);

    if (!isLoaded()) {
        qDebug() << "!isLoaded" << this;
        return false;
    }

    if (!newModel || !newModel->meshes.size()) {
        qDebug() << "!newModel.meshes.size()" << this;
        return false;
    }

    const auto& meshes = newModel->meshes;
    render::Transaction transaction;
    const render::ScenePointer& scene = AbstractViewStateInterface::instance()->getMain3DScene();

    meshIndex = max(meshIndex, 0);
    partIndex = max(partIndex, 0);

    if (meshIndex >= (int)meshes.size()) {
        qDebug() << meshIndex << "meshIndex >= newModel.meshes.size()" << meshes.size();
        return false;
    }

    auto mesh = meshes[meshIndex].getMeshPointer();

    if (partIndex >= (int)mesh->getNumParts()) {
        qDebug() << partIndex << "partIndex >= mesh->getNumParts()" << mesh->getNumParts();
        return false;
    }
    {
        // update visual geometry
        render::Transaction transaction;
        for (int i = 0; i < (int) _modelMeshRenderItemIDs.size(); i++) {
            auto itemID = _modelMeshRenderItemIDs[i];
            auto& shape = _shapeStates[i];
            // TODO: check to see if .partIndex matches too
            if (shape._meshIndex == (uint32_t) meshIndex) {
                transaction.updateItem<ModelMeshPartPayload>(itemID, [=](ModelMeshPartPayload& data) {
                    data.updateMeshPart(mesh, partIndex);
                });
            }
        }
        scene->enqueueTransaction(transaction);
    }
    // update triangles for picking
    {
        HFMModel hfmModel;
        for (const auto& newMesh : meshes) {
            HFMMesh mesh;
            mesh._mesh = newMesh.getMeshPointer();
            mesh.vertices = buffer_helpers::mesh::attributeToVector<glm::vec3>(mesh._mesh, gpu::Stream::POSITION);
            int numParts = (int)newMesh.getMeshPointer()->getNumParts();
            for (int partID = 0; partID < numParts; partID++) {
                HFMMeshPart part;
                part.triangleIndices = buffer_helpers::bufferToVector<int>(mesh._mesh->getIndexBuffer(), "part.triangleIndices");
                mesh.parts.push_back(part);
            }
            {
                foreach (const glm::vec3& vertex, mesh.vertices) {
                    glm::vec3 transformedVertex = glm::vec3(mesh.modelTransform * glm::vec4(vertex, 1.0f));
                    hfmModel.meshExtents.minimum = glm::min(hfmModel.meshExtents.minimum, transformedVertex);
                    hfmModel.meshExtents.maximum = glm::max(hfmModel.meshExtents.maximum, transformedVertex);
                    mesh.meshExtents.minimum = glm::min(mesh.meshExtents.minimum, transformedVertex);
                    mesh.meshExtents.maximum = glm::max(mesh.meshExtents.maximum, transformedVertex);
                }
            }
            hfmModel.meshes.push_back(mesh);
        }
        calculateTriangleSets(hfmModel);
    }
    return true;
}

scriptable::ScriptableModelBase Model::getScriptableModel() {
    QMutexLocker lock(&_mutex);
    scriptable::ScriptableModelBase result;

    if (!isLoaded()) {
        qCDebug(renderutils) << "Model::getScriptableModel -- !isLoaded";
        return result;
    }

    const HFMModel& hfmModel = getHFMModel();
    uint32_t numberOfMeshes = (uint32_t)hfmModel.meshes.size();
    // a shape's material and its name exist once the model's render items do (createRenderItemSet, when it is added to
    // the scene); until then, and for a part past the model's shapes, a part has neither
    const int numberOfShapes = (int)hfmModel.shapes.size();
    static const std::string NO_NAME;
    int shapeID = 0;
    for (uint32_t i = 0; i < numberOfMeshes; i++) {
        const HFMMesh& hfmMesh = hfmModel.meshes.at(i);
        if (auto mesh = hfmMesh._mesh) {
            result.append(mesh);

            int numParts = (int)mesh->getNumParts();
            for (int partIndex = 0; partIndex < numParts; partIndex++) {
                const std::string& materialName =
                    shapeID < (int)_modelMeshMaterialNames.size() ? _modelMeshMaterialNames[shapeID] : NO_NAME;
                if (shapeID < numberOfShapes) {
                    result.appendMaterial(graphics::MaterialLayer(getNetworkModel()->getShapeMaterial(shapeID), 0),
                                          shapeID, materialName);
                }

                {
                    std::unique_lock<std::mutex> lock(_materialMappingMutex);
                    auto mappedMaterialIter = _materialMapping.find(shapeID);
                    if (mappedMaterialIter != _materialMapping.end()) {
                        auto mappedMaterials = mappedMaterialIter->second;
                        for (auto& mappedMaterial : mappedMaterials) {
                            result.appendMaterial(mappedMaterial, shapeID, materialName);
                        }
                    }
                }
                shapeID++;
            }
        }
    }
    result.appendMaterialNames(_modelMeshMaterialNames);
    return result;
}

// A skinned mesh's points where its clusters put them at the bind pose, as it's drawn at rest: each vertex's weighted
// joint global transforms times inverse bind matrices. Its node doesn't place a skinned mesh: under a glTF armature at
// 1/100 scale the node put the picking triangles at a hundredth of the body, and a click on it found nothing. When the
// file's rest pose is its bind pose (the usual case) every cluster's matrix is the same, the mesh's bind placement,
// and that one matrix places every point. Otherwise each point takes its own weights; the triangle list's points are
// the mesh's own with duplicates merged, so they find their weights by position, and a point without weights stays by
// the node.
static bool sameMatrix(const glm::mat4& a, const glm::mat4& b) {
    const float EPSILON = 1.0e-4f;
    for (int column = 0; column < 4; column++) {
        for (int row = 0; row < 4; row++) {
            const float x = a[column][row];
            const float y = b[column][row];
            if (fabsf(x - y) > EPSILON * std::max(1.0f, std::max(fabsf(x), fabsf(y)))) {
                return false;
            }
        }
    }
    return true;
}

static std::vector<glm::vec3> skinnedBindPosePoints(const HFMModel& hfmModel, const hfm::Mesh& mesh,
                                                    const hfm::SkinDeformer& skin, const glm::mat4& nodeTransform,
                                                    const std::vector<glm::vec3>& points) {
    std::vector<glm::mat4> clusterBindMatrices(skin.clusters.size());
    bool allSame = true;
    for (size_t i = 0; i < skin.clusters.size(); i++) {
        const hfm::Cluster& cluster = skin.clusters[i];
        clusterBindMatrices[i] = cluster.jointIndex < hfmModel.joints.size()
            ? hfmModel.joints[cluster.jointIndex].globalTransform * cluster.inverseBindMatrix : nodeTransform;
        allSame = allSame && sameMatrix(clusterBindMatrices[i], clusterBindMatrices[0]);
    }
    if (allSame && !clusterBindMatrices.empty()) {
        std::vector<glm::vec3> bindPosePoints;
        bindPosePoints.reserve(points.size());
        for (const auto& point : points) {
            bindPosePoints.push_back(glm::vec3(clusterBindMatrices[0] * glm::vec4(point, 1.0f)));
        }
        return bindPosePoints;
    }
    const size_t perVertex = mesh.clusterWeightsPerVertex;
    std::unordered_map<glm::vec3, glm::vec3> bindPoseByPoint;
    bindPoseByPoint.reserve(mesh.vertices.size());
    for (int vertexIndex = 0; vertexIndex < mesh.vertices.size(); vertexIndex++) {
        const glm::vec3& point = mesh.vertices[vertexIndex];
        if (bindPoseByPoint.count(point)) {
            continue;
        }
        glm::vec3 bindPosition(0.0f);
        float totalWeight = 0.0f;
        for (size_t k = 0; k < perVertex; k++) {
            const size_t at = (size_t)vertexIndex * perVertex + k;
            if (at >= mesh.clusterWeights.size() || at >= mesh.clusterIndices.size()) {
                break;
            }
            const float weight = (float)mesh.clusterWeights[at] / 65535.0f;
            const uint16_t clusterIndex = mesh.clusterIndices[at];
            if (weight > 0.0f && clusterIndex < clusterBindMatrices.size()) {
                bindPosition += weight * glm::vec3(clusterBindMatrices[clusterIndex] * glm::vec4(point, 1.0f));
                totalWeight += weight;
            }
        }
        bindPoseByPoint[point] = totalWeight > 0.0f ? bindPosition / totalWeight : glm::vec3(nodeTransform * glm::vec4(point, 1.0f));
    }
    std::vector<glm::vec3> bindPosePoints;
    bindPosePoints.reserve(points.size());
    for (const auto& point : points) {
        auto found = bindPoseByPoint.find(point);
        bindPosePoints.push_back(found != bindPoseByPoint.end() ? found->second : glm::vec3(nodeTransform * glm::vec4(point, 1.0f)));
    }
    return bindPosePoints;
}

void Model::calculateTriangleSets(const HFMModel& hfmModel) {
    PROFILE_RANGE(render, __FUNCTION__);

    uint32_t meshInstanceCount = 0;
    uint32_t lastMeshForInstanceCount = hfm::UNDEFINED_KEY;
    for (const auto& shape : hfmModel.shapes) {
        if (shape.mesh != lastMeshForInstanceCount) {
            ++meshInstanceCount;
        }
        lastMeshForInstanceCount = shape.mesh;
    }

    _triangleSetsValid = true;
    _modelSpaceMeshTriangleSets.clear();
    _modelSpaceMeshTriangleSets.reserve(meshInstanceCount);

    uint32_t lastMeshForTriangleBuilding = hfm::UNDEFINED_KEY;
    glm::mat4 lastTransformForTriangleBuilding { 0 };
    std::vector<glm::vec3> transformedPoints;
    for (const auto& shape : hfmModel.shapes) {
        const uint32_t meshIndex = shape.mesh;
        const hfm::Mesh& mesh = hfmModel.meshes.at(meshIndex);
        const auto& triangleListMesh = mesh.triangleListMesh;
        const glm::vec2 part = triangleListMesh.parts[shape.meshPart];
        glm::mat4 worldFromMeshTransform;
        if (shape.joint != hfm::UNDEFINED_KEY) {
            // globalTransform includes hfmModel.offset, 
            // which includes the scaling, rotation, and translation specified by the FST,
            // and the scaling from the unit conversion in FBX.
            // This can't change at runtime, so we can safely store these in our TriangleSet.
            worldFromMeshTransform = hfmModel.joints[shape.joint].globalTransform;
        }

        if (meshIndex != lastMeshForTriangleBuilding || worldFromMeshTransform != lastTransformForTriangleBuilding) {
            lastMeshForTriangleBuilding = meshIndex;
            lastTransformForTriangleBuilding = worldFromMeshTransform;
            _modelSpaceMeshTriangleSets.emplace_back();
            _modelSpaceMeshTriangleSets.back().reserve(mesh.parts.size());

            const bool skinned = shape.skinDeformer < hfmModel.skinDeformers.size() && mesh.clusterWeightsPerVertex > 0 &&
                                 !mesh.clusterIndices.empty();
            if (skinned) {
                transformedPoints = skinnedBindPosePoints(hfmModel, mesh, hfmModel.skinDeformers[shape.skinDeformer],
                                                          worldFromMeshTransform, triangleListMesh.vertices);
            } else {
                transformedPoints = triangleListMesh.vertices;
                if (worldFromMeshTransform != glm::mat4()) {
                    for (auto& point : transformedPoints) {
                        point = glm::vec3(worldFromMeshTransform * glm::vec4(point, 1.0f));
                    }
                }
            }
        }
        auto& meshTriangleSets = _modelSpaceMeshTriangleSets.back();
        meshTriangleSets.emplace_back();
        auto& partTriangleSet = meshTriangleSets.back();

        const static size_t INDICES_PER_TRIANGLE = 3;
        const size_t triangleCount = (size_t)(part.y) / INDICES_PER_TRIANGLE;
        partTriangleSet.reserve(triangleCount);
        const size_t indexStart = (uint32_t)part.x;
        const size_t indexEnd = indexStart + (triangleCount * INDICES_PER_TRIANGLE);
        for (size_t i = indexStart; i < indexEnd; i += INDICES_PER_TRIANGLE) {
            const int i0 = triangleListMesh.indices[i];
            const int i1 = triangleListMesh.indices[i + 1];
            const int i2 = triangleListMesh.indices[i + 2];

            const glm::vec3 v0 = transformedPoints[i0];
            const glm::vec3 v1 = transformedPoints[i1];
            const glm::vec3 v2 = transformedPoints[i2];

            const Triangle tri = { v0, v1, v2 };
            partTriangleSet.insert(tri);
        }
    }
}

void Model::updateRenderItemsKey(const render::ScenePointer& scene) {
    if (!scene) {
        _needsFixupInScene = true;
        return;
    }
    auto renderItemsKey = _renderItemKeyGlobalFlags;
    render::Transaction transaction;
    for(auto itemID: _modelMeshRenderItemIDs) {
        transaction.updateItem<ModelMeshPartPayload>(itemID, [renderItemsKey](ModelMeshPartPayload& data) {
            data.updateKey(renderItemsKey);
        });
    }
    scene->enqueueTransaction(transaction);
}

void Model::setVisibleInScene(bool visible, const render::ScenePointer& scene) {
    if (Model::isVisible() != visible) {
        auto keyBuilder = render::ItemKey::Builder(_renderItemKeyGlobalFlags);
        _renderItemKeyGlobalFlags = (visible ? keyBuilder.withVisible() : keyBuilder.withInvisible());
        updateRenderItemsKey(scene);
    }
}

bool Model::isVisible() const {
    return _renderItemKeyGlobalFlags.isVisible();
}

void Model::setShapesHidden(const std::set<unsigned int>& shapeIDs, const render::ScenePointer& scene) {
    if (shapeIDs == _hiddenShapes) {
        return;
    }
    _hiddenShapes = shapeIDs;
    if (!scene) {
        return;   // the render items take it when they're made (createRenderItemSet)
    }
    auto renderItemsKey = _renderItemKeyGlobalFlags;
    render::Transaction transaction;
    for (unsigned int shapeID = 0; shapeID < _modelMeshRenderItemIDs.size(); shapeID++) {
        const bool hidden = isShapeHidden(shapeID);
        transaction.updateItem<ModelMeshPartPayload>(_modelMeshRenderItemIDs[shapeID], [hidden, renderItemsKey](ModelMeshPartPayload& data) {
            data.setHidden(hidden);
            data.updateKey(renderItemsKey);
        });
    }
    scene->enqueueTransaction(transaction);
}

void Model::setCanCastShadow(bool castShadow, const render::ScenePointer& scene) {
    if (Model::canCastShadow() != castShadow) {
        auto keyBuilder = render::ItemKey::Builder(_renderItemKeyGlobalFlags);
        _renderItemKeyGlobalFlags = (castShadow ? keyBuilder.withShadowCaster() : keyBuilder.withoutShadowCaster());
        updateRenderItemsKey(scene);
    }
}

bool Model::canCastShadow() const {
    return _renderItemKeyGlobalFlags.isShadowCaster();
}

void Model::setHifiRenderLayer(render::hifi::Layer renderLayer, const render::ScenePointer& scene) {
    if (_renderItemKeyGlobalFlags.getLayer() != renderLayer) {
        auto keyBuilder = render::ItemKey::Builder(_renderItemKeyGlobalFlags);
        _renderItemKeyGlobalFlags = keyBuilder.withLayer(renderLayer);
        updateRenderItemsKey(scene);
    }
}

void Model::setTagMask(uint8_t mask, const render::ScenePointer& scene) {
    if (Model::getTagMask() != mask) {
        auto keyBuilder = render::ItemKey::Builder(_renderItemKeyGlobalFlags);
        _renderItemKeyGlobalFlags = keyBuilder.withTagBits(mask);
        updateRenderItemsKey(scene);
    }
}
render::hifi::Tag Model::getTagMask() const {
    return (render::hifi::Tag) _renderItemKeyGlobalFlags.getTagBits();
}

void Model::setGroupCulled(bool groupCulled, const render::ScenePointer& scene) {
    if (Model::isGroupCulled() != groupCulled) {
        auto keyBuilder = render::ItemKey::Builder(_renderItemKeyGlobalFlags);
        _renderItemKeyGlobalFlags = (groupCulled ? keyBuilder.withSubMetaCulled() : keyBuilder.withoutSubMetaCulled());
        updateRenderItemsKey(scene);
    }
}

bool Model::isGroupCulled() const {
    return _renderItemKeyGlobalFlags.isSubMetaCulled();
}

void Model::setCauterized(bool cauterized, const render::ScenePointer& scene) {
    if (Model::isCauterized() != cauterized) {
        _cauterized = cauterized;
        if (!scene) {
            _needsFixupInScene = true;
            return;
        }
        render::Transaction transaction;
        for (auto itemID : _modelMeshRenderItemIDs) {
            transaction.updateItem<ModelMeshPartPayload>(itemID, [cauterized](ModelMeshPartPayload& data) {
                data.setCauterized(cauterized);
            });
        }
        scene->enqueueTransaction(transaction);
    }
}

void Model::setImpostorSwitch(const std::shared_ptr<ImpostorSwitch>& impostorSwitch, const render::ScenePointer& scene) {
    if (_impostorSwitch != impostorSwitch) {
        _impostorSwitch = impostorSwitch;
        if (!scene) {
            _needsFixupInScene = true;
            return;
        }
        render::Transaction transaction;
        for (auto itemID : _modelMeshRenderItemIDs) {
            transaction.updateItem<ModelMeshPartPayload>(itemID, [impostorSwitch](ModelMeshPartPayload& data) {
                data.setImpostorSwitch(impostorSwitch);
            });
        }
        scene->enqueueTransaction(transaction);
    }
}

std::vector<Model::PartLods> Model::getPartLods() const {
    std::vector<PartLods> parts;
    for (const auto& payload : _modelMeshRenderItems) {
        if (!payload) {
            continue;
        }
        PartLods part;
        part.full = payload->getFullTriangles();
        part.levels = payload->getLodTriangles();
        part.shown = payload->getShownLodLevel();
        parts.push_back(part);
    }
    return parts;
}

void Model::setPrimitiveMode(PrimitiveMode primitiveMode) {
    if (_primitiveMode != primitiveMode) {
        _primitiveMode = primitiveMode;
        updateRenderItemsKey(nullptr);
    }
}

void Model::setCullWithParent(bool cullWithParent) {
    if (_cullWithParent != cullWithParent) {
        _cullWithParent = cullWithParent;

        render::Transaction transaction;
        auto renderItemsKey = _renderItemKeyGlobalFlags;
        for(auto item : _modelMeshRenderItemIDs) {
            transaction.updateItem<ModelMeshPartPayload>(item, [cullWithParent, renderItemsKey](ModelMeshPartPayload& data) {
                data.setCullWithParent(cullWithParent);
                data.updateKey(renderItemsKey);
            });
        }
        AbstractViewStateInterface::instance()->getMain3DScene()->enqueueTransaction(transaction);
    }
}

const render::ItemKey Model::getRenderItemKeyGlobalFlags() const {
    return _renderItemKeyGlobalFlags;
}

bool Model::addToScene(const render::ScenePointer& scene,
                       render::Transaction& transaction,
                       render::Item::Status::Getters& statusGetters,
                       BlendShapeOperator modelBlendshapeOperator) {

    if (!_addedToScene && isLoaded()) {
        updateGeometry();
        updateClusterMatrices();
        if (_modelMeshRenderItems.empty()) {
            createRenderItemSet();
        }
    }

    _modelBlendshapeOperator = modelBlendshapeOperator;

    bool somethingAdded = false;

    if (_modelMeshRenderItemIDs.empty()) {
        bool hasTransparent = false;
        size_t verticesCount = 0;
        foreach(auto renderItem, _modelMeshRenderItems) {
            auto item = scene->allocateID();
            auto renderPayload = std::make_shared<ModelMeshPartPayload::Payload>(renderItem);
            if (_modelMeshRenderItemIDs.empty() && statusGetters.size()) {
                renderPayload->addStatusGetters(statusGetters);
            }
            transaction.resetItem(item, renderPayload);

            hasTransparent = hasTransparent || renderItem.get()->getShapeKey().isTranslucent();
            verticesCount += renderItem.get()->getVerticesCount();
            _modelMeshRenderItemIDs.emplace_back(item);
        }
        somethingAdded = !_modelMeshRenderItemIDs.empty();

        _renderInfoVertexCount = verticesCount;
        _renderInfoDrawCalls = (uint32_t) _modelMeshRenderItemIDs.size();
        _renderInfoHasTransparent = hasTransparent;
    }

    if (somethingAdded) {
        applyMaterialMapping();
        _addedToScene = true;
        updateRenderItems();
        _needsFixupInScene = false;
    }

    return somethingAdded;
}

void Model::removeFromScene(const render::ScenePointer& scene, render::Transaction& transaction) {
    for (auto itemID: _modelMeshRenderItemIDs) {
        transaction.removeItem(itemID);
    }
    _modelMeshRenderItemIDs.clear();
    _modelMeshRenderItems.clear();
    {
        QMutexLocker locker(&_mutex);   // getScriptableModel reads the names on a script's thread
        _modelMeshMaterialNames.clear();
    }
    _priorityMap.clear();
    _materialTextWaits.clear();     // out of the scene: no materialMap line waits for its shader text any more

    _addedToScene = false;

    _renderInfoVertexCount = 0;
    _renderInfoDrawCalls = 0;
    _renderInfoTextureSize = 0;
    _renderInfoTextureCount = 0;
    _hasCalculatedTextureInfo = false;
    _renderInfoHasTransparent = false;
}

void Model::renderDebugMeshBoxes(gpu::Batch& batch, bool forward) {
    int colorNdx = 0;
    _mutex.lock();

    glm::mat4 meshToModelMatrix = glm::scale(_scale) * glm::translate(_offset);
    glm::mat4 meshToWorldMatrix = createMatFromQuatAndPos(_rotation, _translation) * meshToModelMatrix;
    Transform meshToWorld(meshToWorldMatrix);
    batch.setModelTransform(meshToWorld);

    DependencyManager::get<GeometryCache>()->bindSimpleProgram(batch, false, false, true, true, forward, graphics::MaterialKey::CULL_NONE);

    for (auto& meshTriangleSets : _modelSpaceMeshTriangleSets) {
        for (auto &partTriangleSet : meshTriangleSets) {
            auto box = partTriangleSet.getBounds();

            if (_debugMeshBoxesID == GeometryCache::UNKNOWN_ID) {
                _debugMeshBoxesID = DependencyManager::get<GeometryCache>()->allocateID();
            }
            QVector<glm::vec3> points;

            glm::vec3 brn = box.getCorner();
            glm::vec3 bln = brn + glm::vec3(box.getDimensions().x, 0, 0);
            glm::vec3 brf = brn + glm::vec3(0, 0, box.getDimensions().z);
            glm::vec3 blf = brn + glm::vec3(box.getDimensions().x, 0, box.getDimensions().z);

            glm::vec3 trn = brn + glm::vec3(0, box.getDimensions().y, 0);
            glm::vec3 tln = bln + glm::vec3(0, box.getDimensions().y, 0);
            glm::vec3 trf = brf + glm::vec3(0, box.getDimensions().y, 0);
            glm::vec3 tlf = blf + glm::vec3(0, box.getDimensions().y, 0);

            points << brn << bln;
            points << brf << blf;
            points << brn << brf;
            points << bln << blf;

            points << trn << tln;
            points << trf << tlf;
            points << trn << trf;
            points << tln << tlf;

            points << brn << trn;
            points << brf << trf;
            points << bln << tln;
            points << blf << tlf;

            glm::vec4 color[] = {
                { 0.0f, 1.0f, 0.0f, 1.0f }, // green
                { 1.0f, 0.0f, 0.0f, 1.0f }, // red
                { 0.0f, 0.0f, 1.0f, 1.0f }, // blue
                { 1.0f, 0.0f, 1.0f, 1.0f }, // purple
                { 1.0f, 1.0f, 0.0f, 1.0f }, // yellow
                { 0.0f, 1.0f, 1.0f, 1.0f }, // cyan
                { 1.0f, 1.0f, 1.0f, 1.0f }, // white
                { 0.0f, 0.5f, 0.0f, 1.0f },
                { 0.0f, 0.0f, 0.5f, 1.0f },
                { 0.5f, 0.0f, 0.5f, 1.0f },
                { 0.5f, 0.5f, 0.0f, 1.0f },
                { 0.0f, 0.5f, 0.5f, 1.0f } };

            DependencyManager::get<GeometryCache>()->updateVertices(_debugMeshBoxesID, points, color[colorNdx]);
            DependencyManager::get<GeometryCache>()->renderVertices(batch, gpu::LINES, _debugMeshBoxesID);
            colorNdx++;
        }
    }
    _mutex.unlock();
}

Extents Model::getBindExtents() const {
    if (!isActive()) {
        return Extents();
    }
    const Extents& bindExtents = getHFMModel().bindExtents;
    Extents scaledExtents = { bindExtents.minimum * _scale, bindExtents.maximum * _scale };
    return scaledExtents;
}

glm::vec3 Model::getNaturalDimensions() const {
    Extents modelMeshExtents = getUnscaledMeshExtents();
    return modelMeshExtents.maximum - modelMeshExtents.minimum;
}

Extents Model::getMeshExtents() const {
    if (!isActive()) {
        return Extents();
    }
    const Extents& extents = getHFMModel().meshExtents;

    // even though our caller asked for "unscaled" we need to include any fst scaling, translation, and rotation, which
    // is captured in the offset matrix
    glm::vec3 minimum = glm::vec3(getHFMModel().offset * glm::vec4(extents.minimum, 1.0f));
    glm::vec3 maximum = glm::vec3(getHFMModel().offset * glm::vec4(extents.maximum, 1.0f));
    Extents scaledExtents = { minimum * _scale, maximum * _scale };
    return scaledExtents;
}

Extents Model::getUnscaledMeshExtents() const {
    if (!isActive()) {
        return Extents();
    }

    const Extents& extents = getHFMModel().meshExtents;

    // even though our caller asked for "unscaled" we need to include any fst scaling, translation, and rotation, which
    // is captured in the offset matrix
    glm::vec3 minimum = glm::vec3(getHFMModel().offset * glm::vec4(extents.minimum, 1.0f));
    glm::vec3 maximum = glm::vec3(getHFMModel().offset * glm::vec4(extents.maximum, 1.0f));
    Extents scaledExtents = { minimum, maximum };

    return scaledExtents;
}

void Model::clearJointState(int index) {
    _rig.clearJointState(index);
}

void Model::setJointState(int index, bool valid, const glm::quat& rotation, const glm::vec3& translation, float priority) {
    _rig.setJointState(index, valid, rotation, translation, priority);
}

void Model::setJointRotation(int index, bool valid, const glm::quat& rotation, float priority) {
    _rig.setJointRotation(index, valid, rotation, priority);
}

void Model::setJointTranslation(int index, bool valid, const glm::vec3& translation, float priority) {
    _rig.setJointTranslation(index, valid, translation, priority);
}

int Model::getParentJointIndex(int jointIndex) const {
    return (isActive() && jointIndex != -1) ? getHFMModel().joints.at(jointIndex).parentIndex : -1;
}

void Model::setTextures(const QVariantMap& textures) {
    if (isLoaded()) {
        _needsFixupInScene = true;
        _renderGeometry->setTextures(textures);
        _pendingTextures.clear();
    } else {
        _pendingTextures = textures;
    }
}

void Model::setURL(const QUrl& url) {
    // don't recreate the geometry if it's the same URL
    if (_url == url && _renderWatcher.getURL() == url) {
        return;
    }

    _url = url;

    {
        render::Transaction transaction;
        const render::ScenePointer& scene = AbstractViewStateInterface::instance()->getMain3DScene();
        if (scene) {
            removeFromScene(scene, transaction);
            scene->enqueueTransaction(transaction);
        } else {
            qCWarning(renderutils) << "Model::setURL(), Unexpected null scene, possibly during application shutdown";
        }
    }

    _needsReload = true;
    // One might be tempted to _pendingTextures.clear(), thinking that a new URL means an old texture doesn't apply.
    // But sometimes, particularly when first setting the values, the texture might be set first. So let's not clear here.
    _visualGeometryRequestFailed = false;
    _needsFixupInScene = true;
    invalidCalculatedMeshBoxes();
    deleteGeometry();

    auto resource = DependencyManager::get<ModelCache>()->getModelResource(url);
    if (resource) {
        resource->setLoadPriority(this, _loadingPriority);
        _renderWatcher.setResource(resource);
    }
    _rig.initFlow(false);
    onInvalidate();
}

void Model::loadURLFinished(bool success) {
    if (!success) {
        _visualGeometryRequestFailed = true;
    } else {
        if (!_pendingTextures.empty()) {
            setTextures(_pendingTextures);
        }
        // its textures load as soon as it would have (on arrival, the nearest first), not after every model in the queue
        if (_renderGeometry) {
            _renderGeometry->setTextureLoadPriority(this, _loadingPriority);
        }
        if (isLoaded()) {
            const HFMModel& hfmModel = getHFMModel();
            QVariantMap objects;
            for (const auto& joint : hfmModel.joints) {
                if (!joint.extras.isEmpty()) {
                    objects[joint.name] = joint.extras;
                }
            }
            QVariantMap materials;
            for (const auto& material : hfmModel.materials) {
                if (!material.extras.isEmpty()) {
                    materials[material.name] = material.extras;
                }
            }
            std::lock_guard<std::mutex> lock(_cachedMeshExtentsMutex);
            _cachedUnscaledMeshExtents = hfmModel.getUnscaledMeshExtents();
            _cachedExtras.clear();
            _cachedExtras["objects"] = objects;
            _cachedExtras["materials"] = materials;
            _hasCachedUnscaledMeshExtents = true;
        }
    }
    emit setURLFinished(success);
}

bool Model::getCachedUnscaledMeshExtents(Extents& extents) const {
    std::lock_guard<std::mutex> lock(_cachedMeshExtentsMutex);
    if (_hasCachedUnscaledMeshExtents) {
        extents = _cachedUnscaledMeshExtents;
    }
    return _hasCachedUnscaledMeshExtents;
}

bool Model::getCachedExtras(QVariantMap& extras) const {
    std::lock_guard<std::mutex> lock(_cachedMeshExtentsMutex);
    if (_hasCachedUnscaledMeshExtents) {
        extras = _cachedExtras;
    }
    return _hasCachedUnscaledMeshExtents;
}

bool Model::getJointPositionInWorldFrame(int jointIndex, glm::vec3& position) const {
    return _rig.getJointPositionInWorldFrame(jointIndex, position, _translation, _rotation);
}

bool Model::getJointPosition(int jointIndex, glm::vec3& position) const {
    return _rig.getJointPosition(jointIndex, position);
}

bool Model::getJointRotationInWorldFrame(int jointIndex, glm::quat& rotation) const {
    return _rig.getJointRotationInWorldFrame(jointIndex, rotation, _rotation);
}

bool Model::getJointRotation(int jointIndex, glm::quat& rotation) const {
    return _rig.getJointRotation(jointIndex, rotation);
}

bool Model::getJointTranslation(int jointIndex, glm::vec3& translation) const {
    return _rig.getJointTranslation(jointIndex, translation);
}

bool Model::getAbsoluteJointRotationInRigFrame(int jointIndex, glm::quat& rotationOut) const {
    return _rig.getAbsoluteJointRotationInRigFrame(jointIndex, rotationOut);
}

bool Model::getAbsoluteJointTranslationInRigFrame(int jointIndex, glm::vec3& translationOut) const {
    return _rig.getAbsoluteJointTranslationInRigFrame(jointIndex, translationOut);
}

bool Model::getRelativeDefaultJointRotation(int jointIndex, glm::quat& rotationOut) const {
    return _rig.getRelativeDefaultJointRotation(jointIndex, rotationOut);
}

bool Model::getRelativeDefaultJointTranslation(int jointIndex, glm::vec3& translationOut) const {
    return _rig.getRelativeDefaultJointTranslation(jointIndex, translationOut);
}

QStringList Model::getJointNames() const {
    if (QThread::currentThread() != thread()) {
        QStringList result;
        BLOCKING_INVOKE_METHOD(const_cast<Model*>(this), "getJointNames",
            Q_RETURN_ARG(QStringList, result));
        return result;
    }
    return isActive() ? getHFMModel().getJointNames() : QStringList();
}

void Model::setScaleToFit(bool scaleToFit, const glm::vec3& dimensions, bool forceRescale) {
    if (forceRescale || _scaleToFit != scaleToFit || _scaleToFitDimensions != dimensions) {
        _scaleToFit = scaleToFit;
        _scaleToFitDimensions = dimensions;
        _scaledToFit = false; // force rescaling
    }
}

void Model::setScaleToFit(bool scaleToFit, float largestDimension, bool forceRescale) {
    // NOTE: if the model is not active, then it means we don't actually know the true/natural dimensions of the
    // mesh, and so we can't do the needed calculations for scaling to fit to a single largest dimension. In this
    // case we will record that we do want to do this, but we will stick our desired single dimension into the
    // first element of the vec3 for the non-fixed aspect ration dimensions
    if (!isActive()) {
        _scaleToFit = scaleToFit;
        if (scaleToFit) {
            _scaleToFitDimensions = glm::vec3(largestDimension, FAKE_DIMENSION_PLACEHOLDER, FAKE_DIMENSION_PLACEHOLDER);
        }
        return;
    }

    if (forceRescale || _scaleToFit != scaleToFit || glm::length(_scaleToFitDimensions) != largestDimension) {
        _scaleToFit = scaleToFit;

        // we only need to do this work if we're "turning on" scale to fit.
        if (scaleToFit) {
            Extents modelMeshExtents = getUnscaledMeshExtents();
            float maxDimension = glm::distance(modelMeshExtents.maximum, modelMeshExtents.minimum);
            float maxScale = largestDimension / maxDimension;
            glm::vec3 modelMeshDimensions = modelMeshExtents.maximum - modelMeshExtents.minimum;
            glm::vec3 dimensions = modelMeshDimensions * maxScale;

            _scaleToFitDimensions = dimensions;
            _scaledToFit = false; // force rescaling
        }
    }
}

glm::vec3 Model::getScaleToFitDimensions() const {
    if (_scaleToFitDimensions.y == FAKE_DIMENSION_PLACEHOLDER &&
        _scaleToFitDimensions.z == FAKE_DIMENSION_PLACEHOLDER) {
        return glm::vec3(_scaleToFitDimensions.x);
    }
    return _scaleToFitDimensions;
}

void Model::scaleToFit() {
    // If our _scaleToFitDimensions.y/z are FAKE_DIMENSION_PLACEHOLDER then it means our
    // user asked to scale us in a fixed aspect ratio to a single largest dimension, but
    // we didn't yet have an active mesh. We can only enter this scaleToFit() in this state
    // if we now do have an active mesh, so we take this opportunity to actually determine
    // the correct scale.
    if (_scaleToFit && _scaleToFitDimensions.y == FAKE_DIMENSION_PLACEHOLDER
            && _scaleToFitDimensions.z == FAKE_DIMENSION_PLACEHOLDER) {
        setScaleToFit(_scaleToFit, _scaleToFitDimensions.x);
    }
    Extents modelMeshExtents = getUnscaledMeshExtents();

    // size is our "target size in world space"
    // we need to set our model scale so that the extents of the mesh, fit in a box that size...
    glm::vec3 meshDimensions = modelMeshExtents.maximum - modelMeshExtents.minimum;
    const glm::vec3 MIN_MESH_DIMENSIONS { 1.0e-6f };  // one micrometer
    meshDimensions = glm::max(meshDimensions, MIN_MESH_DIMENSIONS);
    glm::vec3 rescaleDimensions = _scaleToFitDimensions / meshDimensions;
    setScaleInternal(rescaleDimensions);
    _scaledToFit = true;
}

void Model::setSnapModelToRegistrationPoint(bool snapModelToRegistrationPoint, const glm::vec3& registrationPoint) {
    // glm::vec3 clampedRegistrationPoint = glm::clamp(registrationPoint, 0.0f, 1.0f);
    // if (_snapModelToRegistrationPoint != snapModelToRegistrationPoint || _registrationPoint != clampedRegistrationPoint) {
    //     _snapModelToRegistrationPoint = snapModelToRegistrationPoint;
    //     _registrationPoint = clampedRegistrationPoint;
    //     _snappedToRegistrationPoint = false; // force re-centering
    // }

    // why clamp? a mesh's origin can be outside of it's bounding box
    // TODO: see if this has caused any issues since May 23, 2020. if not, remove comments!
    if (
        _snapModelToRegistrationPoint != snapModelToRegistrationPoint ||
        _registrationPoint != registrationPoint
    ) {
        _snapModelToRegistrationPoint = snapModelToRegistrationPoint;
        _registrationPoint = registrationPoint;
        _snappedToRegistrationPoint = false; // force re-centering
    }
}

void Model::snapToRegistrationPoint() {
    Extents modelMeshExtents = getUnscaledMeshExtents();
    glm::vec3 dimensions = (modelMeshExtents.maximum - modelMeshExtents.minimum);
    glm::vec3 offset = -modelMeshExtents.minimum - (dimensions * _registrationPoint);
    _offset = offset;
    _snappedToRegistrationPoint = true;
}

void Model::setUseDualQuaternionSkinning(bool value) {
    _useDualQuaternionSkinning = value;
}

void Model::simulate(float deltaTime, bool fullUpdate) {
    DETAILED_PROFILE_RANGE(simulation_detail, __FUNCTION__);
    fullUpdate = updateGeometry() || fullUpdate || (_scaleToFit && !_scaledToFit)
                    || (_snapModelToRegistrationPoint && !_snappedToRegistrationPoint);

    if (isActive() && fullUpdate) {
        onInvalidate();

        // check for scale to fit
        if (_scaleToFit && !_scaledToFit) {
            scaleToFit();
        }
        if (_snapModelToRegistrationPoint && !_snappedToRegistrationPoint) {
            snapToRegistrationPoint();
        }
        // update the world space transforms for all joints
        glm::mat4 parentTransform = glm::scale(_scale) * glm::translate(_offset);
        updateRig(deltaTime, parentTransform);
    }
}

//virtual
void Model::updateRig(float deltaTime, glm::mat4 parentTransform) {
    _needsUpdateClusterMatrices = true;
    glm::mat4 rigToWorldTransform = createMatFromQuatAndPos(getRotation(), getTranslation());
    _rig.updateAnimations(deltaTime, parentTransform, rigToWorldTransform);
}

// virtual
void Model::updateClusterMatrices() {
    DETAILED_PERFORMANCE_TIMER("Model::updateClusterMatrices");

    if (!_needsUpdateClusterMatrices || !isLoaded()) {
        return;
    }

    updateShapeStatesFromRig();

    _needsUpdateClusterMatrices = false;

    for (int skinDeformerIndex = 0; skinDeformerIndex < (int)_meshStates.size(); skinDeformerIndex++) {
        MeshState& state = _meshStates[skinDeformerIndex];
        auto numClusters = state.getNumClusters();
        for (uint32_t clusterIndex = 0; clusterIndex < numClusters; clusterIndex++) {
            const auto& cbmov = _rig.getAnimSkeleton()->getClusterBindMatricesOriginalValues(skinDeformerIndex, clusterIndex);

            if (_useDualQuaternionSkinning) {
                auto jointPose = _rig.getJointPose(cbmov.jointIndex);
                Transform jointTransform(jointPose.rot(), jointPose.scale(), jointPose.trans());
                Transform clusterTransform;
                Transform::mult(clusterTransform, jointTransform, cbmov.inverseBindTransform);
                state.clusterDualQuaternions[clusterIndex] = Model::TransformDualQuaternion(clusterTransform);
            } else {
                auto jointMatrix = _rig.getJointTransform(cbmov.jointIndex);
                glm_mat4u_mul(jointMatrix, cbmov.inverseBindMatrix, state.clusterMatrices[clusterIndex]);
            }
        }
    }
    
    updateBlendshapes();
}

void Model::updateBlendshapes() {
    // post the blender if we're not currently waiting for one to finish
    auto modelBlender = DependencyManager::get<ModelBlender>();
    // the cheap test first: the coefficients change on a blink, a word or an expression; hasBlendedMeshes walks the meshes
    if (modelBlender->shouldComputeBlendshapes() && _blendshapeCoefficients != _blendedBlendshapeCoefficients && getHFMModel().hasBlendedMeshes()) {
        _blendedBlendshapeCoefficients = _blendshapeCoefficients;
        modelBlender->noteRequiresBlend(getThisPointer());
    }
}

void Model::deleteGeometry() {
    _deleteGeometryCounter++;
    _hiddenShapes.clear();   // its shapes' numbers belong to the geometry
    _shapeStates.clear();
    _meshStates.clear();
    _rig.destroyAnimGraph();
    _blendedBlendshapeCoefficients.clear();
    {
        std::lock_guard<std::mutex> lock(_cachedMeshExtentsMutex);
        _hasCachedUnscaledMeshExtents = false;
        _cachedExtras.clear();
    }
    _renderGeometry.reset();
}

void Model::overrideModelTransformAndOffset(const Transform& transform, const glm::vec3& offset) {
    _overrideTranslation = transform.getTranslation();
    _overrideRotation = transform.getRotation();
    _overrideModelTransform = true;
    setScale(transform.getScale());
    setOffset(offset);
}

AABox Model::getRenderableMeshBound() const {
    if (!isLoaded()) {
        return AABox();
    } else {
        // Build a bound using the last known bound from all the renderItems.
        AABox totalBound;
        for (auto& renderItem : _modelMeshRenderItems) {
            totalBound += renderItem->getBound();
        }
        return totalBound;
    }
}

const render::ItemIDs& Model::fetchRenderItemIDs() const {
    return _modelMeshRenderItemIDs;
}

void Model::createRenderItemSet() {
    assert(isLoaded());

    // We should not have any existing renderItems if we enter this section of code
    Q_ASSERT(_modelMeshRenderItems.isEmpty());

    _modelMeshRenderItems.clear();
    // the names are built aside and put in place under the lock: getScriptableModel reads them on a script's thread
    std::vector<std::string> materialNames;

    Transform transform;
    transform.setTranslation(_translation);
    transform.setRotation(_rotation);

    Transform offset;
    offset.setScale(_scale);
    offset.postTranslate(_offset);

    // Run through all of the meshes, and place them into their segregated, but unsorted buckets
    const auto& shapes = _renderGeometry->getHFMModel().shapes;
    for (uint32_t shapeID = 0; shapeID < shapes.size(); shapeID++) {
        const auto& shape = shapes[shapeID];

        _modelMeshRenderItems << std::make_shared<ModelMeshPartPayload>(shared_from_this(), shape.mesh, shape.meshPart, shapeID, transform, offset, _created);
        _modelMeshRenderItems.back()->setHidden(isShapeHidden(shapeID));

        auto material = getNetworkModel()->getShapeMaterial(shapeID);
        materialNames.push_back(material ? material->getName() : "");
    }
    QMutexLocker locker(&_mutex);
    _modelMeshMaterialNames.swap(materialNames);
}

bool Model::isRenderable() const {
    return (!_shapeStates.empty()) || (isLoaded() && _renderGeometry->getMeshes().empty());
}

std::set<unsigned int> Model::getMeshIDsFromMaterialID(QString parentMaterialName) {
    std::set<unsigned int> toReturn;

    const QString all("all");
    if (parentMaterialName == all) {
        for (unsigned int i = 0; i < (unsigned int)_modelMeshRenderItemIDs.size(); i++) {
            toReturn.insert(i);
        }
    } else if (!parentMaterialName.isEmpty()) {
        auto parseFunc = [this, &toReturn] (QString& target) {
            if (target.isEmpty()) {
                return;
            }
            // if target starts with "mat::", try to find all meshes with materials that match target as a string
            // otherwise, return target as a uint
            const QString MATERIAL_NAME_PREFIX("mat::");
            if (target.startsWith(MATERIAL_NAME_PREFIX)) {
                std::string targetStdString = target.replace(0, MATERIAL_NAME_PREFIX.size(), "").toStdString();
                for (unsigned int i = 0; i < (unsigned int)_modelMeshMaterialNames.size(); i++) {
                    if (_modelMeshMaterialNames[i] == targetStdString) {
                        toReturn.insert(i);
                    }
                }
                return;
            }
            toReturn.insert(target.toUInt());
        };

        if (parentMaterialName.length() > 2 && parentMaterialName.startsWith("[") && parentMaterialName.endsWith("]")) {
            #if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
            QStringList list = parentMaterialName.split(",", Qt::SkipEmptyParts);
            #else
            QStringList list = parentMaterialName.split(",", Qt::SkipEmptyParts);
            #endif
            for (int i = 0; i < list.length(); i++) {
                auto& target = list[i];
                if (i == 0) {
                    target = target.replace(0, 1, "");
                }
                if (i == list.length() - 1) {
                    target = target.replace(target.length() - 1, 1, "");
                }
                parseFunc(target);
            }
        } else {
            parseFunc(parentMaterialName);
        }
    }

    return toReturn;
}

void Model::applyMaterialMapping() {
    auto renderItemsKey = _renderItemKeyGlobalFlags;
    PrimitiveMode primitiveMode = getPrimitiveMode();
    bool useDualQuaternionSkinning = _useDualQuaternionSkinning;
    auto modelMeshRenderItemIDs = _modelMeshRenderItemIDs;
    auto shapeStates = _shapeStates;
    std::unordered_map<int, bool> shouldInvalidatePayloadShapeKeyMap;

    for (auto& shape : _shapeStates) {
        shouldInvalidatePayloadShapeKeyMap[shape._meshIndex] = shouldInvalidatePayloadShapeKey(shape._meshIndex);
    }

    // The waits of the lines mapped before go: a model put into the scene again maps its lines anew, and a shader
    // text whose fetch never ends would otherwise gather one more connection at every such turn.
    _materialTextWaits.clear();

    auto& materialMapping = getMaterialMapping();
    for (auto& mapping : materialMapping) {
        auto networkMaterialResource = mapping.second;
        if (!networkMaterialResource) {
            continue;
        }

        std::set<unsigned int> shapeIDs = getMeshIDsFromMaterialID(QString(mapping.first.c_str()));
        if (shapeIDs.size() == 0) {
            continue;
        }

        // This needs to be precomputed before the lambda, since the lambdas could be called out of order
        std::unordered_map<unsigned int, quint16> priorityMapPerResource;
        for (auto shapeID : shapeIDs) {
            priorityMapPerResource[shapeID] = ++_priorityMap[shapeID];
        }

        std::weak_ptr<Model> weakSelf = shared_from_this();
        const std::string mappedName = mapping.first;
        // Held by pointer so it can ask to be run again (a shader material whose text is still on its way, below):
        // every caller holds the pointer while it runs, the function itself only a weak one.
        auto materialLoadedPointer = std::make_shared<std::function<void()>>();
        std::weak_ptr<std::function<void()>> weakMaterialLoaded = materialLoadedPointer;
        // when this mapping first found its shader material's text still on its way (0: it never did)
        auto textAwaitedSince = std::make_shared<std::atomic<quint64>>(0);
        // ONE live connection to the end of this LINE's shader text fetch (OneFetchWait). The owner is the line, not
        // the model: a model's lines wait for different texts at once (the Lightling's body and face), and one wait
        // for the whole model would drop the body's for the face's. The model keeps the waits (they go with it, with
        // its leaving the scene, and with the next mapping); this function holds its own only weakly.
        auto textWait = std::make_shared<procedural::OneFetchWait>();
        _materialTextWaits.push_back(textWait);
        std::weak_ptr<procedural::OneFetchWait> weakTextWait = textWait;
        *materialLoadedPointer = [networkMaterialResource, shapeIDs, priorityMapPerResource, renderItemsKey, primitiveMode, useDualQuaternionSkinning,
                modelMeshRenderItemIDs, shapeStates, shouldInvalidatePayloadShapeKeyMap, weakSelf, mappedName, weakMaterialLoaded,
                textAwaitedSince, weakTextWait]() {
            std::shared_ptr<Model> self = weakSelf.lock();
            if (!self || networkMaterialResource->isFailed() || networkMaterialResource->parsedMaterials.names.size() == 0) {
                return;
            }
            // read once per material load, never per frame or draw (BackendChoice.h)
            const bool buildsTextShaders = gpu::backendChoice().buildsTextShaders;
            render::Transaction transaction;
            std::shared_ptr<NetworkMaterial> networkMaterial;
            {
                QString url = networkMaterialResource->getURL().toString();
                bool foundMaterialName = false;
                if (url.contains("#")) {
                    auto split = url.split("#");
                    std::string materialName = split.last().toStdString();
                    auto networkMaterialIter = networkMaterialResource->parsedMaterials.networkMaterials.find(materialName);
                    if (networkMaterialIter != networkMaterialResource->parsedMaterials.networkMaterials.end()) {
                        networkMaterial = networkMaterialIter->second;
                        foundMaterialName = true;
                    }
                }
                if (!foundMaterialName) {
                    networkMaterial = networkMaterialResource->parsedMaterials.networkMaterials[networkMaterialResource->parsedMaterials.names[0]];
                }
            }
            // Graphics that can't build a shader material's code would draw it as a blank template (white, lit). Left
            // out, the model's own material for that part shows instead: the default avatar's own materials are made
            // for this (the Lightling's dark skin and glowing lines without the shader's pulse). The .fst's materialMap
            // only; a material entity keeps its own rule.
            // The one shader material such graphics do draw: one whose text the app was built with (the Lightling's
            // own, shader::builtTexts()). Its text may still be on its way here, so the choice waits for the fetch to
            // end and this function runs again then, once; until then the part shows the model's own material, as
            // it does for good when the text is any other or never arrives.
            Procedural::BuiltTextState builtText = Procedural::BuiltTextState::NOT_BUILT;
            if (networkMaterial && networkMaterial->isProcedural() && !buildsTextShaders) {
                auto shaderMaterial = std::static_pointer_cast<graphics::ProceduralMaterial>(networkMaterial);
                builtText = shaderMaterial->builtTextState();
                if (builtText == Procedural::BuiltTextState::PENDING) {
                    quint64 never = 0;
                    const bool stampedHere = textAwaitedSince->compare_exchange_strong(never, usecTimestampNow());
                    auto runAgain = weakMaterialLoaded.lock();
                    auto textFetch = shaderMaterial->fragmentTextResource();
                    auto wait = weakTextWait.lock();    // none: the model left the scene or mapped its lines anew
                    if (runAgain && textFetch && wait) {
                        auto ran = std::make_shared<std::atomic<bool>>(false);
                        // The slot holds nothing of the connection itself (a handle kept inside its own slot would
                        // be a loop if the fetch went away unfinished) and this function only weakly its wait, so
                        // the connection ends with the fetch, the model or the model's leaving the scene, whichever
                        // comes first; a signal after the one run costs one call that does nothing.
                        auto once = [runAgain, ran]() {
                            if (!ran->exchange(true)) {
                                (*runAgain)();
                            }
                        };
                        // Not made when this line waits for this very fetch already (the material file loaded
                        // again while its text was still on its way): the connection there brings the one run.
                        if (wait->await(textFetch, once)) {
                            // the fetch may have ended between the question and the connection: no wait happened
                            // then, so the stamp this call made goes before the run (a wait of about 0 ms isn't
                            // said or counted)
                            if (shaderMaterial->builtTextState() != Procedural::BuiltTextState::PENDING) {
                                if (stampedHere) {
                                    textAwaitedSince->store(0);
                                }
                                once();
                            }
                        }
                    }
                    return;
                }
            }
            // How long the model's own material stood in for a shader material that then went on (its text arrived
            // after the model): said for the first few, counted for all. Debug, as the line below.
            if (builtText == Procedural::BuiltTextState::BUILT) {
                const quint64 since = textAwaitedSince->exchange(0);
                if (since != 0) {
                    static const uint32_t SAID_WAITS = 20;
                    static std::atomic<uint32_t> waits { 0 };
                    const uint32_t count = ++waits;
                    if (count <= SAID_WAITS) {
                        qCDebug(renderutils) << "Model" << self->getURL().toDisplayString() << "- its shader material"
                            << QString::fromStdString(mappedName) << "went on" << (usecTimestampNow() - since) / 1000
                            << "ms after the model's own material showed in its place (its text arrived then)."
                            " Such waits so far:" << count;
                    }
                }
            }
            if (networkMaterial && networkMaterial->isProcedural() && !buildsTextShaders
                    && builtText != Procedural::BuiltTextState::BUILT) {
                // Said once per model for the first few models, then once that more aren't named, and counted: the
                // addresses come from what a world sends, so neither the set nor the log may grow with them.
                // Debug, not info: the app hides hifi.* info lines unless Verbose Logging is on. The address and the
                // material's name are a world's text, so they're printed quoted (a line break can't start a line).
                static const size_t NAMED_MODELS = 20;
                static std::mutex loggedMutex;
                static std::set<QString> named;
                static uint64_t leftOut = 0;
                const QString modelURL = self->getURL().toDisplayString();
                std::lock_guard<std::mutex> lock(loggedMutex);
                ++leftOut;
                if (named.size() < NAMED_MODELS) {
                    if (named.insert(modelURL).second) {
                        qCDebug(renderutils) << "Model" << modelURL << "- its shader materials (the first:"
                            << QString::fromStdString(mappedName) << ") are left out: these graphics (Vulkan) can't build"
                            " shader materials yet, so the model's own materials show there. With Vulkan off, the shader"
                            " materials draw. Shader materials left out so far, all models:" << leftOut;
                        if (named.size() == NAMED_MODELS) {
                            qCDebug(renderutils) << "Further models' shader materials are left out the same way; they"
                                " aren't named in the log from here.";
                        }
                    }
                }
                return;
            }
            for (auto shapeID : shapeIDs) {
                if (shapeID < modelMeshRenderItemIDs.size()) {
                    auto itemID = modelMeshRenderItemIDs[shapeID];
                    auto meshIndex = shapeStates[shapeID]._meshIndex;
                    bool invalidatePayloadShapeKey = shouldInvalidatePayloadShapeKeyMap.at(meshIndex);
                    graphics::MaterialLayer material = graphics::MaterialLayer(networkMaterial, priorityMapPerResource.at(shapeID));
                    {
                        std::unique_lock<std::mutex> lock(self->_materialMappingMutex);
                        self->_materialMapping[shapeID].push_back(material);
                    }
                    transaction.updateItem<ModelMeshPartPayload>(itemID, [material, renderItemsKey,
                            invalidatePayloadShapeKey, primitiveMode, useDualQuaternionSkinning](ModelMeshPartPayload& data) {
                        data.addMaterial(material);
                        // if the material changed, we might need to update our item key or shape key
                        data.updateKey(renderItemsKey);
                        data.setShapeKey(invalidatePayloadShapeKey, primitiveMode, useDualQuaternionSkinning);
                    });
                }
            }
            AbstractViewStateInterface::instance()->getMain3DScene()->enqueueTransaction(transaction);
        };

        if (networkMaterialResource->isLoaded()) {
            (*materialLoadedPointer)();
        } else {
            connect(networkMaterialResource.data(), &Resource::finished, [materialLoadedPointer]() { (*materialLoadedPointer)(); });
        }
    }
}

void Model::addMaterial(graphics::MaterialLayer material, const std::string& parentMaterialName) {
    std::set<unsigned int> shapeIDs = getMeshIDsFromMaterialID(QString(parentMaterialName.c_str()));

    auto renderItemsKey = _renderItemKeyGlobalFlags;
    PrimitiveMode primitiveMode = getPrimitiveMode();
    bool useDualQuaternionSkinning = _useDualQuaternionSkinning;

    render::Transaction transaction;
    for (auto shapeID : shapeIDs) {
        if (shapeID < _modelMeshRenderItemIDs.size()) {
            auto itemID = _modelMeshRenderItemIDs[shapeID];
            auto meshIndex = _shapeStates[shapeID]._meshIndex;
            bool invalidatePayloadShapeKey = shouldInvalidatePayloadShapeKey(meshIndex);
            transaction.updateItem<ModelMeshPartPayload>(itemID, [material, renderItemsKey,
                invalidatePayloadShapeKey, primitiveMode, useDualQuaternionSkinning](ModelMeshPartPayload& data) {
                data.addMaterial(material);
                // if the material changed, we might need to update our item key or shape key
                data.updateKey(renderItemsKey);
                data.setShapeKey(invalidatePayloadShapeKey, primitiveMode, useDualQuaternionSkinning);
            });
        }
    }
    AbstractViewStateInterface::instance()->getMain3DScene()->enqueueTransaction(transaction);
}

void Model::removeMaterial(graphics::MaterialPointer material, const std::string& parentMaterialName) {
    std::set<unsigned int> shapeIDs = getMeshIDsFromMaterialID(QString(parentMaterialName.c_str()));
    render::Transaction transaction;
    for (auto shapeID : shapeIDs) {
        if (shapeID < _modelMeshRenderItemIDs.size()) {
            auto itemID = _modelMeshRenderItemIDs[shapeID];
            auto renderItemsKey = _renderItemKeyGlobalFlags;
            PrimitiveMode primitiveMode = getPrimitiveMode();
            auto meshIndex = _shapeStates[shapeID]._meshIndex;
            bool invalidatePayloadShapeKey = shouldInvalidatePayloadShapeKey(meshIndex);
            bool useDualQuaternionSkinning = _useDualQuaternionSkinning;
            transaction.updateItem<ModelMeshPartPayload>(itemID, [material, renderItemsKey,
                invalidatePayloadShapeKey, primitiveMode, useDualQuaternionSkinning](ModelMeshPartPayload& data) {
                data.removeMaterial(material);
                // if the material changed, we might need to update our item key or shape key
                data.updateKey(renderItemsKey);
                data.setShapeKey(invalidatePayloadShapeKey, primitiveMode, useDualQuaternionSkinning);
            });
        }
    }
    AbstractViewStateInterface::instance()->getMain3DScene()->enqueueTransaction(transaction);
}

class CollisionRenderGeometry : public NetworkModel {
public:
    CollisionRenderGeometry(graphics::MeshPointer mesh) {
        _hfmModel = std::make_shared<HFMModel>();
        std::shared_ptr<GeometryMeshes> meshes = std::make_shared<GeometryMeshes>();
        meshes->push_back(mesh);
        _meshes = meshes;
    }
};

static void packBlendshapeOffsetTo_Pos_F32_3xSN10_Nor_3xSN10_Tan_3xSN10(glm::uvec4& packed, const BlendshapeOffsetUnpacked& unpacked) {
    float len = glm::compMax(glm::abs(unpacked.positionOffset));
    glm::vec3 normalizedPos(unpacked.positionOffset);
    if (len > 0.0f) {
        normalizedPos /= len;
    } else {
        len = 1.0f;
    }

    packed = glm::uvec4(
        glm::floatBitsToUint(len),
        glm_packSnorm3x10_1x2(glm::vec4(normalizedPos, 0.0f)),
        glm_packSnorm3x10_1x2(glm::vec4(unpacked.normalOffset, 0.0f)),
        glm_packSnorm3x10_1x2(glm::vec4(unpacked.tangentOffset, 0.0f))
    );
}

static void packBlendshapeOffsets_ref(BlendshapeOffsetUnpacked* unpacked, BlendshapeOffsetPacked* packed, int size) {
    for (int i = 0; i < size; ++i) {
        packBlendshapeOffsetTo_Pos_F32_3xSN10_Nor_3xSN10_Tan_3xSN10((*packed).packedPosNorTan, (*unpacked));
        ++unpacked;
        ++packed;
    }
}

#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
//
// Runtime CPU dispatch
//
#include <CPUDetect.h>

void packBlendshapeOffsets_AVX2(float (*unpacked)[9], uint32_t (*packed)[4], int size);

static void packBlendshapeOffsets(BlendshapeOffsetUnpacked* unpacked, BlendshapeOffsetPacked* packed, int size) {
    static bool _cpuSupportsAVX2 = cpuSupportsAVX2();
    if (_cpuSupportsAVX2) {
        static_assert(sizeof(BlendshapeOffsetUnpacked) == 9 * sizeof(float), "struct BlendshapeOffsetUnpacked size doesn't match.");
        static_assert(sizeof(BlendshapeOffsetPacked) == 4 * sizeof(uint32_t), "struct BlendshapeOffsetPacked size doesn't match.");
        packBlendshapeOffsets_AVX2((float(*)[9])unpacked, (uint32_t(*)[4])packed, size);
    } else {
        packBlendshapeOffsets_ref(unpacked, packed, size);
    }
}

#else   // portable reference code
static auto& packBlendshapeOffsets = packBlendshapeOffsets_ref;
#endif

// the packing of a zero offset, made once with the packer itself (it is not all-zero bits: the length packs as 1.0f)
static const BlendshapeOffsetPacked& packedZeroBlendshapeOffset() {
    static const BlendshapeOffsetPacked zero = [] {
        BlendshapeOffsetUnpacked unpacked;
        memset(&unpacked, 0, sizeof(unpacked));
        BlendshapeOffsetPacked packed;
        packBlendshapeOffsets(&unpacked, &packed, 1);
        return packed;
    }();
    return zero;
}

class Blender : public QRunnable {
public:

    Blender(ModelPointer model, HFMModel::ConstPointer hfmModel, int blendNumber, const QVector<float>& blendshapeCoefficients);

    virtual void run() override;

private:
    ModelPointer _model;
    HFMModel::ConstPointer _hfmModel;
    int _blendNumber;
    QVector<float> _blendshapeCoefficients;
};

Blender::Blender(ModelPointer model, HFMModel::ConstPointer hfmModel, int blendNumber, const QVector<float>& blendshapeCoefficients) :
    _model(model),
    _hfmModel(hfmModel),
    _blendNumber(blendNumber),
    _blendshapeCoefficients(blendshapeCoefficients) {
}

void Blender::run() {
    DETAILED_PROFILE_RANGE_EX(simulation_animation, __FUNCTION__, 0xFFFF0000, 0, { { "url", _model->getURL().toString() } });
    int numBlendshapeOffsets = 0;  // number of offsets required for all meshes.
    int maxBlendshapeOffsets = 0;  // number of offsets in the largest mesh.
    int numMeshes = 0;  // number of meshes in this model.
    for (auto meshIter = _hfmModel->meshes.cbegin(); meshIter != _hfmModel->meshes.cend(); ++meshIter) {
        numMeshes++;
        if (meshIter->blendshapes.isEmpty()) {
            continue;
        }
        int numVertsInMesh = meshIter->vertices.size();
        numBlendshapeOffsets += numVertsInMesh;
        maxBlendshapeOffsets = std::max(maxBlendshapeOffsets, numVertsInMesh);
    }

    // allocate the required sizes
    QVector<int> blendedMeshSizes;
    blendedMeshSizes.reserve(numMeshes);

    QVector<BlendshapeOffset> packedBlendshapeOffsets;
    packedBlendshapeOffsets.resize(numBlendshapeOffsets);

    QVector<BlendshapeOffsetUnpacked> unpackedBlendshapeOffsets;
    unpackedBlendshapeOffsets.resize(maxBlendshapeOffsets);    // reuse for all meshes

    int offset = 0;
    for (auto meshIter = _hfmModel->meshes.cbegin(); meshIter != _hfmModel->meshes.cend(); ++meshIter) {
        if (meshIter->blendshapes.isEmpty()) {
            blendedMeshSizes.push_back(0);
            continue;
        }
        int numVertsInMesh = meshIter->vertices.size();
        blendedMeshSizes.push_back(numVertsInMesh);
        auto packed = packedBlendshapeOffsets.data() + offset;

        // a mesh none of whose shapes is in use this blend (a hidden hairstyle, a face at rest) takes the packed zero
        // offset for every vertex: no clearing, no accumulation, no packing. The Lightling's hidden twin tails (10.1k
        // vertices, one shape at 0) were cleared and re-packed at every blink of every Lightling in view (avatars and
        // performance, 2026-10-28)
        const float EPSILON = 0.0001f;
        const int numShapes = qMin(_blendshapeCoefficients.size(), meshIter->blendshapes.size());
        // per slot: a mesh's blendshapes are indexed by the model's slots, with empty entries for the shapes it lacks,
        // so a blink (slot 0) must not count for a mesh whose only shape sits at slot 88 (avatars' catch)
        bool anyShapeInUse = false;
        for (int i = 0; i < numShapes && !anyShapeInUse; i++) {
            anyShapeInUse = _blendshapeCoefficients.at(i) >= EPSILON && !meshIter->blendshapes.at(i).indices.isEmpty();
        }
        if (!anyShapeInUse) {
            std::fill(packed, packed + numVertsInMesh, packedZeroBlendshapeOffset());
            offset += numVertsInMesh;
            continue;
        }

        // initialize offsets to zero
        memset(unpackedBlendshapeOffsets.data(), 0, numVertsInMesh * sizeof(BlendshapeOffsetUnpacked));

        // for each blendshape in this mesh, accumulate the offsets into unpackedBlendshapeOffsets.
        const float NORMAL_COEFFICIENT_SCALE = 0.01f;
        for (int i = 0; i < numShapes; i++) {
            float vertexCoefficient = _blendshapeCoefficients.at(i);
            if (vertexCoefficient < EPSILON) {
                continue;
            }

            float normalCoefficient = vertexCoefficient * NORMAL_COEFFICIENT_SCALE;
            const HFMBlendshape& blendshape = meshIter->blendshapes.at(i);
            for (int j = 0; j < blendshape.indices.size(); ++j) {
                int index = blendshape.indices.at(j);

                auto& currentBlendshapeOffset = unpackedBlendshapeOffsets[index];
                currentBlendshapeOffset.positionOffset += blendshape.vertices.at(j) * vertexCoefficient;
                currentBlendshapeOffset.normalOffset += blendshape.normals.at(j) * normalCoefficient;
                if (j < blendshape.tangents.size()) {
                    currentBlendshapeOffset.tangentOffset += blendshape.tangents.at(j) * normalCoefficient;
                }
            }
        }

        // convert unpackedBlendshapeOffsets into packedBlendshapeOffsets for the gpu.
        auto unpacked = unpackedBlendshapeOffsets.data();
        packBlendshapeOffsets(unpacked, packed, numVertsInMesh);

        offset += numVertsInMesh;
    }
    Q_ASSERT(offset == numBlendshapeOffsets);

    // post the result to the ModelBlender, which will dispatch to the model if still alive
    QMetaObject::invokeMethod(DependencyManager::get<ModelBlender>().data(), "setBlendedVertices",
                              Q_ARG(ModelPointer, _model), Q_ARG(int, _blendNumber),
                              Q_ARG(QVector<BlendshapeOffset>, packedBlendshapeOffsets),
                              Q_ARG(QVector<int>, blendedMeshSizes));
}

bool Model::maybeStartBlender() {
    if (isLoaded()) {
        QThreadPool::globalInstance()->start(new Blender(getThisPointer(), getNetworkModel()->getConstHFMModelPointer(),
                                                         ++_blendNumber, _blendshapeCoefficients));
        return true;
    }
    return false;
}

ModelBlender::ModelBlender() :
    _pendingBlenders(0) {
}

ModelBlender::~ModelBlender() {
}

void ModelBlender::noteRequiresBlend(ModelPointer model) {
    Lock lock(_mutex);
    if (_modelsRequiringBlendsSet.find(model) == _modelsRequiringBlendsSet.end()) {
        _modelsRequiringBlendsQueue.push(model);
        _modelsRequiringBlendsSet.insert(model);
    }

    if (_pendingBlenders < QThread::idealThreadCount()) {
        while (!_modelsRequiringBlendsQueue.empty()) {
            auto weakPtr = _modelsRequiringBlendsQueue.front();
            _modelsRequiringBlendsQueue.pop();
            _modelsRequiringBlendsSet.erase(weakPtr);
            ModelPointer nextModel = weakPtr.lock();
            if (nextModel && nextModel->maybeStartBlender()) {
                _pendingBlenders++;
                return;
            }
        }
    }
}

void ModelBlender::setBlendedVertices(ModelPointer model, int blendNumber, QVector<BlendshapeOffset> blendshapeOffsets, QVector<int> blendedMeshSizes) {
    if (model) {
        auto blendshapeOperator = model->getModelBlendshapeOperator();
        if (blendshapeOperator) {
            blendshapeOperator(blendNumber, blendshapeOffsets, blendedMeshSizes, model->fetchRenderItemIDs());
        }
    }

    {
        Lock lock(_mutex);
        _pendingBlenders--;
        while (!_modelsRequiringBlendsQueue.empty()) {
            auto weakPtr = _modelsRequiringBlendsQueue.front();
            _modelsRequiringBlendsQueue.pop();
            _modelsRequiringBlendsSet.erase(weakPtr);
            ModelPointer nextModel = weakPtr.lock();
            if (nextModel && nextModel->maybeStartBlender()) {
                _pendingBlenders++;
                break;
            }
        }
    }
}
