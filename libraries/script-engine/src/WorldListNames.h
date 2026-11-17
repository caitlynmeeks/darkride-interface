//
//  WorldListNames.h
//  libraries/script-engine/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#ifndef hifi_WorldListNames_h
#define hifi_WorldListNames_h

#include <QtCore/QString>

/// The names an app-wide set of named lists (Selection's lists) is kept under: each world's scripts have a namespace of
/// their own, which no name of the app, of the visitor's own scripts or of another world reaches, whoever names a list
/// first. A caller is a world (its id, as ScriptCaller::world() gives it) or 0: the visitor's own scripts and the app.
namespace WorldListNames {

/// The name the caller's list `name` is kept under: as it is for world 0; inside the world's namespace for a world;
/// a null string for a caller whose world isn't known (ScriptCaller::ANY_WORLD), which gets no list.
QString key(int world, const QString& name);

/// The world a kept name belongs to (0: the app's or the visitor's), and the name its scripts know it by.
int world(const QString& key, QString* name = nullptr);

}  // namespace WorldListNames

#endif  // hifi_WorldListNames_h
