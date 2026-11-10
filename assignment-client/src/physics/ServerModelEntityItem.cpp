//
//  ServerModelEntityItem.cpp
//  assignment-client/src/physics
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
// FROZEN: DARKRIDE VEHICLE PATH. DO NOT EDIT WITHOUT THE MASTER PLAN (see the note in PhysicsServer.cpp).
//

#include "ServerModelEntityItem.h"

#include "GroundProgress.h"

#include <atomic>
#include <mutex>
#include <unordered_map>

#include <glm/gtc/matrix_transform.hpp>

#include <QtCore/QRunnable>
#include <QtCore/QScopedPointer>
#include <QtCore/QThreadPool>
#include <QtCore/QUrl>

#include <AnimPose.h>
#include <AnimSkeleton.h>
#include <EntityTree.h>
#include <Extents.h>
#include <PhysicsLogging.h>
#include <ResourceManager.h>
#include <ResourceRequest.h>
#include <SharedUtil.h>
#include <hfm/HFM.h>
#include <hfm/HFMModelMath.h>
#include <model-networking/ModelLoader.h>

// Starting limits (vehicle master plan entry 35): measured numbers replace them.
const qint64 ServerModelEntityItem::MAX_FILE_BYTES = 64 * 1024 * 1024;
const size_t ServerModelEntityItem::MAX_TRIANGLES = 200000;
const size_t ServerModelEntityItem::MAX_TOTAL_TRIANGLES = 2000000;

namespace {
    // Every model of the same file, size and registration point shares one built shape; the file is read once for
    // them, and the triangles count once toward the server's total.
    struct SharedShapes {
        std::mutex mutex;
        std::unordered_map<std::string, std::weak_ptr<const ShapeInfo>> built;
        std::unordered_map<std::string, int> pending;   // keys being fetched or read now
    };
    SharedShapes& sharedShapes() {
        static SharedShapes shapes;
        return shapes;
    }
    std::atomic<size_t> totalTriangles { 0 };

    QString shapeKey(const QString& url, const glm::vec3& dimensions, const glm::vec3& registrationPoint) {
        return QString("model/%1/%2,%3,%4/%5,%6,%7").arg(url)
            .arg((double)dimensions.x, 0, 'g', 9).arg((double)dimensions.y, 0, 'g', 9).arg((double)dimensions.z, 0, 'g', 9)
            .arg((double)registrationPoint.x, 0, 'g', 9).arg((double)registrationPoint.y, 0, 'g', 9)
            .arg((double)registrationPoint.z, 0, 'g', 9);
    }

    struct BuildResult {
        std::shared_ptr<const ShapeInfo> shape;
        QString error;
        size_t triangles { 0 };
        size_t points { 0 };
    };

