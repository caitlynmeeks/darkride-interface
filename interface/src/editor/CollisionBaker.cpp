//
//  CollisionBaker.cpp
//  interface/src/editor
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "CollisionBaker.h"
#include "CollisionFetch.h"

#include <algorithm>
#include <iterator>
#include <memory>

#include <QtConcurrent/QtConcurrentRun>
#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <EntityItemProperties.h>
#include <EntityScriptingInterface.h>
#include <EntityTree.h>
#include <EntityTreeElement.h>
#include <EntityTreeRenderer.h>
#include <ModelEntityItem.h>
#include <AssetClient.h>
#include <AssetRequest.h>
#include <AssetUpload.h>
#include <MappingRequest.h>
#include <NetworkAccessManager.h>
#include <NetworkingConstants.h>
#include <NodeList.h>
#include <RenderableModelEntityItem.h>
#include <ShapeInfo.h>
#include <hfm/CollisionFile.h>
#include <model-networking/CollisionBake.h>
#include <model-networking/ModelCache.h>

#include "Editor.h"
#include "EditorCreate.h"
#include "ui/UserFiles.h"
#include "../InterfaceLogging.h"

namespace {
    const QString COLLISION_FOLDER = "/collision";
    const QString COLLISION_MIME_TYPE = "application/octet-stream";
    const QString WORLD_FILES_SCHEME = "atp:";
    const QString SAVED_TO_MY_FILES = "Saved to My Files.";
    const int LOAD_WAIT_MSECS = 500;   // a bake waits for its model this long at a time,
    const int MAX_LOAD_WAITS = 120;    // so many times (a minute), then says so
    // a file's source extents against the shown model's, in the model's own units: the same model gives them bit for
    // bit, so this much allows only for a model exported again with rounding
    const float SAME_EXTENTS_WITHIN = 0.001f;
    const int MAX_WORLD_ASKS = 4;                    // world's-files headers asked for at a time
    const qint64 WORLD_ASK_AGAIN_MSECS = 10 * 1000;  // a world's-files header not read is asked for this often at most
    const qint64 GONE_ASK_AGAIN_MSECS = 30 * 1000;   // a file that answered "private or gone" is asked for this often

    EntityItemPointer findEntity(const QUuid& entityID) {
        auto entityTreeRenderer = DependencyManager::get<EntityTreeRenderer>();
        auto tree = entityTreeRenderer ? entityTreeRenderer->getTree() : nullptr;
        return tree ? tree->findEntityByID(entityID) : nullptr;
    }

    // where the world's server reads a collision file from: the world's own files and Darkride's own content hosts
    bool readByTheWorld(const QUrl& address) {
        return address.scheme() == URL_SCHEME_ATP || NetworkingConstants::isOurContentHost(address);
    }

    // the Model entity whose shape the server would read a collision file for
    std::shared_ptr<ModelEntityItem> meshModel(const EntityItemPointer& entity) {
        auto model = std::dynamic_pointer_cast<ModelEntityItem>(entity);
        if (!model || model->getShapeType() != SHAPE_TYPE_STATIC_MESH || model->getDynamic()) {
            return nullptr;
        }
        return model;
    }

    // the entity's model as the app has it loaded, or null: only the model the entity names now (just after its
    // address changes, the one shown is still the earlier model)
    HFMModel::ConstPointer loadedModel(const QUuid& entityID, const QString& modelURL) {
        auto entityTreeRenderer = DependencyManager::get<EntityTreeRenderer>();
        auto renderer = entityTreeRenderer ? std::dynamic_pointer_cast<render::entities::ModelEntityRenderer>(
            entityTreeRenderer->renderableForEntityId(entityID)) : nullptr;
        ModelPointer model = renderer ? renderer->getModelForBake() : nullptr;
        if (!model || !model->isLoaded() || !model->getNetworkModel() || model->getURL() != QUrl(modelURL)) {
            return nullptr;
        }
        return model->getNetworkModel()->getConstHFMModelPointer();
    }
}

CollisionBaker::CollisionBaker() {
    connect(&DependencyManager::get<NodeList>()->getDomainHandler(), &DomainHandler::domainURLChanged, this,
            [this](QUrl) { forgetWorldFiles(); });
}

