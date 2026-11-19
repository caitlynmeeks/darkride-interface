//
//  AvatarActionFarGrab.cpp
//  interface/src/avatar/
//
//  Created by Seth Alves 2017-4-14
//  Copyright 2017 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "AvatarActionFarGrab.h"

#include <ActionDataCheck.h>
#include <ActionDataReader.h>
#include <shared/WireStream.h>

AvatarActionFarGrab::AvatarActionFarGrab(const QUuid& id, EntityItemPointer ownerEntity) :
    ObjectActionTractor(id, ownerEntity) {
    _type = DYNAMIC_TYPE_FAR_GRAB;
#if WANT_DEBUG
    qDebug() << "AvatarActionFarGrab::AvatarActionFarGrab";
#endif
}

AvatarActionFarGrab::~AvatarActionFarGrab() {
#if WANT_DEBUG
    qDebug() << "AvatarActionFarGrab::~AvatarActionFarGrab";
#endif
}


QByteArray AvatarActionFarGrab::serialize() const {
    QByteArray serializedActionArguments;
    QDataStream dataStream(&serializedActionArguments, QIODevice::WriteOnly);
    hifi::stream::pin(dataStream);

    dataStream << DYNAMIC_TYPE_FAR_GRAB;
    dataStream << getID();
    dataStream << ObjectActionTractor::tractorVersion;

    serializeParameters(dataStream);

    return serializedActionArguments;
}

bool AvatarActionFarGrab::deserialize(QByteArray serializedArguments) {
    if (!actionEntryIsSound(serializedArguments)) {
        return dataNotTaken();
    }

    ActionDataReader reader(serializedArguments);

    EntityDynamicType type;
    reader >> type;

    QUuid id;
    reader >> id;

    if (type != getType() || id != getID()) {
        qDebug() << "AvatarActionFarGrab::deserialize type or ID don't match." << type << id << getID();
        return true; // bytes this reader doesn't read: left unread, as before
    }

    uint16_t serializationVersion;
    reader >> serializationVersion;
    if (serializationVersion != ObjectActionTractor::tractorVersion) {
        assert(false);
        return true; // bytes this reader doesn't read: left unread, as before
    }

    return deserializeParameters(reader);
}