    // The read and the points, on a worker: nothing of the entity is touched here. The model is laid out as the
    // client lays it out: scaled so that its mesh extents fill the entity's dimensions, placed by the registration
    // point, each mesh instance under its joint's default pose.
    BuildResult buildShape(const QByteArray& data, const QUrl& url, const QString& key, const glm::vec3& dimensions,
                           const glm::vec3& registrationPoint) {
        BuildResult result;
        hfm::Model::Pointer model = ModelLoader().load(data, hifi::VariantMultiHash(), url, std::string());
        if (!model) {
            result.error = "not a model file this server can read";
            return result;
        }
        size_t sourceTriangles = 0;
        std::vector<hfm::TriangleListMesh> triangleListMeshes;
        triangleListMeshes.reserve(model->meshes.size());
        for (auto& mesh : model->meshes) {
            mesh.triangleListMesh = hfm::generateTriangleListMesh(std::vector<glm::vec3>(mesh.vertices.begin(), mesh.vertices.end()), mesh.parts);
            triangleListMeshes.push_back(mesh.triangleListMesh);
            sourceTriangles += mesh.triangleListMesh.indices.size() / 3;
        }
        for (auto& shape : model->shapes) {
            if (!shape.transformedExtents.isValid()) {
                hfm::calculateExtentsForShape(shape, triangleListMeshes, model->joints);
            }
        }
        triangleListMeshes.clear();
        triangleListMeshes.shrink_to_fit();
        Extents meshExtents = model->meshExtents;
        if (!meshExtents.isValid()) {
            hfm::calculateExtentsForModel(meshExtents, model->shapes);
        }
        if (!meshExtents.isValid()) {
            result.error = "no mesh in the file";
            return result;
        }

        const glm::vec3 minimum = glm::vec3(model->offset * glm::vec4(meshExtents.minimum, 1.0f));
        const glm::vec3 maximum = glm::vec3(model->offset * glm::vec4(meshExtents.maximum, 1.0f));
        const glm::vec3 MIN_MESH_DIMENSIONS { 1.0e-6f };
        const glm::vec3 meshDimensions = glm::max(maximum - minimum, MIN_MESH_DIMENSIONS);
        const glm::vec3 scale = dimensions / meshDimensions;
        const glm::vec3 offset = -minimum - (maximum - minimum) * registrationPoint;
        const AnimPose modelOffset(glm::scale(glm::mat4(1.0f), scale) * glm::translate(glm::mat4(1.0f), offset));
        const AnimPose geometryToRig = modelOffset * AnimPose(model->offset);

        std::vector<glm::mat4> jointTransforms;
        {
            AnimSkeleton skeleton(*model);
            const int numJoints = skeleton.getNumJoints();
            std::vector<AnimPose> absolutePoses((size_t)numJoints);
            jointTransforms.resize((size_t)numJoints);
            for (int i = 0; i < numJoints; ++i) {
                const int parentIndex = skeleton.getParentIndex(i);
                if (parentIndex >= 0 && parentIndex < i) {
                    absolutePoses[i] = absolutePoses[parentIndex] * skeleton.getRelativeDefaultPose(i);
                } else {
                    absolutePoses[i] = geometryToRig * skeleton.getRelativeDefaultPose(i);
                }
                jointTransforms[i] = (glm::mat4)absolutePoses[i];
            }
        }
        const glm::mat4 invRegistrationOffset = glm::translate(glm::mat4(1.0f), dimensions * (registrationPoint - ENTITY_ITEM_DEFAULT_REGISTRATION_POINT));

        ShapeInfo::PointList points;
        ShapeInfo::TriangleIndices indices;
        const hfm::StaticMeshPointsResult collected = hfm::collectStaticMeshPoints(*model, jointTransforms, invRegistrationOffset, points, indices);
        model.reset();   // the file's own data (textures inside an FBX among it) goes before the shape is kept
        if (collected != hfm::StaticMeshPointsResult::Ok) {
            result.error = collected == hfm::StaticMeshPointsResult::TooManyInstances ? "too many meshes in the file" : "too many vertices in the file";
            return result;
        }
        result.triangles = indices.size() / 3;
        result.points = points.size();
        if (points.size() < 3 || result.triangles < 1) {
            result.error = "no triangle in the file";
            return result;
        }
        if (result.triangles > ServerModelEntityItem::MAX_TRIANGLES) {
            result.error = QString("%1 triangles, over the limit of %2 for one model").arg(result.triangles).arg(ServerModelEntityItem::MAX_TRIANGLES);
            return result;
        }
        if (totalTriangles.load() + result.triangles > ServerModelEntityItem::MAX_TOTAL_TRIANGLES) {
            result.error = QString("%1 triangles would take this world's models past the server's limit of %2").arg(result.triangles).arg(ServerModelEntityItem::MAX_TOTAL_TRIANGLES);
            return result;
        }
        const size_t triangles = result.triangles;
        totalTriangles += triangles;
        std::shared_ptr<ShapeInfo> info(new ShapeInfo(), [triangles](ShapeInfo* shape) {
            totalTriangles -= triangles;
            delete shape;
        });
        info->setParams(SHAPE_TYPE_STATIC_MESH, 0.5f * dimensions, key);
        info->setPointCollection({ points });
        info->getTriangleIndices() = std::move(indices);
        result.shape = info;
        return result;
    }
}