bool CollisionBaker::isQueued(const QUuid& entityID) const {
    return std::find(_pending.begin(), _pending.end(), entityID) != _pending.end();
}

CollisionBaker::State CollisionBaker::state(const QUuid& entityID) const {
    auto model = meshModel(findEntity(entityID));
    if (!model) {
        return State::NotApplicable;
    }
    if ((_job && _job->id == entityID) || isQueued(entityID)) {
        return State::Working;
    }
    const QString fileURL = model->getCompoundShapeURL();
    if (!hfm::collisionfile::isFileName(QUrl(fileURL).path())) {
        return State::NotYet;
    }
    if (!readByTheWorld(QUrl(fileURL))) {
        return State::Elsewhere;
    }
    if (_gone.contains(fileURL)) {
        return State::Gone;
    }
    auto compared = _compared.constFind(entityID);
    if (compared != _compared.constEnd() && compared->fileURL == fileURL && compared->modelURL == model->getModelURL()
            && compared->changed) {
        return State::Changed;
    }
    // the file says which of the two models it was made from: held against the Collision Model the entity names
    auto header = _headers.constFind(fileURL);
    if (header != _headers.constEnd()) {
        const bool named = !collisionModelIn(entityID, model->getUserData()).isEmpty();
        const bool fromOne = collisionbake::isFromCollisionModel(header->bakeVersion);
        if (fromOne != named) {
            return fromOne ? State::Custom : State::Changed;
        }
    }
    return State::Driveable;
}

const hfm::collisionfile::Header* CollisionBaker::headerOf(const QUuid& entityID) const {
    auto model = meshModel(findEntity(entityID));
    auto header = model ? _headers.constFind(model->getCompoundShapeURL()) : _headers.constEnd();
    return header == _headers.constEnd() ? nullptr : &header.value();
}

QString CollisionBaker::collisionModelAddress(const QUuid& entityID) const {
    auto model = std::dynamic_pointer_cast<ModelEntityItem>(findEntity(entityID));
    return model ? collisionModelIn(entityID, model->getUserData()) : QString();
}

QString CollisionBaker::collisionModelIn(const QUuid& entityID, const QString& userData) const {
    if (userData.isEmpty()) {
        return QString();
    }
    auto known = _named.constFind(entityID);
    if (known != _named.constEnd() && known->userData == userData) {
        return known->address;
    }
    const int MAX_REMEMBERED = 4096;    // entities long gone are let go with the rest
    if (_named.size() >= MAX_REMEMBERED) {
        _named.clear();
    }
    const QString address = collisionrules::collisionModelOf(userData);
    _named.insert(entityID, NamedCollisionModel { userData, address });
    return address;
}

bool CollisionBaker::fromCollisionModel(const QUuid& entityID) const {
    auto header = headerOf(entityID);
    return header && collisionbake::isFromCollisionModel(header->bakeVersion) && !collisionModelAddress(entityID).isEmpty();
}

bool CollisionBaker::replacesCustomShape(const QUuid& entityID) const {
    auto header = headerOf(entityID);
    return header && collisionbake::isFromCollisionModel(header->bakeVersion) && collisionModelAddress(entityID).isEmpty();
}

bool CollisionBaker::collisionModelWaits(const QUuid& entityID) const {
    auto header = headerOf(entityID);
    return header && !collisionbake::isFromCollisionModel(header->bakeVersion) && !collisionModelAddress(entityID).isEmpty();
}

float CollisionBaker::simplifiedWithin(const QUuid& entityID) const {
    auto model = meshModel(findEntity(entityID));
    auto header = model ? _headers.constFind(model->getCompoundShapeURL()) : _headers.constEnd();
    if (header == _headers.constEnd() || header->simplifyError <= 0.0f) {
        return 0.0f;
    }
    const glm::vec3 size = model->getScaledDimensions();
    return header->simplifyError * glm::max(size.x, glm::max(size.y, size.z));
}

