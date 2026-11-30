//
//  OtherAvatarStandIn.h
//  tests/worn-items-pass/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  OtherAvatarWornItems.cpp is compiled into this test as it is (OtherAvatarWornItemsAsIs.cpp). The app's OtherAvatar and the
//  entity renderer are too large for a test, so their headers are found but not read, and these take their place: an
//  avatar that is the library's avatar data with the two things OtherAvatar keeps for its worn items (the built
//  versions' hashes and the attached items, as OtherAvatar keeps them), and the renderer with only its tree. The hashes'
//  map writes down each id it is asked to find for writing: OtherAvatarWornItems asks that once for each item it
//  builds and nowhere else (a row reads the source for it), so the rows see every build, failed ones too.
//

#ifndef hifi_OtherAvatarStandIn_h
#define hifi_OtherAvatarStandIn_h

// the app's headers: found, not read
#define hifi_OtherAvatar_h
#define hifi_EntityTreeRenderer_h

#include <cstdint>
#include <vector>

#include <QtCore/QMap>
#include <QtCore/QUuid>

#include <AvatarData.h>
#include <DependencyManager.h>
#include <EntityTree.h>

class OtherAvatarWornItems;

// the entity renderer: its tree, and how often a pass asked for it
class EntityTreeRenderer : public Dependency {
public:
    EntityTreePointer getTree() {
        ++treeAsked;
        return tree;
    }
    EntityTreePointer tree;
    int treeAsked { 0 };
};

class OtherAvatar : public AvatarData {
public:
    class AvatarEntityDataHash {
    public:
        AvatarEntityDataHash(uint32_t h) : hash(h) {};
        uint32_t hash { 0 };
        bool success { false };
    };
    // the built versions' hashes, as OtherAvatar keeps them; each id found for writing (a build) is written down
    class MapOfAvatarEntityDataHashes : public QMap<QUuid, AvatarEntityDataHash> {
    public:
        using QMap<QUuid, AvatarEntityDataHash>::find;
        iterator find(const QUuid& id) {
            builds.push_back(id);
            return QMap<QUuid, AvatarEntityDataHash>::find(id);
        }
        std::vector<QUuid> builds;
    };

    // as OtherAvatar::handleChangedAvatarEntityData, in each avatar's update after the pass: true when it took an intake
    bool simulateWornItems();

    const MapOfAvatarEntityDataHashes& builtVersions() const { return _avatarEntityDataHashes; }
    // the items built (or tried) since the last call, in order
    std::vector<QUuid> takeBuilds();
    const std::vector<QUuid>& attached() const { return _attachedAvatarEntities; }

protected:
    friend class OtherAvatarWornItems;

    void onAddAttachedAvatarEntity(const QUuid& id);
    void onRemoveAttachedAvatarEntity(const QUuid& id);

    MapOfAvatarEntityDataHashes _avatarEntityDataHashes;
    std::vector<QUuid> _attachedAvatarEntities;
};

#endif // hifi_OtherAvatarStandIn_h
