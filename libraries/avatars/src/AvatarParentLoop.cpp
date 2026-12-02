//
//  AvatarParentLoop.cpp
//  libraries/avatars/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "AvatarParentLoop.h"

#include <SharedUtil.h>

namespace avatar_parent_loop {

bool wouldLoop(const QUuid& parentID, const QUuid& myID, const ParentOf& parentOf) {
    QUuid current = parentID;
    for (int step = 0; step < MAX_PARENT_STEPS; ++step) {
        if (current.isNull()) {
            return false;
        }
        if (current == AVATAR_SELF_ID || (!myID.isNull() && current == myID)) {
            return true;
        }
        bool found = false;
        QUuid next = parentOf ? parentOf(current, found) : QUuid();
        if (!found) {
            return false;
        }
        current = next;
    }
    return !current.isNull();
}

bool reachesAny(const QUuid& parentID, const QVector<QUuid>& targets, const ParentOf& parentOf) {
    QUuid current = parentID;
    for (int step = 0; step < MAX_PARENT_STEPS; ++step) {
        if (current.isNull()) {
            return false;
        }
        if (targets.contains(current)) {
            return true;
        }
        bool found = false;
        QUuid next = parentOf ? parentOf(current, found) : QUuid();
        if (!found) {
            return false;
        }
        current = next;
    }
    return !current.isNull();
}

}
