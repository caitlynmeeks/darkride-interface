//
//  ServerModelEntityItem.h
//  assignment-client/src/physics
//
//  A Model entity on the physics server. A collidable model whose collision shape is a static mesh (a road, a wall or
//  a building made from a model) gets its body here from the model's collision file (hfm/CollisionFile.h), which the
//  builder's app made and the entity names in compoundShapeURL. The server never opens the model itself. The file is
//  fetched, checked and read away from the server's step; the step only takes the finished shape. A model with no
//  collision file has no body here, and any other model is as the plain ModelEntityItem.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
// FROZEN: DARKRIDE VEHICLE PATH. DO NOT EDIT WITHOUT THE MASTER PLAN (see the note in PhysicsServer.cpp).
//

#ifndef hifi_ServerModelEntityItem_h
#define hifi_ServerModelEntityItem_h

#include <memory>

#include <ModelEntityItem.h>

class ResourceRequest;
namespace hfm {
    struct CollisionMesh;
}

class ServerModelEntityItem : public ModelEntityItem {
public:
    static EntityItemPointer factory(const EntityItemID& entityID, const EntityItemProperties& properties);
    ServerModelEntityItem(const EntityItemID& entityItemID);
    ~ServerModelEntityItem();

    bool shouldBePhysical() const override;
    bool isReadyToComputeShape() const override;
    void computeShapeInfo(ShapeInfo& info) override;

    // Starts the fetch and the build when the entity names another file or has another size, and takes a finished
    // shape; nothing when the shape is current. Called from the server's step, once a second.
    void update();

    // true while this model's static mesh is still on its way (fetching, reading or waiting for the same file's build)
    bool isShapePending() const;

    // the most triangles the collision meshes built on this server may hold: every distinct file at every distinct
    // size counts, since each is a mesh of its own
    static const size_t MAX_TOTAL_TRIANGLES;
    // the most collision files fetched at once
    static const int MAX_FETCHES;
    static size_t getTotalTriangles();

private:
    bool wantsCollisionFile() const;
    void fetch(const QString& url, const QString& hash, const QString& key, const glm::vec3& dimensions);
    void dropRequest();
    void takeShape(const QString& key, std::shared_ptr<const ShapeInfo> shape, std::shared_ptr<const hfm::CollisionMesh> mesh);
    void fail(const QString& key, quint64 retryAfter, bool serverLate = false);

    // What update() last looked at: while the address and the size are these, the hash and the key made from them
    // stand, and nothing is parsed or formatted again.
    bool _seen { false };
    bool _seenWanted { false };
    QString _seenAddress;
    glm::vec3 _seenDimensions { 0.0f };
    QString _seenHash;
    QString _seenKey;

    QString _builtKey;      // the collision file and the size the current state was made for
    bool _built { false };  // that state is final (a shape, or none) until the entity changes or the retry time comes
    quint64 _retryTime { 0 };
    bool _serverLate { false };   // the file's server did not answer the last ask: the start's wait goes on for the next
    ResourceRequest* _request { nullptr };
    QString _requestKey;
    QString _requestHash;
    bool _working { false };    // the fetched file is being checked and read on a worker
    uint64_t _fetchSerial { 0 };

    std::shared_ptr<const ShapeInfo> _shape;    // shared by every model of the same collision file and size
    // the file as read, kept while this model uses it: every model naming the same file shares it, so the file is
    // fetched and read once and its triangles count once
    std::shared_ptr<const hfm::CollisionMesh> _mesh;
};

#endif // hifi_ServerModelEntityItem_h