size_t ServerModelEntityItem::getTotalTriangles() {
    return totalTriangles.load();
}

EntityItemPointer ServerModelEntityItem::factory(const EntityItemID& entityID, const EntityItemProperties& properties) {
    std::shared_ptr<ServerModelEntityItem> entity(new ServerModelEntityItem(entityID), [](ServerModelEntityItem* ptr) { ptr->deleteLater(); });
    entity->setProperties(properties);
    return entity;
}

ServerModelEntityItem::ServerModelEntityItem(const EntityItemID& entityItemID) : ModelEntityItem(entityItemID) {
}

ServerModelEntityItem::~ServerModelEntityItem() {
    dropRequest();
}

bool ServerModelEntityItem::wantsStaticMesh() const {
    return !getCollisionless() && getShapeType() == SHAPE_TYPE_STATIC_MESH;
}

bool ServerModelEntityItem::shouldBePhysical() const {
    if (getShapeType() == SHAPE_TYPE_STATIC_MESH) {
        // EntityItem keeps static meshes out of physics; this one is in once its mesh is built
        return !isDead() && !isLocalEntity() && resultWithReadLock<bool>([&] { return (bool)_shape; });
    }
    return ModelEntityItem::shouldBePhysical();
}

bool ServerModelEntityItem::isReadyToComputeShape() const {
    if (getShapeType() == SHAPE_TYPE_STATIC_MESH) {
        return resultWithReadLock<bool>([&] { return (bool)_shape; });
    }
    return ModelEntityItem::isReadyToComputeShape();
}

void ServerModelEntityItem::computeShapeInfo(ShapeInfo& info) {
    if (getShapeType() != SHAPE_TYPE_STATIC_MESH) {
        ModelEntityItem::computeShapeInfo(info);
        return;
    }
    std::shared_ptr<const ShapeInfo> shape = resultWithReadLock<std::shared_ptr<const ShapeInfo>>([&] { return _shape; });
    if (!shape) {
        info.setParams(SHAPE_TYPE_NONE, 0.5f * getScaledDimensions());
        return;
    }
    info = *shape;
    adjustShapeInfoByRegistration(info);
}

bool ServerModelEntityItem::isShapePending() const {
    if (!wantsStaticMesh()) {
        return false;
    }
    return resultWithReadLock<bool>([&] { return !_built; });
}

void ServerModelEntityItem::update() {
    // The properties are read outside the lock (their getters take the entity's read lock)
    const bool wanted = wantsStaticMesh();
    const QString url = getModelURL().trimmed();
    const glm::vec3 dimensions = getScaledDimensions();
    const glm::vec3 registrationPoint = getRegistrationPoint();
    const QString key = wanted && !url.isEmpty() ? shapeKey(url, dimensions, registrationPoint) : QString();
    const quint64 now = usecTimestampNow();

    bool changed = false;
    bool start = false;
    withWriteLock([&] {
        if (key == _builtKey && _built) {
            if (_retryTime == 0 || now < _retryTime) {
                return;
            }
            _retryTime = 0;   // a failed fetch, tried again
        }
        if (key.isEmpty()) {
            // no static mesh wanted (any more): the body goes with the shape
            changed = (bool)_shape;
            _shape.reset();
            _builtKey = key;
            _built = true;
            return;
        }
        if ((_request || _working) && key == _requestKey) {
            return;   // on its way
        }
        start = true;
    });
    if (changed) {
        dropRequest();
        withWriteLock([&] { _flags |= Simulation::DIRTY_SHAPE | Simulation::DIRTY_MASS; });
        if (auto tree = getTree()) {
            tree->entityChanged(getThisPointer());
        }
        return;
    }
    if (!start) {
        return;
    }
    // A model being dragged or resized is rebuilt once, a second after the edits stop
    const quint64 EDIT_SETTLE_TIME = USECS_PER_SECOND;
    if (now < getLastEdited() + EDIT_SETTLE_TIME && resultWithReadLock<bool>([&] { return (bool)_shape; })) {
        return;
    }
    if (url.endsWith(".fst", Qt::CaseInsensitive)) {
        qCWarning(physics) << "physics-server: model" << getName() << getID() << "is named by a mapping file (" << url
            << "): no collision mesh for it on this server";
        dropRequest();
        fail(key, 0);
        return;
    }
    // the same file at the same size, built already or being built for another model
    std::shared_ptr<const ShapeInfo> shared;
    bool pending = false;
    {
        SharedShapes& shapes = sharedShapes();
        std::lock_guard<std::mutex> guard(shapes.mutex);
        auto itr = shapes.built.find(key.toStdString());
        if (itr != shapes.built.end()) {
            shared = itr->second.lock();
            if (!shared) {
                shapes.built.erase(itr);
            }
        }
        pending = !shared && shapes.pending.count(key.toStdString()) > 0;
    }
    if (shared) {
        dropRequest();
        takeShape(key, shared);
        return;
    }
    if (pending) {
        return;   // asked again at the next update
    }
    fetch(url, key, dimensions, registrationPoint);
}

