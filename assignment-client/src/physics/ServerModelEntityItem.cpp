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

#include <algorithm>
#include <limits>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include <QtCore/QRunnable>
#include <QtCore/QScopedPointer>
#include <QtCore/QThreadPool>
#include <QtCore/QUrl>

#include <EntityTree.h>
#include <NetworkingConstants.h>
#include <PhysicsLogging.h>
#include <ResourceManager.h>
#include <ResourceRequest.h>
#include <SharedUtil.h>
#include <hfm/CollisionFile.h>

// Starting limits (vehicle master plan entry 35): measured numbers replace them.
const size_t ServerModelEntityItem::MAX_TOTAL_TRIANGLES = 2000000;
const int ServerModelEntityItem::MAX_FETCHES = 4;

namespace {
    // A collision file is fetched and read once for every model that names it, and its triangles count once toward
    // the server's total; every model of the same file and size shares one built shape.
    struct Shared {
        std::mutex mutex;
        std::unordered_map<std::string, std::weak_ptr<const hfm::CollisionMesh>> meshes;   // by the file's hash
        std::unordered_map<std::string, std::weak_ptr<const ShapeInfo>> shapes;            // by the shape's key
        std::unordered_map<std::string, int> pending;   // hashes being fetched or read now
        // What this server will not ask for again, whichever model names it and at whatever size: a content that was
        // read and refused (by its hash), and an address whose fetch failed (until the time kept with it; for ever
        // when the failure was final).
        std::unordered_set<std::string> refused;
        struct Failure {
            quint64 notBefore { 0 };
            int retries { 0 };
            int lateTries { 0 };   // how often the server did not answer: the first few are asked again soon
            bool serverLate { false };   // the server did not answer (as opposed to answering that the file is not there)
        };
        std::unordered_map<std::string, Failure> failures;
    };
    const quint64 NEVER = std::numeric_limits<quint64>::max();
    Shared& sharedFiles() {
        static Shared instance;
        return instance;
    }
    std::atomic<size_t> totalTriangles { 0 };
    std::atomic<int> activeFetches { 0 };

    void donePending(const QString& hash) {
        Shared& all = sharedFiles();
        std::lock_guard<std::mutex> guard(all.mutex);
        auto itr = all.pending.find(hash.toStdString());
        if (itr != all.pending.end() && --itr->second <= 0) {
            all.pending.erase(itr);
        }
    }

    // the one form an address has in the failure list, whoever wrote it and however (an upper-case host, a default
    // port spelled out, a letter given as a percent code are the same address)
    std::string addressKey(const QUrl& url) {
        return url.adjusted(QUrl::NormalizePathSegments).toString(QUrl::FullyEncoded).toStdString();
    }

    // The two lists stay small: each address an editor tries adds an entry. Past the limit they start again (a
    // refusal forgotten costs one more fetch and one more check, nothing else).
    const size_t MAX_REMEMBERED = 4096;

    QString shapeKey(const QString& hash, const glm::vec3& dimensions) {
        return QString("collision/%1/%2,%3,%4").arg(hash)
            .arg((double)dimensions.x, 0, 'g', 9).arg((double)dimensions.y, 0, 'g', 9).arg((double)dimensions.z, 0, 'g', 9);
    }

    // what a log line says of an address: where it is and which content, never the address itself
    QString describeFile(const QUrl& url, const QString& hash) {
        return QString("%1 on %2").arg(hash.left(12), url.scheme() == URL_SCHEME_ATP ? QString("the world's asset server") : url.host());
    }

    // Adds to the server's total unless that would pass the limit: compared and added in one step, so workers that
    // finish together cannot pass it between them.
    bool addTriangles(size_t triangles) {
        size_t total = totalTriangles.load();
        do {
            if (total + triangles > ServerModelEntityItem::MAX_TOTAL_TRIANGLES) {
                return false;
            }
        } while (!totalTriangles.compare_exchange_weak(total, total + triangles));
        return true;
    }

