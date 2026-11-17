//
//  WorldListOwners.h
//  libraries/script-engine/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_WorldListOwners_h
#define hifi_WorldListOwners_h

#include <QtCore/QHash>
#include <QtCore/QMutex>
#include <QtCore/QString>
#include <QtCore/QStringList>

/// Which world's scripts made each list of an app-wide set of named lists (Selection's lists), so that a world's script
/// sees and touches only the lists it made: any other list reads as absent to it. A caller is a world (its id, as
/// ScriptCaller::world() gives it) or 0: the visitor's own scripts and the app, which see and touch every list.
class WorldListOwners {
public:
    /// Whether this caller may use the list. `exists`: the list is there now; `creating`: the call makes it when it
    /// isn't. A world that makes a list owns it until the world is left.
    bool mayUse(const QString& name, int world, bool exists, bool creating);
    /// Of these names, the ones this caller may see.
    QStringList visible(const QStringList& names, int world) const;
    /// How many of these names this world owns.
    int countOwned(const QStringList& names, int world) const;
    /// The lists this world made, forgotten here (the world was left; the caller removes them).
    QStringList takeWorld(int world);

private:
    mutable QMutex _mutex;
    QHash<QString, int> _owners;    // a list a world made: that world
};

#endif  // hifi_WorldListOwners_h