void ServerModelEntityItem::fetch(const QString& url, const QString& key, const glm::vec3& dimensions, const glm::vec3& registrationPoint) {
    dropRequest();
    const QUrl fetchURL(url);
    ResourceRequest* request = DependencyManager::get<ResourceManager>()->createResourceRequest(this, fetchURL, true, -1, "ServerModelEntityItem::fetch");
    if (!request) {
        qCWarning(physics) << "physics-server: model file" << url << "cannot be fetched: no request for that kind of URL";
        fail(key, 0);
        return;
    }
    uint64_t serial = 0;
    withWriteLock([&] {
        _requestKey = key;
        _request = request;
        serial = ++_fetchSerial;
    });
    {
        SharedShapes& shapes = sharedShapes();
        std::lock_guard<std::mutex> guard(shapes.mutex);
        ++shapes.pending[key.toStdString()];
    }
    auto donePending = [key] {
        SharedShapes& shapes = sharedShapes();
        std::lock_guard<std::mutex> guard(shapes.mutex);
        auto itr = shapes.pending.find(key.toStdString());
        if (itr != shapes.pending.end() && --itr->second <= 0) {
            shapes.pending.erase(itr);
        }
    };
    request->setCacheEnabled(true);
    connect(request, &ResourceRequest::progress, this, [](qint64, qint64) { ++groundProgressCounter(); });
    // The handler owns the request from the moment it takes it below, on every way out (as the terrain's does).
    connect(request, &ResourceRequest::finished, this, [this, request, url, fetchURL, key, dimensions, registrationPoint, serial, donePending] {
        bool mine = false;
        withWriteLock([&] {
            if (_request == request && _fetchSerial == serial) {
                _request = nullptr;
                _working = true;
                mine = true;
            }
        });
        if (!mine) {
            return;   // dropped meanwhile: dropRequest() let it go and settled the pending count
        }
        QScopedPointer<ResourceRequest, QScopedPointerDeleteLater> holder(request);
        const ResourceRequest::Result result = request->getResult();
        if (result != ResourceRequest::Success) {
            const quint64 RETRY_INTERVAL = 10 * USECS_PER_SECOND;
            qCWarning(physics) << "physics-server: model file" << url << "could not be fetched:" << request->getResultString()
                << "(trying again in 10 s)";
            donePending();
            withWriteLock([&] { _working = false; });
            fail(key, usecTimestampNow() + RETRY_INTERVAL);
            return;
        }
        const QByteArray data = request->getData();
        if (data.size() > MAX_FILE_BYTES) {
            qCWarning(physics) << "physics-server: model" << getName() << getID() << "has no collision mesh here: its file"
                << url << "is" << data.size() / (1024 * 1024) << "MB, over the limit of" << MAX_FILE_BYTES / (1024 * 1024)
                << "MB (textures kept inside the file count)";
            donePending();
            withWriteLock([&] { _working = false; });
            fail(key, 0);
            return;
        }
        // the read and the points on a worker; the result comes back to this object's thread
        std::weak_ptr<EntityItem> weakThis = getThisPointer();
        const QString name = getName();
        const QUuid id = getID();
        QThreadPool::globalInstance()->start(QRunnable::create([weakThis, data, url, fetchURL, key, dimensions, registrationPoint, serial, donePending, name, id] {
            const quint64 began = usecTimestampNow();
            BuildResult built = buildShape(data, fetchURL, key, dimensions, registrationPoint);
            const quint64 took = (usecTimestampNow() - began) / 1000;
            if (built.shape) {
                SharedShapes& shapes = sharedShapes();
                std::lock_guard<std::mutex> guard(shapes.mutex);
                shapes.built[key.toStdString()] = built.shape;
                qCInfo(physics) << "physics-server: model" << name << id << "collision mesh read:" << built.points << "points,"
                    << built.triangles << "triangles from" << url << "(" << data.size() / 1024 << "KB," << took << "ms on a worker;"
                    << totalTriangles.load() << "model triangles on this server )";
            } else {
                qCWarning(physics) << "physics-server: model" << name << id << "has no collision mesh here:" << url << ":" << built.error;
            }
            donePending();
            EntityItemPointer strongThis = weakThis.lock();
            if (!strongThis) {
                return;
            }
            QMetaObject::invokeMethod(strongThis.get(), [weakThis, key, serial, built] {
                auto entity = std::dynamic_pointer_cast<ServerModelEntityItem>(weakThis.lock());
                if (!entity) {
                    return;
                }
                bool mine = false;
                entity->withWriteLock([&] {
                    if (entity->_working && entity->_fetchSerial == serial) {
                        entity->_working = false;
                        mine = true;
                    }
                });
                if (!mine) {
                    return;   // the entity has moved on to another file or size
                }
                if (built.shape) {
                    entity->takeShape(key, built.shape);
                } else {
                    entity->fail(key, 0);
                }
            }, Qt::QueuedConnection);
        }));
    });
    request->send();
}

