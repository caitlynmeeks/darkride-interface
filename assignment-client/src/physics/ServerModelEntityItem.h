//
//  ServerModelEntityItem.h
//  assignment-client/src/physics
//
//  A Model entity on the physics server. A collidable model whose collision shape is a static mesh (a road, a wall or
//  a building made from a model) gets that mesh as its body here, built from the model's file, so a vehicle the
//  server moves meets it where the clients see it. The file is fetched, read and turned into points away from the
//  server's step; the step only takes the finished shape. Any other model is as the plain ModelEntityItem.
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

    // the limits a model must keep to get a body here; past them it has none, and the log names it
    static const qint64 MAX_FILE_BYTES;
    static const size_t MAX_TRIANGLES;
    static const size_t MAX_TOTAL_TRIANGLES;
    static size_t getTotalTriangles();

private:
    bool wantsStaticMesh() const;
    void fetch(const QString& url, const QString& key, const glm::vec3& dimensions, const glm::vec3& registrationPoint);
    void dropRequest();
    void takeShape(const QString& key, std::shared_ptr<const ShapeInfo> shape);
    void fail(const QString& key, quint64 retryAfter);

    QString _builtKey;      // the file, the size and the registration point the current state was made for
    bool _built { false };  // that state is final (a shape, or none) until the entity changes or the retry time comes
    quint64 _retryTime { 0 };
    ResourceRequest* _request { nullptr };
    QString _requestKey;
    bool _working { false };    // the fetched file is being read on a worker
    uint64_t _fetchSerial { 0 };

    std::shared_ptr<const ShapeInfo> _shape;    // shared by every model of the same file, size and registration point
};

#endif // hifi_ServerModelEntityItem_h
