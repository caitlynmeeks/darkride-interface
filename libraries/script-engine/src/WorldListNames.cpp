//
//  WorldListNames.cpp
//  libraries/script-engine/src
//
//  Created by scripting on 2026-11-17.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "WorldListNames.h"

namespace {
// a control character a world's script's name is kept behind: the world's namespace starts with it, the world's id and
// it again; a name a world gives always goes after that, so it can't reach another namespace
const QChar MARK(0x1);
}

QString WorldListNames::key(int world, const QString& name) {
    if (world == 0) {
        return name;
    }
    if (world < 0) {
        return QString();
    }
    return MARK + QString::number(world) + MARK + name;
}

int WorldListNames::world(const QString& key, QString* name) {
    if (key.startsWith(MARK)) {
        const int end = key.indexOf(MARK, 1);
        bool ok = false;
        const int world = end > 1 ? key.mid(1, end - 1).toInt(&ok) : 0;
        if (ok && world > 0) {
            if (name) {
                *name = key.mid(end + 1);
            }
            return world;
        }
    }
    if (name) {
        *name = key;
    }
    return 0;
}