    // The file's points are in the model's unit space; the entity's size is applied here. The registration point is
    // applied by the entity (adjustShapeInfoByRegistration), as for every shape. Each shape made is a mesh the server
    // builds, so its triangles count toward the server's total until it is let go; null when they would pass it.
    std::shared_ptr<const ShapeInfo> makeShape(const hfm::CollisionMesh& mesh, const QString& key, const glm::vec3& dimensions) {
        const size_t triangles = mesh.numTriangles();
        if (!addTriangles(triangles)) {
            return nullptr;
        }
        ShapeInfo::PointList points;
        points.reserve((int)mesh.points.size());
        for (const glm::vec3& point : mesh.points) {
            points.push_back(dimensions * (point - glm::vec3(0.5f)));
        }
        std::shared_ptr<ShapeInfo> info(new ShapeInfo(), [triangles](ShapeInfo* made) {
            totalTriangles -= triangles;
            delete made;
        });
        info->setParams(SHAPE_TYPE_STATIC_MESH, 0.5f * dimensions, key);
        info->setPointCollection({ points });
        ShapeInfo::TriangleIndices& indices = info->getTriangleIndices();
        indices.reserve((int)mesh.indices.size());
        for (uint32_t index : mesh.indices) {
            indices.push_back((int32_t)index);
        }
        return info;
    }

    QString overTheTotal(size_t triangles) {
        return QString("its %1 triangles at this size would take this world's collision meshes past the server's limit of %2")
            .arg(triangles).arg(ServerModelEntityItem::MAX_TOTAL_TRIANGLES);
    }

    // entries whose file or shape has been let go; called with the mutex held, when something is put in
    void sweep(Shared& all) {
        for (auto itr = all.meshes.begin(); itr != all.meshes.end();) {
            itr = itr->second.expired() ? all.meshes.erase(itr) : std::next(itr);
        }
        for (auto itr = all.shapes.begin(); itr != all.shapes.end();) {
            itr = itr->second.expired() ? all.shapes.erase(itr) : std::next(itr);
        }
    }

    struct ReadOutcome {
        std::shared_ptr<const hfm::CollisionMesh> mesh;
        QString error;
        bool isNamedContent { false };  // the bytes are the content the name gives (whether or not the reader took them)
    };