void CollisionBaker::look(const QUuid& entityID) {
    auto model = meshModel(findEntity(entityID));
    const QString fileURL = model ? model->getCompoundShapeURL() : QString();
    if (!model || !hfm::collisionfile::isFileName(QUrl(fileURL).path())) {
        _compared.remove(entityID);
        return;
    }
    auto header = _headers.constFind(fileURL);
    if (header == _headers.constEnd() || _gone.contains(fileURL)) {
        askHeader(fileURL);
    }
    if (header == _headers.constEnd()) {
        return;
    }
    const QString modelURL = model->getModelURL();
    auto compared = _compared.constFind(entityID);
    if (compared != _compared.constEnd() && compared->fileURL == fileURL && compared->modelURL == modelURL) {
        return;
    }
    HFMModel::ConstPointer shown = loadedModel(entityID, modelURL);
    if (!shown || _comparing.contains(entityID)) {
        return;   // not loaded yet, or being compared: looked at again
    }
    // the model's extents on a worker (a model without stored extents is walked whole); it holds the model by its
    // shared pointer and only reads it
    _comparing.insert(entityID);
    const hfm::collisionfile::Header made = *header;
    QPointer<CollisionBaker> self(this);
    QtConcurrent::run([self, entityID, shown, made, fileURL, modelURL]() {
        glm::vec3 minimum, maximum;
        const bool measured = collisionbake::sourceExtents(*shown, minimum, maximum);
        Compared result { fileURL, modelURL, false };
        // the bake's version without the bit that says which model the file was made from
        result.changed = measured && (collisionbake::versionOf(made.bakeVersion) < collisionbake::BAKE_VERSION
            || glm::any(glm::greaterThan(glm::abs(minimum - made.sourceMinimum), glm::vec3(SAME_EXTENTS_WITHIN)))
            || glm::any(glm::greaterThan(glm::abs(maximum - made.sourceMaximum), glm::vec3(SAME_EXTENTS_WITHIN))));
        if (self) {
            QMetaObject::invokeMethod(self.data(), [self, entityID, result]() {
                if (self) {
                    self->_comparing.remove(entityID);
                    self->_compared.insert(entityID, result);
                    if (result.changed) {
                        emit self->changed(entityID);
                    }
                }
            }, Qt::QueuedConnection);
        }
    });
}

void CollisionBaker::askHeader(const QString& url) {
    const QUrl address(url);
    // Darkride's own content hosts, and the world's own files (its asset server): nothing else is asked
    const bool inWorldFiles = address.scheme() == URL_SCHEME_ATP;
    if (_headersAsked.contains(url) || (!inWorldFiles && !NetworkingConstants::isOurContentHost(address))) {
        return;
    }
    auto gone = _gone.constFind(url);
    if (gone != _gone.constEnd() && QDateTime::currentMSecsSinceEpoch() - gone.value() < GONE_ASK_AGAIN_MSECS) {
        return;
    }
    if (inWorldFiles) {
        askWorldHeader(url);
        return;
    }
    _headersAsked.insert(url);
    collisionfetch::header(NetworkAccessManager::getInstance(), address, NetworkingConstants::isOurContentHost, this,
            [this, url](const collisionfetch::Fetched& fetched) {
        _headersAsked.remove(url);   // a file not read is asked for again at a later look
        if (collisionfetch::saysPrivateOrGone(fetched.httpStatus)) {
            // its owner made it private or deleted it. Only these answers say so: no network or a host in trouble
            // leaves the line as it was.
            headerGone(url);
            return;
        }
        headerRead(url, fetched.bytes);
    });
}

// A file in the world's own files: its path's entry in the asset server's map, then the file's first HEADER_BYTES and
// no more. Two small requests, once for each file; a world whose asset server doesn't answer is asked again no
// sooner than WORLD_ASK_AGAIN_MSECS later, however often the Inspector looks. At most MAX_WORLD_ASKS files are asked
// at a time, the rest in their turn: a few hundred Models selected together never stand in front of what the world
// is loading through the same server.
void CollisionBaker::askWorldHeader(const QString& url) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto tried = _worldAsked.constFind(url);
    if (tried != _worldAsked.constEnd() && now - tried.value() < WORLD_ASK_AGAIN_MSECS) {
        return;
    }
    const int MAX_REMEMBERED = 4096;    // as _named: files long gone are let go with the rest
    if (_worldAsked.size() >= MAX_REMEMBERED) {
        _worldAsked.clear();
    }
    _worldAsked.insert(url, now);
    _headersAsked.insert(url);
    _worldWaiting << url;
    askNextWorldHeader();
}

