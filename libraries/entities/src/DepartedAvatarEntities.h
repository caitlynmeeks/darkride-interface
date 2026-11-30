//
//  DepartedAvatarEntities.h
//  libraries/entities/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The entities removed from this computer's tree with another avatar that left (or went with a lost avatar mixer),
//  held until the simulation reports each one gone. The report names an entity by its owner's session id; when the same
//  person is back by then, that id is a new avatar's, and the report must not take that new avatar's data for it. Any
//  thread may add; the report is read on the main thread.
//

#ifndef hifi_DepartedAvatarEntities_h
#define hifi_DepartedAvatarEntities_h

#include <mutex>
#include <unordered_set>
#include <vector>

#include "EntityItem.h"

class DepartedAvatarEntities {
public:
    void add(const std::vector<EntityItemPointer>& entities) {
        if (entities.empty()) {
            return;
        }
        std::lock_guard<std::mutex> lock(_lock);
        _entities.insert(entities.begin(), entities.end());
    }

    // true when this very entity (not another made later under its id) was removed with its avatar; it is forgotten
    bool take(const EntityItemPointer& entity) {
        std::lock_guard<std::mutex> lock(_lock);
        return _entities.erase(entity) > 0;
    }

    // forgets the ones nothing else holds now: their report will never come
    void forgetUnheld() {
        std::lock_guard<std::mutex> lock(_lock);
        for (auto itr = _entities.begin(); itr != _entities.end();) {
            if (itr->use_count() <= 1) {
                itr = _entities.erase(itr);
            } else {
                ++itr;
            }
        }
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(_lock);
        return _entities.size();
    }

private:
    mutable std::mutex _lock;
    std::unordered_set<EntityItemPointer> _entities;
};

#endif // hifi_DepartedAvatarEntities_h
