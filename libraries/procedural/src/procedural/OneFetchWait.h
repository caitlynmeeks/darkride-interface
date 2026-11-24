//
//  OneFetchWait.h
//  libraries/procedural/src/procedural
//
//  Created by rendering (Darkride) on 2026-11-24.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  One live connection to the end of one fetch (a Resource's finished signal), whatever its owner is asked to wait
//  for and however often. A world can change what an entity fetches as fast as it can edit it, and a fetch can hang:
//  waiting for another fetch first drops the wait on the one before, so the connections an owner has made never
//  pile up on a fetch that does not end (two addresses in turn, the first one's server never answering).
//  Not thread safe: one owner, one thread (disconnecting is safe from any thread, so the destructor is too).
//

#ifndef hifi_procedural_OneFetchWait_h
#define hifi_procedural_OneFetchWait_h

#include <utility>

#include <QtCore/QObject>
#include <QtCore/QSharedPointer>
#include <QtCore/QWeakPointer>

#include <ResourceCache.h>

namespace procedural {

class OneFetchWait {
public:
    OneFetchWait() = default;
    OneFetchWait(const OneFetchWait&) = delete;
    OneFetchWait& operator=(const OneFetchWait&) = delete;
    ~OneFetchWait() { drop(); }

    // Calls whenEnded once the fetch ends, well or badly (on the fetch's thread; the call's context is the fetch).
    // Already waiting for this very fetch: nothing is done and false is returned. Otherwise the wait before, if
    // any, is dropped first, and true is returned. A null fetch only drops.
    template <typename Callable> bool await(const QSharedPointer<Resource>& fetch, Callable&& whenEnded) {
        if (fetch && _awaited.toStrongRef() == fetch && _connection) {
            return false;
        }
        drop();
        if (!fetch) {
            return false;
        }
        _awaited = fetch;
        _connection = QObject::connect(fetch.data(), &Resource::finished, fetch.data(),
                                       [ended = std::forward<Callable>(whenEnded)](bool) { ended(); });
        return true;
    }

    // No wait is left (the fetch itself goes on).
    void drop() {
        if (_connection) {
            QObject::disconnect(_connection);
        }
        _connection = QMetaObject::Connection();
        _awaited.clear();
    }

    bool waiting() const { return static_cast<bool>(_connection) && !_awaited.isNull(); }

private:
    QWeakPointer<Resource> _awaited;
    QMetaObject::Connection _connection;
};

}

#endif