void CollisionBaker::askNextWorldHeader() {
    while (_worldAsking < MAX_WORLD_ASKS && !_worldWaiting.isEmpty()) {
        const QString url = _worldWaiting.takeFirst();
        auto assets = DependencyManager::get<AssetClient>();
        auto mapping = assets ? assets->createGetMappingRequest(QUrl(url).path()) : nullptr;
        if (!mapping) {
            _headersAsked.remove(url);
            continue;
        }
        ++_worldAsking;
        const int world = _world;
        connect(mapping, &GetMappingRequest::finished, this, [this, url, world](GetMappingRequest* mapping) {
            mapping->deleteLater();
            auto assets = DependencyManager::get<AssetClient>();
            auto read = mapping->getError() == MappingRequest::NoError && assets
                ? assets->createRequest(mapping->getHash(), ByteRange { 0, (int64_t)hfm::collisionfile::HEADER_BYTES })
                : nullptr;
            if (!read) {
                // taken out of the world's files: only that answer says so
                worldHeaderAnswered(url, world, mapping->getError() == MappingRequest::NotFound, QByteArray());
                return;
            }
            auto ended = std::make_shared<bool>(false);     // one ending for each read, whichever report comes first
            connect(read, &AssetRequest::finished, this, [this, url, world, ended](AssetRequest* read) {
                read->deleteLater();
                if (!*ended) {
                    *ended = true;
                    worldHeaderAnswered(url, world, read->getError() == AssetRequest::NotFound,
                                        read->getError() == AssetRequest::NoError ? read->getData() : QByteArray());
                }
            });
            // an answer longer than what was asked is given up
            connect(read, &AssetRequest::progress, this, [this, url, world, ended, read](qint64 received, qint64 total) {
                if (!*ended && qMax(received, total) > (qint64)hfm::collisionfile::HEADER_BYTES) {
                    *ended = true;
                    read->disconnect(this);
                    read->deleteLater();
                    worldHeaderAnswered(url, world, false, QByteArray());
                }
            });
            read->start();
        });
        mapping->start();
    }
}

// the end of one file's asking, however it ended: its place goes to the next that waits. world: the world it was
// asked of; an answer that comes after a move to another world says nothing of this one's files.
void CollisionBaker::worldHeaderAnswered(const QString& url, int world, bool gone, const QByteArray& bytes) {
    --_worldAsking;
    if (world == _world) {
        _headersAsked.remove(url);   // a file not read is asked for again at a later look
        if (gone) {
            headerGone(url);
        } else if (!bytes.isEmpty()) {
            headerRead(url, bytes);
        }
    }
    askNextWorldHeader();
}

// Another world: its files are its own, so what was learnt of the last world's files under the same addresses is let go.
void CollisionBaker::forgetWorldFiles() {
    ++_world;
    auto inWorldFiles = [](const QString& url) { return url.startsWith(WORLD_FILES_SCHEME, Qt::CaseInsensitive); };
    for (auto it = _headers.begin(); it != _headers.end();) {
        it = inWorldFiles(it.key()) ? _headers.erase(it) : std::next(it);
    }
    for (auto it = _gone.begin(); it != _gone.end();) {
        it = inWorldFiles(it.key()) ? _gone.erase(it) : std::next(it);
    }
    for (auto it = _headersAsked.begin(); it != _headersAsked.end();) {
        it = inWorldFiles(*it) ? _headersAsked.erase(it) : std::next(it);
    }
    _worldAsked.clear();
    _worldWaiting.clear();
    _compared.clear();      // compared against those headers: looked at again
}

void CollisionBaker::headerGone(const QString& url) {
    const bool news = !_gone.contains(url);
    _gone.insert(url, QDateTime::currentMSecsSinceEpoch());
    if (news) {
        emit changed(QUuid());
    }
}

void CollisionBaker::headerRead(const QString& url, const QByteArray& bytes) {
    hfm::collisionfile::Header header;
    if (hfm::collisionfile::readHeader(bytes, header) != hfm::collisionfile::ReadResult::Ok) {
        return;
    }
    _gone.remove(url);
    _headersAsked.insert(url);   // read: kept for good
    _headers.insert(url, header);
    emit changed(QUuid());   // any line may read differently now
}

