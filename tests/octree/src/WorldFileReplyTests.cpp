//
//  WorldFileReplyTests.cpp
//  tests/octree/src
//
//  Created by servers on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE or https://opensource.org/licenses/MIT
//

#include "WorldFileReplyTests.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QTemporaryDir>

#include <AddressManager.h>
#include <DependencyManager.h>
#include <EntityItem.h>
#include <EntityTree.h>
#include <Gzip.h>
#include <HifiSockAddr.h>
#include <NodeList.h>
#include <OctreePersistThread.h>
#include <ReceivedMessage.h>
#include <SpatialParentFinder.h>
#include <udt/PacketHeaders.h>

QTEST_GUILESS_MAIN(WorldFileReplyTests)

namespace {

const QUuid KEPT_WORLD_ID("{0b0b0b0b-0000-0000-0000-000000000001}");
const QUuid OTHER_WORLD_ID("{0c0c0c0c-0000-0000-0000-000000000002}");
const QUuid OTHER_ENTITY_ID("{0c0c0c0c-0000-0000-0000-0000000000e1}");

class TreeParentFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestablePointer found = entityTree ? entityTree->findByID(parentID) : SpatiallyNestablePointer();
        success = found != nullptr;
        return found;
    }
};

// the persist thread, with where it sent its world file request set by hand: nothing goes on the network
class AskedPersistThread : public OctreePersistThread {
public:
    using OctreePersistThread::OctreePersistThread;
    void askedAt(const HifiSockAddr& address) { _dataFileRequestedFrom = address; }
    void takeReply(QSharedPointer<ReceivedMessage> message) { handleOctreeDataFileReply(message); }
};

// a world file as the domain server keeps it: gzipped JSON, one box
QByteArray worldFile(const QUuid& worldID, int dataVersion, const QUuid& entityID) {
    QVariantMap position { { "x", 1.0 }, { "y", 2.0 }, { "z", 3.0 } };
    QVariantMap dimensions { { "x", 0.5 }, { "y", 0.5 }, { "z", 0.5 } };
    QVariantMap box { { "id", entityID.toString() }, { "type", "Box" }, { "position", position },
                      { "dimensions", dimensions } };
    QVariantMap map { { "DataVersion", dataVersion },
                      { "Id", worldID.toString() },
                      { "Version", (int)versionForPacketType(PacketType::EntityData) },
                      { "Entities", QVariantList { box } } };
    QByteArray gzipped;
    gzip(QJsonDocument::fromVariant(map).toJson(QJsonDocument::Compact), gzipped);
    return gzipped;
}

// the domain server's reply: "new data follows", then the world file
QSharedPointer<ReceivedMessage> reply(const QByteArray& world, const HifiSockAddr& from) {
    QByteArray payload;
    bool includesNewData = true;
    payload.append(reinterpret_cast<const char*>(&includesNewData), sizeof(includesNewData));
    payload.append(world);
    return QSharedPointer<ReceivedMessage>::create(payload, PacketType::OctreeDataFileReply,
                                                   versionForPacketType(PacketType::OctreeDataFileReply), from);
}

const HifiSockAddr DOMAIN_SERVER(QHostAddress(QHostAddress::LocalHost), 40102);

// an entity server's world folder holding the world it kept, and a persist thread on it with an empty tree
struct Server {
    QTemporaryDir folder;
    QString filename;
    QByteArray keptWorld;
    EntityTreePointer tree;
    std::unique_ptr<AskedPersistThread> persist;

    Server() {
        filename = folder.filePath("models.json.gz");
        keptWorld = worldFile(KEPT_WORLD_ID, 3, QUuid("{0b0b0b0b-0000-0000-0000-0000000000e1}"));
        QFile file(filename);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(keptWorld);
        }
        tree = std::make_shared<EntityTree>();
        tree->createRootElement();
        tree->setIsServer(true);  // as the entity server's own tree
        persist =std::make_unique<AskedPersistThread>(tree, filename);
    }

    QByteArray fileNow() const {
        QFile file(filename);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    QStringList filesNow() const { return QDir(folder.path()).entryList(QDir::Files, QDir::Name); }
};

// a reply that is ignored leaves the world as it was: the file, the folder, the tree, and the first load still to come
void verifyUntouched(const Server& server) {
    QCOMPARE(server.fileNow(), server.keptWorld);
    QCOMPARE(server.filesNow(), QStringList { "models.json.gz" });
    QVERIFY(!server.tree->findEntityByID(OTHER_ENTITY_ID));
    QVERIFY(!server.persist->isInitialLoadComplete());
}

}  // namespace

void WorldFileReplyTests::initTestCase() {
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::EntityServer, INVALID_PORT);
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>();
}

void WorldFileReplyTests::worldFromTheAskedAddressIsTaken() {
    Server server;
    QVERIFY(server.folder.isValid());
    server.persist->askedAt(DOMAIN_SERVER);

    QByteArray otherWorld = worldFile(OTHER_WORLD_ID, 1, OTHER_ENTITY_ID);
    server.persist->takeReply(reply(otherWorld, DOMAIN_SERVER));

    QVERIFY(server.persist->isInitialLoadComplete());
    QCOMPARE(server.fileNow(), otherWorld);
    QVERIFY(server.tree->findEntityByID(OTHER_ENTITY_ID));
    QCOMPARE(server.filesNow().size(), 2);  // the world and the kept world's backup beside it
}

void WorldFileReplyTests::worldFromAnotherAddressIsIgnored() {
    Server server;
    QVERIFY(server.folder.isValid());
    server.persist->askedAt(DOMAIN_SERVER);

    QByteArray otherWorld = worldFile(OTHER_WORLD_ID, 1, OTHER_ENTITY_ID);
    server.persist->takeReply(reply(otherWorld, HifiSockAddr(QHostAddress("192.0.2.7"), 40102)));
    verifyUntouched(server);

    // the domain server's own reply, coming after, is still taken
    QByteArray domainWorld = worldFile(KEPT_WORLD_ID, 4, QUuid("{0b0b0b0b-0000-0000-0000-0000000000e2}"));
    server.persist->takeReply(reply(domainWorld, DOMAIN_SERVER));
    QVERIFY(server.persist->isInitialLoadComplete());
    QCOMPARE(server.fileNow(), domainWorld);
    QVERIFY(!server.tree->findEntityByID(OTHER_ENTITY_ID));
}

void WorldFileReplyTests::worldFromTheAskedHostOnAnotherPortIsIgnored() {
    Server server;
    QVERIFY(server.folder.isValid());
    server.persist->askedAt(DOMAIN_SERVER);

    QByteArray otherWorld = worldFile(OTHER_WORLD_ID, 1, OTHER_ENTITY_ID);
    server.persist->takeReply(reply(otherWorld, HifiSockAddr(QHostAddress(QHostAddress::LocalHost), 40103)));
    verifyUntouched(server);
}

void WorldFileReplyTests::worldBeforeAnyRequestIsIgnored() {
    Server server;
    QVERIFY(server.folder.isValid());

    QByteArray otherWorld = worldFile(OTHER_WORLD_ID, 1, OTHER_ENTITY_ID);
    server.persist->takeReply(reply(otherWorld, DOMAIN_SERVER));
    verifyUntouched(server);
}
