//
//  MixerAvatar.h
//  assignment-client/src/avatars
//
//  Created by Simon Walton Feb 2019.
//  Copyright 2019 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

// Avatar class for use within the avatar mixer.

#ifndef hifi_MixerAvatar_h
#define hifi_MixerAvatar_h

#include <AvatarData.h>

class MixerAvatar : public AvatarData {
    Q_OBJECT
public:
    MixerAvatar() { setIsMixerAvatar(true); }

    bool getNeedsHeroCheck() const { return _needsHeroCheck; }
    void setNeedsHeroCheck(bool needsHeroCheck = true) { _needsHeroCheck = needsHeroCheck; }

    bool needsIdentityUpdate() const { return _needsIdentityUpdate; }
    void setNeedsIdentityUpdate(bool value = true) { _needsIdentityUpdate = value; }

    // no parent in the mixer's copy, marked as a change, so every listener's next avatar data says none, also when
    // the parent came in an earlier packet (AvatarMixerClientData::parseData)
    void clearParent() {
        SpatiallyNestable::setParentID(QUuid());
        SpatiallyNestable::setParentJointIndex(INVALID_JOINT_INDEX);
        _parentChanged = usecTimestampNow();
    }

private:
    bool _needsHeroCheck { false };
    bool _needsIdentityUpdate { false };
};

using MixerAvatarSharedPointer = std::shared_ptr<MixerAvatar>;

#endif  // hifi_MixerAvatar_h