QString CollisionBaker::modelAddress(const QUuid& entityID) const {
    auto model = std::dynamic_pointer_cast<ModelEntityItem>(findEntity(entityID));
    return model ? model->getModelURL() : QString();
}

QString CollisionBaker::refusal(const QUuid& entityID) const {
    EntityItemPointer entity = findEntity(entityID);
    if (!entity) {
        return "it isn't in this world any more";
    }
    auto model = std::dynamic_pointer_cast<ModelEntityItem>(entity);
    if (!model) {
        return "only a Model can be made drivable";
    }
    if (model->getShapeType() != SHAPE_TYPE_STATIC_MESH || model->getDynamic()) {
        return "its collision shape must be the exact one, and not dynamic";
    }
    // the file is the model at rest: an animated model would be driven on where it no longer is
    if (model->hasAnimation() || !model->getAnimationURL().isEmpty()) {
        return "it has an animation";
    }
    if (model->getLocked()) {
        return "it's locked";
    }
    auto entities = DependencyManager::get<EntityScriptingInterface>();
    if (!entities->canRez() && !entities->canRezTmp()) {
        return "you can't build in this world";
    }
    if (model->getModelURL().isEmpty()) {
        return "it has no model";
    }
    // the file goes to the builder's My Files, or signed out to the world's own files where the world lets them write
    if (!UserFiles::isLoggedIn() && !canWriteWorldFiles()) {
        return "Sign in to make this drivable";
    }
    return QString();
}

QList<QUuid> CollisionBaker::wanting(const QList<QUuid>& among) const {
    QList<QUuid> candidates = among;
    const bool chosen = !among.isEmpty();
    if (candidates.isEmpty()) {
        auto entityTreeRenderer = DependencyManager::get<EntityTreeRenderer>();
        auto tree = entityTreeRenderer ? entityTreeRenderer->getTree() : nullptr;
        if (tree) {
            tree->recurseTreeWithOperation([&](const OctreeElementPointer& element, void*) {
                std::static_pointer_cast<EntityTreeElement>(element)->forEachEntity([&](EntityItemPointer entity) {
                    if (entity && entity->isDomainEntity() && meshModel(entity)) {
                        candidates << entity->getID();
                    }
                });
                return true;
            });
        }
    }
    // the rule itself is collisionrules::pressTakes
    QList<State> states;
    QList<bool> refused;
    for (const QUuid& id : candidates) {
        const State now = state(id);
        states << now;
        // only asked of those the rule could take
        refused << (now == State::NotApplicable || now == State::Working || (now == State::Driveable && !chosen)
                    || !refusal(id).isEmpty());
    }
    QList<QUuid> wanting;
    for (int place : collisionrules::pressTakes(states, refused, chosen)) {
        wanting << candidates[place];
    }
    return wanting;
}

bool CollisionBaker::canWriteWorldFiles() {
    return DependencyManager::get<NodeList>()->getThisNodeCanWriteAssets();
}

collisionrules::Where CollisionBaker::where(const QUuid& entityID) const {
    auto model = meshModel(findEntity(entityID));
    const QUrl address(model ? model->getCompoundShapeURL() : QString());
    if (!model || !hfm::collisionfile::isFileName(address.path())) {
        return collisionrules::Where::Unknown;
    }
    return address.scheme() == URL_SCHEME_ATP ? collisionrules::Where::WorldFiles
        : NetworkingConstants::isOurContentHost(address) ? collisionrules::Where::MyFiles : collisionrules::Where::Unknown;
}

void CollisionBaker::bake(const QUuid& entityID, const QString& modelAddress, const QString& collisionModelAddress,
                          bool toWorldFiles) {
    if ((_job && _job->id == entityID) || isQueued(entityID)) {
        return;
    }
    // asked for the world's own files, it goes there or nowhere: the right lost meanwhile, the save fails
    _asked.insert(entityID, Asked { modelAddress, collisionModelAddress, toWorldFiles });
    if (_job) {
        _pending.push_back(entityID);
        emit changed(entityID);
        return;
    }
    start(entityID);
}

