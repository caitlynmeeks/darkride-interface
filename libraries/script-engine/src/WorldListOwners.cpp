//
//  WorldListOwners.cpp
//  libraries/script-engine/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "WorldListOwners.h"

#include <QtCore/QMutexLocker>

bool WorldListOwners::mayUse(const QString& name, int world, bool exists, bool creating) {
    if (world == 0) {
        return true;
    }
    QMutexLocker locker(&_mutex);
    auto owner = _owners.constFind(name);
    if (owner != _owners.constEnd()) {
        return owner.value() == world;
    }
    if (exists) {
        return false;   // the app's or the visitor's list, or a list from before this world
    }
    if (creating) {
        _owners.insert(name, world);
    }
    return true;
}

QStringList WorldListOwners::visible(const QStringList& names, int world) const {
    if (world == 0) {
        return names;
    }
    QMutexLocker locker(&_mutex);
    QStringList own;
    for (const QString& name : names) {
        if (_owners.value(name, 0) == world) {
            own << name;
        }
    }
    return own;
}

int WorldListOwners::countOwned(const QStringList& names, int world) const {
    QMutexLocker locker(&_mutex);
    int count = 0;
    for (const QString& name : names) {
        if (_owners.value(name, 0) == world) {
            ++count;
        }
    }
    return count;
}

QStringList WorldListOwners::takeWorld(int world) {
    QMutexLocker locker(&_mutex);
    QStringList taken;
    for (auto owner = _owners.begin(); owner != _owners.end();) {
        if (owner.value() == world) {
            taken << owner.key();
            owner = _owners.erase(owner);
        } else {
            ++owner;
        }
    }
    return taken;
}
