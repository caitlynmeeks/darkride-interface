//
//  OtherAvatarWornItemsAsIs.cpp
//  tests/worn-items-pass
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  OtherAvatarWornItems.cpp as it is, beside the stand-ins (OtherAvatarStandIn.h), and the stand-in avatar's own parts.
//  It sits outside src/, where each .cpp is a test of its own; CMakeLists.txt adds it to the test.
//

#include "OtherAvatarStandIn.h"

#include "avatar/OtherAvatarWornItems.cpp"

bool OtherAvatar::simulateWornItems() {
    if (!_avatarEntityDataChanged) {
        return false;
    }
    OtherAvatarWornItems::get().intake(*this);
    setAvatarEntityDataChanged(false);
    return true;
}

std::vector<QUuid> OtherAvatar::takeBuilds() {
    std::vector<QUuid> builds;
    builds.swap(_avatarEntityDataHashes.builds);
    return builds;
}

// as OtherAvatar's
void OtherAvatar::onAddAttachedAvatarEntity(const QUuid& id) {
    for (uint32_t i = 0; i < _attachedAvatarEntities.size(); ++i) {
        if (_attachedAvatarEntities[i] == id) {
            return;
        }
    }
    _attachedAvatarEntities.push_back(id);
}

// as OtherAvatar's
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