void ServerModelEntityItem::dropRequest() {
    ResourceRequest* request = nullptr;
    QString key;
    withWriteLock([&] {
        request = _request;
        key = _requestKey;
        _request = nullptr;
        if (_working) {
            // a worker is reading for an earlier state: its result is no longer this entity's
            _working = false;
            ++_fetchSerial;
        }
    });
    if (request) {
        request->disconnect(this);
        request->deleteLater();
        SharedShapes& shapes = sharedShapes();
        std::lock_guard<std::mutex> guard(shapes.mutex);
        auto itr = shapes.pending.find(key.toStdString());
        if (itr != shapes.pending.end() && --itr->second <= 0) {
            shapes.pending.erase(itr);
        }
    }
}

void ServerModelEntityItem::takeShape(const QString& key, std::shared_ptr<const ShapeInfo> shape) {
    withWriteLock([&] {
        _shape = shape;
        _builtKey = key;
        _built = true;
        _retryTime = 0;
        _flags |= Simulation::DIRTY_SHAPE | Simulation::DIRTY_MASS;
    });
    if (auto tree = getTree()) {
        tree->entityChanged(getThisPointer());
    }
}

void ServerModelEntityItem::fail(const QString& key, quint64 retryAfter) {
    bool changed = false;
    withWriteLock([&] {
        changed = (bool)_shape;
        _shape.reset();
        _builtKey = key;
        _built = true;
        _retryTime = retryAfter;
        if (changed) {
            _flags |= Simulation::DIRTY_SHAPE | Simulation::DIRTY_MASS;
        }
    });
    if (changed) {
        if (auto tree = getTree()) {
            tree->entityChanged(getThisPointer());
        }
    }
}