void CollisionBaker::start(const QUuid& entityID) {
    _job = std::make_unique<Job>();
    _job->id = entityID;
    _job->asked = _asked.take(entityID);
    _job->toWorldFiles = _job->asked.toWorldFiles;
    _job->clock.start();
    emit changed(entityID);
    begin();
}

void CollisionBaker::begin() {
    const QUuid entityID = _job->id;
    QString why = refusal(entityID);
    if (!why.isEmpty()) {
        finish(false, collisionrules::refused(why));
        return;
    }
    _job->modelURL = std::dynamic_pointer_cast<ModelEntityItem>(findEntity(entityID))->getModelURL();
    // only the two sources the builder's press was judged for (also on every wait for a model to load)
    if (_job->modelURL != _job->asked.modelAddress) {
        finish(false, "The model changed while its shape was being made. Try again.");
        return;
    }
    if (collisionModelAddress(entityID) != _job->asked.collisionModelAddress) {
        finish(false, "Its Collision Model changed while its shape was being made. Try again.");
        return;
    }
    HFMModel::ConstPointer model = loadedModel(entityID, _job->modelURL);
    if (!model) {
        waitForModel("Its model hasn't loaded yet.");
        return;
    }
    // A Collision Model, when the entity names one: loaded as any model is and held here; the model shown is needed
    // too, for the space the file is made in. One named after the bake began starts the wait over.
    const QString collisionModelURL = collisionModelAddress(entityID);
    if (collisionModelURL != _job->collisionModelURL) {
        _job->collisionModelURL = collisionModelURL;
        _job->collisionModel.reset();
    }
    HFMModel::ConstPointer collisionModel;
    if (!collisionModelURL.isEmpty()) {
        const QUrl address(collisionModelURL);
        if (!_job->collisionModel && address.isValid() && !address.scheme().isEmpty()) {
            _job->collisionModel = DependencyManager::get<ModelCache>()->getModelResource(address);
        }
        if (!_job->collisionModel || _job->collisionModel->isFailed()) {
            const QString reason = _job->collisionModel ? _job->collisionModel->getFailureReason() : QString();
            finish(false, reason.isEmpty() ? QString("Couldn't load its Collision Model.")
                                           : "Couldn't load its Collision Model: " + reason);
            return;
        }
        if (!_job->collisionModel->isLoaded() || !_job->collisionModel->isHFMModelLoaded()) {
            waitForModel("Its Collision Model hasn't loaded yet.");
            return;
        }
        collisionModel = _job->collisionModel->getConstHFMModelPointer();
    }

    // how far a simplified shape may lie from the model's own, as a share of the model's largest side: the bake's own
    // limit, or tighter for a large entity, so a long road is held to centimetres
    const glm::vec3 size = findEntity(entityID)->getScaledDimensions();
    const float largest = glm::max(size.x, glm::max(size.y, size.z));
    const float maxSimplifyError = collisionbake::simplifyErrorForSize(largest);

    // the worker holds the models by their shared pointers and only reads them
    QPointer<CollisionBaker> self(this);
    QtConcurrent::run([self, entityID, model, collisionModel, maxSimplifyError]() {
        Baked baked;
        hfm::CollisionMesh mesh;
        bool isMade = false;
        if (collisionModel) {
            // the Collision Model's triangles, where they were made against the model shown
            glm::vec3 minimum, maximum;
            if (collisionbake::sourceExtents(*model, minimum, maximum)) {
                isMade = collisionbake::bakeCollisionModel(*collisionModel, minimum, maximum, mesh, baked.error, maxSimplifyError);
            } else {
                baked.error = "The model has no mesh.";
            }
        } else {
            isMade = collisionbake::bake(*model, mesh, baked.error, maxSimplifyError);
        }
        if (isMade) {
            hfm::collisionfile::ReadResult result = hfm::collisionfile::ReadResult::Ok;
            baked.bytes = hfm::collisionfile::write(mesh, &result);
            baked.triangles = (int)mesh.numTriangles();
            if (baked.bytes.isEmpty()) {
                baked.error = mesh.numTriangles() > hfm::collisionfile::MAX_TRIANGLES
                    ? QString(collisionbake::TOO_DETAILED)
                    : QString("Couldn't make its collision file: %1.").arg(hfm::collisionfile::describe(result));
            }
        } else if (baked.error.isEmpty()) {
            baked.error = "Couldn't make its collision file.";
        }
        if (self) {
            QMetaObject::invokeMethod(self.data(), [self, entityID, baked]() {
                if (self) {
                    self->made(entityID, baked);
                }
            }, Qt::QueuedConnection);
        }
    });
}