    // The check and the read, on a worker: nothing of the entity is touched here.
    ReadOutcome readFile(const QByteArray& data, const QUrl& url) {
        ReadOutcome outcome;
        if ((size_t)data.size() > hfm::collisionfile::MAX_BYTES) {
            outcome.error = hfm::collisionfile::describe(hfm::collisionfile::ReadResult::TooLong);
            return outcome;
        }
        if (!hfm::collisionfile::matchesName(data, url.path())) {
            outcome.error = "its content is not the one its name gives";
            return outcome;
        }
        outcome.isNamedContent = true;
        hfm::CollisionMesh mesh;
        const hfm::collisionfile::ReadResult result = hfm::collisionfile::read(data, mesh);
        if (result != hfm::collisionfile::ReadResult::Ok) {
            outcome.error = hfm::collisionfile::describe(result);
            return outcome;
        }
        outcome.mesh = std::make_shared<const hfm::CollisionMesh>(std::move(mesh));
        return outcome;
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

// The address in compoundShapeURL is a collision file only on a model that stands still with a static mesh shape;
// on any other model it is whatever it was before (a hull's model), and is left alone here.
bool ServerModelEntityItem::wantsCollisionFile() const {
    return !getCollisionless() && !getDynamic() && getShapeType() == SHAPE_TYPE_STATIC_MESH;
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
    // a model with no collision file is not waited for: _built is set for it at the first update
    if (!wantsCollisionFile()) {
        return false;
    }
    // A model whose file's server did not answer is still on its way: at a world's start the asset server can come
    // up after this server, the first ask is answered "unavailable", and the file arrives at the next try, so the
    // start's wait goes on for it (the wait's own limits end it). A server that answered that the file is not there,
    // or refused it, has settled the matter for the start: such a model is tried again later without holding anyone.
    return resultWithReadLock<bool>([&] { return !_built || _serverLate; });
}

void ServerModelEntityItem::update() {
    // The properties are read outside the lock (their getters take the entity's read lock). This runs for every model
    // once a second on the server's own thread: while the model's address and size are the ones last looked at, the
    // hash and the key made from them are kept, and nothing is parsed or formatted.
    const bool wanted = wantsCollisionFile();
    const QString address = wanted ? getCompoundShapeURL() : QString();
    const glm::vec3 dimensions = getScaledDimensions();
    QString hash;
    QString key;
    bool settled = false;
    const bool seen = resultWithReadLock<bool>([&] {
        if (!_seen || wanted != _seenWanted || dimensions != _seenDimensions || address != _seenAddress) {
            return false;
        }
        hash = _seenHash;
        key = _seenKey;
        settled = _built && key == _builtKey && _retryTime == 0;
        return true;
    });
    if (settled) {
        return;
    }
    if (!seen) {
        if (wanted && !address.isEmpty()) {
            // an address and nothing else: no query, fragment, user name or password, so one content has one address
            const QUrl url(address.trimmed());
            const QString scheme = url.scheme();
            if ((scheme == HIFI_URL_SCHEME_HTTP || scheme == HIFI_URL_SCHEME_HTTPS || scheme == URL_SCHEME_ATP)
                && !url.hasQuery() && !url.hasFragment() && url.userInfo().isEmpty()
                && hfm::collisionfile::isFileName(url.path(), &hash)) {
                key = shapeKey(hash, dimensions);
            } else {
                hash.clear();
            }
        }
        withWriteLock([&] {
            _seen = true;
            _seenWanted = wanted;
            _seenAddress = address;
            _seenDimensions = dimensions;
            _seenHash = hash;
            _seenKey = key;
        });
    }
    const quint64 now = usecTimestampNow();

    bool changed = false;
    bool start = false;
    withWriteLock([&] {
        if (key == _builtKey && _built) {
            if (_retryTime == 0 || now < _retryTime) {
                return;
            }
            // A fetch that did not get through is tried again from here. The time stays as it is until that try
            // ends (a shape taken, or a failure with its own next time): a try put off below, by the limit on
            // fetches at once or a file on its way for another model, is then made at the next update, not dropped.
        }
        if (key.isEmpty()) {
            // no collision file (any more): the body goes with the shape
            changed = (bool)_shape;
            _shape.reset();
            _mesh.reset();
            _builtKey = key;
            _built = true;
            _retryTime = 0;
            _serverLate = false;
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
    // A model being resized is rebuilt once, a second after the edits stop
    const quint64 EDIT_SETTLE_TIME = USECS_PER_SECOND;
    if (now < getLastEdited() + EDIT_SETTLE_TIME && resultWithReadLock<bool>([&] { return (bool)_shape; })) {
        return;
    }
    // the same file read already for another model: its shape at this size is shared too, or made now. Or the file
    // is on its way for another model.
    std::shared_ptr<const ShapeInfo> shape;
    std::shared_ptr<const hfm::CollisionMesh> mesh;
    bool pending = false;
    {
        Shared& all = sharedFiles();
        std::lock_guard<std::mutex> guard(all.mutex);
        auto meshItr = all.meshes.find(hash.toStdString());
        if (meshItr != all.meshes.end()) {
            mesh = meshItr->second.lock();
            if (!mesh) {
                all.meshes.erase(meshItr);
            }
        }
        if (mesh) {
            auto shapeItr = all.shapes.find(key.toStdString());
            if (shapeItr != all.shapes.end()) {
                shape = shapeItr->second.lock();
                if (!shape) {
                    all.shapes.erase(shapeItr);
                }
            }
        } else {
            pending = all.pending.count(hash.toStdString()) > 0;
        }
    }
    if (mesh && shape) {
        dropRequest();
        takeShape(key, shape, mesh);
        return;
    }
    if (mesh) {
        // the file is here, at another size: its shape for this size is made on a worker, as the first one was
        dropRequest();
        uint64_t serial = 0;
        withWriteLock([&] {
            _requestKey = key;
            _requestHash = hash;
            _working = true;
            serial = ++_fetchSerial;
        });
        std::weak_ptr<EntityItem> weakThis = getThisPointer();
        const QString name = getName();
        const QUuid id = getID();
        QThreadPool::globalInstance()->start(QRunnable::create([weakThis, mesh, key, dimensions, serial, name, id] {
            std::shared_ptr<const ShapeInfo> made = makeShape(*mesh, key, dimensions);
            if (made) {
                Shared& all = sharedFiles();
                std::lock_guard<std::mutex> guard(all.mutex);
                sweep(all);
                all.shapes[key.toStdString()] = made;
            } else {
                qCWarning(physics) << "physics-server: model" << name << id << "has no collision mesh at this size:"
                    << overTheTotal(mesh->numTriangles());
            }
            EntityItemPointer strongThis = weakThis.lock();
            if (!strongThis) {
                return;
            }
            QMetaObject::invokeMethod(strongThis.get(), [weakThis, key, serial, made, mesh] {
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
                    return;
                }
                if (made) {
                    entity->takeShape(key, made, mesh);
                } else {
                    entity->fail(key, 0);
                }
            }, Qt::QueuedConnection);
        }));
        return;
    }
    if (pending) {
        return;   // asked again at the next update
    }
    {
        // refused or failed already for another model, or for this one at another size: not fetched again
        bool refused = false;
        bool serverLate = false;
        quint64 notBefore = 0;
        {
            Shared& all = sharedFiles();
            std::lock_guard<std::mutex> guard(all.mutex);
            refused = all.refused.count(hash.toStdString()) > 0;
            auto failure = all.failures.find(addressKey(QUrl(address.trimmed())));
            if (failure != all.failures.end()) {
                notBefore = failure->second.notBefore;
                serverLate = failure->second.serverLate;
            }
        }
        if (refused || notBefore == NEVER) {
            dropRequest();
            fail(key, 0);
            return;
        }
        if (now < notBefore) {
            dropRequest();
            fail(key, notBefore, serverLate);
            return;
        }
    }
    if (activeFetches.load() >= MAX_FETCHES) {
        return;   // asked again at the next update
    }
    fetch(address.trimmed(), hash, key, dimensions);
}

void ServerModelEntityItem::fetch(const QString& address, const QString& hash, const QString& key, const glm::vec3& dimensions) {
    dropRequest();
    const QUrl url(address);
    const QString file = describeFile(url, hash);
    ResourceRequest* request = DependencyManager::get<ResourceManager>()->createResourceRequest(this, url, true, -1, "ServerModelEntityItem::fetch");
    if (!request) {
        qCWarning(physics) << "physics-server: model" << getName() << getID() << "collision file" << file
            << "is not asked for: this server makes no request for that address";
        fail(key, 0);
        return;
    }
    // a collision file comes from Darkride's own content hosts or the world's own asset server, from nowhere else
    request->setOurHostsOnly(true);
    request->setCacheEnabled(true);
    uint64_t serial = 0;
    withWriteLock([&] {
        _requestKey = key;
        _requestHash = hash;
        _request = request;
        serial = ++_fetchSerial;
    });
    {
        Shared& all = sharedFiles();
        std::lock_guard<std::mutex> guard(all.mutex);
        ++all.pending[hash.toStdString()];
    }
    ++activeFetches;
    connect(request, &ResourceRequest::progress, this, [](qint64, qint64) { ++groundProgressCounter(); });
    // The handler owns the request from the moment it takes it below, on every way out (as the terrain's does).
    connect(request, &ResourceRequest::finished, this, [this, request, url, file, hash, key, dimensions, serial] {
        bool mine = false;
        withWriteLock([&] {
            if (_request == request && _fetchSerial == serial) {
                _request = nullptr;
                _working = true;
                mine = true;
            }
        });
        if (!mine) {
            return;   // dropped meanwhile: dropRequest() let it go and settled the counts
        }
        --activeFetches;
        QScopedPointer<ResourceRequest, QScopedPointerDeleteLater> holder(request);
        const ResourceRequest::Result result = request->getResult();
        if (result != ResourceRequest::Success) {
            // An address the rule refuses, or a file that is not there, is not asked for again until the model names
            // another. Anything else may be the file's server being late: asked again, each time after twice as long.
            // an address the rule refuses stays refused; a file that is not there may be on its way (an upload still
            // finishing), so it is asked for again like any other failure, after longer each time
            // (a file larger than a collision file may be is final too: the same address gives the same file)
            const bool isFinal = result == ResourceRequest::AccessDenied || result == ResourceRequest::InvalidURL
                || request->stoppedForSize();
            // the server did not answer in time or was not there yet: the one kind of failure a start waits out
            const bool serverLate = result == ResourceRequest::ServerUnavailable || result == ResourceRequest::Timeout;
            quint64 retryAfter = 0;
            int wait = 0;
            {
                const int FIRST_RETRY_SECONDS = 10;
                const int LAST_RETRY_SECONDS = 600;
                // A server that did not answer is most often one still coming up at a world's start, and the start
                // waits for it only while something moves within thirty seconds: so it is asked again every few
                // seconds for about that long, and after that like any other failure.
                const int LATE_RETRY_SECONDS = 3;
                const int LATE_RETRIES = 10;
                Shared& all = sharedFiles();
                std::lock_guard<std::mutex> guard(all.mutex);
                if (all.failures.size() >= MAX_REMEMBERED) {
                    all.failures.clear();
                }
                Shared::Failure& failure = all.failures[addressKey(url)];
                if (isFinal) {
                    failure.notBefore = NEVER;
                } else {
                    if (serverLate && failure.lateTries < LATE_RETRIES) {
                        ++failure.lateTries;
                        wait = LATE_RETRY_SECONDS;
                    } else {
                        wait = std::min(FIRST_RETRY_SECONDS << std::min(failure.retries++, 6), LAST_RETRY_SECONDS);
                    }
                    retryAfter = usecTimestampNow() + (quint64)wait * USECS_PER_SECOND;
                    failure.notBefore = retryAfter;
                }
                failure.serverLate = serverLate && !isFinal;
            }
            qCWarning(physics) << "physics-server: model" << getName() << getID() << "collision file" << file
                << "could not be fetched:" << request->getResultString()
                << (isFinal ? QString("(not asked again)") : QString("(trying again in %1 s)").arg(wait));
            donePending(hash);
            withWriteLock([&] { _working = false; });
            fail(key, retryAfter, serverLate && !isFinal);
            return;
        }
        const QByteArray data = request->getData();
        // the check and the read on a worker; the result comes back to this object's thread
        std::weak_ptr<EntityItem> weakThis = getThisPointer();
        const QString name = getName();
        const QUuid id = getID();
        QThreadPool::globalInstance()->start(QRunnable::create([weakThis, data, url, file, hash, key, dimensions, serial, name, id] {
            const quint64 began = usecTimestampNow();
            ReadOutcome outcome = readFile(data, url);
            const bool readOk = (bool)outcome.mesh;
            const bool namedContent = outcome.isNamedContent;
            std::shared_ptr<const ShapeInfo> shape;
            if (outcome.mesh) {
                shape = makeShape(*outcome.mesh, key, dimensions);
                if (shape) {
                    Shared& all = sharedFiles();
                    std::lock_guard<std::mutex> guard(all.mutex);
                    sweep(all);
                    all.meshes[hash.toStdString()] = outcome.mesh;
                    all.shapes[key.toStdString()] = shape;
                } else {
                    outcome.error = overTheTotal(outcome.mesh->numTriangles());
                    outcome.mesh.reset();
                }
            }
            {
                Shared& all = sharedFiles();
                std::lock_guard<std::mutex> guard(all.mutex);
                if (readOk) {
                    all.failures.erase(addressKey(url));
                } else if (namedContent) {
                    // the content its name gives, and the reader refuses it: that content is refused wherever it is
                    if (all.refused.size() >= MAX_REMEMBERED) {
                        all.refused.clear();
                    }
                    all.refused.insert(hash.toStdString());
                } else {
                    // some other content under that name (or too much of it): this address is not asked again; the
                    // content the name stands for is judged only by bytes that are it
                    if (all.failures.size() >= MAX_REMEMBERED) {
                        all.failures.clear();
                    }
                    all.failures[addressKey(url)].notBefore = NEVER;
                }
            }
            const quint64 took = (usecTimestampNow() - began) / 1000;
            if (outcome.mesh) {
                qCInfo(physics) << "physics-server: model" << name << id << "collision file read:" << outcome.mesh->points.size()
                    << "points," << outcome.mesh->numTriangles() << "triangles from" << file << "(" << data.size() / 1024 << "KB,"
                    << took << "ms on a worker;" << totalTriangles.load() << "collision triangles on this server )";
            } else {
                qCWarning(physics) << "physics-server: model" << name << id << "collision file" << file << "is refused:"
                    << outcome.error << "(not asked again until the model names another)";
            }
            donePending(hash);
            EntityItemPointer strongThis = weakThis.lock();
            if (!strongThis) {
                return;
            }
            const std::shared_ptr<const hfm::CollisionMesh> mesh = outcome.mesh;
            QMetaObject::invokeMethod(strongThis.get(), [weakThis, key, serial, shape, mesh] {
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
                if (shape) {
                    entity->takeShape(key, shape, mesh);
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
    QString hash;
    withWriteLock([&] {
        request = _request;
        hash = _requestHash;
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
        --activeFetches;
        donePending(hash);
    }
}

void ServerModelEntityItem::takeShape(const QString& key, std::shared_ptr<const ShapeInfo> shape, std::shared_ptr<const hfm::CollisionMesh> mesh) {
    withWriteLock([&] {
        _shape = shape;
        _mesh = mesh;
        _builtKey = key;
        _built = true;
        _retryTime = 0;
        _serverLate = false;
        _flags |= Simulation::DIRTY_SHAPE | Simulation::DIRTY_MASS;
    });
    if (auto tree = getTree()) {
        tree->entityChanged(getThisPointer());
    }
}

void ServerModelEntityItem::fail(const QString& key, quint64 retryAfter, bool serverLate) {
    bool changed = false;
    withWriteLock([&] {
        changed = (bool)_shape;
        _shape.reset();
        _mesh.reset();
        _builtKey = key;
        _built = true;
        _retryTime = retryAfter;
        _serverLate = serverLate;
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