bool CollisionBaker::waitForModel(const QString& wordsAtTheEnd) {
    if (_job->waits >= MAX_LOAD_WAITS) {
        finish(false, wordsAtTheEnd);
        return false;
    }
    _job->waits++;
    const QUuid entityID = _job->id;
    QTimer::singleShot(LOAD_WAIT_MSECS, this, [this, entityID] {
        if (_job && _job->id == entityID) {
            begin();
        }
    });
    return true;
}

void CollisionBaker::made(const QUuid& entityID, const Baked& baked) {
    if (!_job || _job->id != entityID) {
        return;
    }
    if (baked.bytes.isEmpty()) {
        finish(false, baked.error);
        return;
    }
    qCDebug(interfaceapp) << "collision file made for" << entityID << ":" << baked.triangles << "triangles,"
                          << baked.bytes.size() << "bytes, in" << _job->clock.elapsed() << "ms";
    const QString fileName = hfm::collisionfile::fileName(baked.bytes);
    // what the file says it was made from, kept for the moment it is recorded: its line needs no read of it then
    _job->hasHeader = hfm::collisionfile::readHeader(baked.bytes.left((int)hfm::collisionfile::HEADER_BYTES), _job->header)
        == hfm::collisionfile::ReadResult::Ok;
    if (UserFiles::isLoggedIn() && !_job->toWorldFiles) {
        upload(baked.bytes, fileName);
    } else {
        uploadToWorld(baked.bytes, fileName);
    }
}

void CollisionBaker::uploadToWorld(const QByteArray& bytes, const QString& fileName) {
    // signed out: the world's own files (its asset server), which the world's server reads with no sign-in. The file
    // is stored by the asset server's own hash and given the path that names its content.
    const QUuid entityID = _job->id;
    const QString path = COLLISION_FOLDER + "/" + fileName;
    auto upload = DependencyManager::get<AssetClient>()->createUpload(bytes);
    connect(upload, &AssetUpload::finished, this, [this, entityID, path](AssetUpload* upload, const QString& hash) {
        upload->deleteLater();
        if (!_job || _job->id != entityID) {
            return;
        }
        if (upload->getError() != AssetUpload::NoError || hash.isEmpty()) {
            qCWarning(interfaceapp) << "collision file: the world's files refused it" << upload->getErrorString();
            finish(false, "Couldn't save it to this world's files: " + upload->getErrorString());
            return;
        }
        auto request = DependencyManager::get<AssetClient>()->createSetMappingRequest(path, hash);
        connect(request, &SetMappingRequest::finished, this, [this, entityID, path](SetMappingRequest* request) {
            request->deleteLater();
            if (!_job || _job->id != entityID) {
                return;
            }
            if (request->getError() != MappingRequest::NoError) {
                qCWarning(interfaceapp) << "collision file: its path in the world's files failed" << request->getErrorString();
                finish(false, "Couldn't save it to this world's files: " + request->getErrorString());
                return;
            }
            record(WORLD_FILES_SCHEME + path, "Saved to this world's files.");
        });
        request->start();
    });
    upload->start();
}

void CollisionBaker::upload(const QByteArray& bytes, const QString& fileName) {
    auto uploader = new EditorUpload(this);
    connect(uploader, &EditorUpload::progress, this, [this](qint64 sent, qint64 total) {
        if (_job && total > 0) {
            _job->percent = (int)qBound(qint64(0), sent * 100 / total, qint64(100));   // one type: Qt 6 has two mixed forms
            emit changed(_job->id);
        }
    });
    connect(uploader, &EditorUpload::finished, this, [this, uploader](const QString& url) {
        uploader->deleteLater();
        if (_job) {
            checkReach(url);
        }
    });
    connect(uploader, &EditorUpload::failed, this, [this, uploader](const QString& error) {
        uploader->deleteLater();
        if (_job) {
            finish(false, "Couldn't save it to My Files: " + error);
        }
    });
    // the world's server reads the file with no sign-in: public, also over a file of this name made private before
    // (the builder's own press asks for it). checkReach() proves it afterwards either way.
    uploader->setMakePublic(true);
    QString error;
    if (!uploader->startData(bytes, fileName, COLLISION_FOLDER, COLLISION_MIME_TYPE, error)) {
        uploader->deleteLater();
        finish(false, "Couldn't save it to My Files: " + error);
    }
}

void CollisionBaker::checkReach(const QString& url) {
    // the world's physics server fetches the file with no sign-in: the address is recorded only if a fetch made the
    // same way gives back the file it names (CollisionFetch.h)
    const QUrl address(url);
    const QUuid entityID = _job->id;
    QPointer<CollisionBaker> self(this);
    auto answer = [self, url, entityID](const collisionfetch::Fetched& fetched, bool bytesMatchName) {
        if (!self || !self->_job || self->_job->id != entityID) {
            return;
        }
        const QString words = collisionfetch::problem(fetched, bytesMatchName);
        if (!words.isEmpty()) {
            qCWarning(interfaceapp) << "collision file not readable signed out:" << url << "status" << fetched.httpStatus
                                    << fetched.error << fetched.bytes.size() << "bytes";
            self->finish(false, words);
            return;
        }
        self->record(url, SAVED_TO_MY_FILES);
    };
    collisionfetch::signedOut(NetworkAccessManager::getInstance(), address, NetworkingConstants::isOurContentHost, this,
            [self, address, answer](const collisionfetch::Fetched& fetched) {
        if (!collisionfetch::gaveFile(fetched)) {
            answer(fetched, false);
            return;
        }
        // the hash of the whole file on a worker
        const QString path = address.path();
        QtConcurrent::run([self, fetched, path, answer]() {
            const bool matches = hfm::collisionfile::matchesName(fetched.bytes, path);
            if (self) {
                QMetaObject::invokeMethod(self.data(), [fetched, matches, answer]() { answer(fetched, matches); },
                                          Qt::QueuedConnection);
            }
        });
    });
}

void CollisionBaker::record(const QString& url, const QString& saved) {
    // the entity as it is now: the file is recorded only for the model it was made from, on a shape that reads it
    auto model = meshModel(findEntity(_job->id));
    if (!model) {
        finish(false, "Its collision shape changed while this was made.");
        return;
    }
    if (model->getModelURL() != _job->modelURL) {
        finish(false, "The model changed while its shape was being made. Try again.");
        return;
    }
    if (collisionrules::collisionModelOf(model->getUserData()) != _job->collisionModelURL) {
        finish(false, "Its Collision Model changed while its shape was being made. Try again.");
        return;
    }
    // the address must name the content and carry nothing after its path: the server checks the same
    const QUrl address(url);
    if (!hfm::collisionfile::isFileName(address.path()) || address.hasQuery() || address.hasFragment()) {
        finish(false, "Saved, but under a name the world can't read.");
        return;
    }
    _gone.remove(url);   // just read signed out
    if (_job->hasHeader) {
        _headers.insert(url, _job->header);     // the file's own, as made a moment ago
        _headersAsked.insert(url);
    }
    if (model->getCompoundShapeURL() != url) {
        EntityItemProperties before;
        before.setCompoundShapeURL(model->getCompoundShapeURL());
        EntityItemProperties after;
        after.setCompoundShapeURL(url);
        DependencyManager::get<Editor>()->undoStack().pushPropertyEdit("Make Drivable", { _job->id }, { before }, { after }, false);
    }
    finish(true, saved);
}

void CollisionBaker::finish(bool ok, const QString& said) {
    const QString words = collisionrules::sentence(said);
    QUuid id = _job ? _job->id : QUuid();
    qint64 took = _job ? _job->clock.elapsed() : 0;
    _job.reset();
    if (ok) {
        qCDebug(interfaceapp) << "collision bake done" << id << "in" << took << "ms";
    } else {
        qCWarning(interfaceapp) << "collision bake failed" << id << words;
    }
    emit finished(id, ok, words);
    emit changed(id);
    if (!_pending.empty()) {
        QUuid next = _pending.front();
        _pending.erase(_pending.begin());
        start(next);
    }
}
