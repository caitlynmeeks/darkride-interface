//
//  AvatarMixerChecks.h
//  assignment-client/src/avatars
//
//  Created by servers on 2026-11-02.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  Checks the avatar mixer makes on what an app sends before the shared avatar code reads it: an avatar's skeleton
//  (the SkeletonData trait) and its identity, and the limits on the instance ids it adds; and, once read, the
//  avatar's own parent (avatarParentRefusal). Each walks the data once, reading only lengths and counts, copies
//  nothing and allocates nothing, and returns why the data isn't what an app sends, or an empty string when it is.
//  The mixer drops data that fails, so nothing past a buffer is read here or relayed to anyone's app.
//

#ifndef hifi_AvatarMixerChecks_h
#define hifi_AvatarMixerChecks_h

#include <algorithm>
#include <cstdint>
#include <cstring>

#include <QtCore/QByteArray>
#include <QtCore/QDataStream>
#include <QtCore/QString>
#include <QtCore/QUuid>
#include <shared/WireStream.h>

#include <AvatarData.h>

namespace avatar_mixer_checks {

// AvatarSkeletonTrait's packed layout (libraries/avatars AvatarData.h; AvatarMixerClientData.cpp checks these against
// the structs): Header = maxTranslationDimension, maxScaleDimension (floats), numJoints (uint8), stringTableLength
// (uint16); JointData = stringStart (uint16), stringLength (uint8), then 19 bytes this check doesn't need.
const int SKELETON_HEADER_SIZE = 11;
const int SKELETON_NUM_JOINTS_AT = 8;
const int SKELETON_TABLE_LENGTH_AT = 9;
const int SKELETON_JOINT_SIZE = 22;
const int SKELETON_STRING_START_AT = 0;
const int SKELETON_STRING_LENGTH_AT = 2;

// Identity limits, well past what an app sends: an avatar's address (a signed link included), its attachments (an old
// feature; the apps send none) and each name.
const quint32 MAX_IDENTITY_URL_BYTES = 16 * 1024;
const quint32 MAX_IDENTITY_ATTACHMENTS = 128;
const quint32 MAX_IDENTITY_NAME_CHARS = 256;

/// Why a SkeletonData trait isn't one an app sends, or empty when it is: the header, every joint and the name table
/// inside the data, and every joint's name inside the table as AvatarData::unpackSkeletonData reads it.
inline QString skeletonRefusal(const QByteArray& data) {
    return AvatarSkeletonTrait::refusal(data);  // the rule an app also reads a world's skeletons with
}

/// Skips one length-prefixed QByteArray or QString of at most maxBytes (0xFFFFFFFF = a null one); false when it is
/// longer or runs past the end.
inline bool skipCounted(QDataStream& in, quint32 maxBytes) {
    quint32 length = 0;
    in >> length;
    if (in.status() != QDataStream::Ok) {
        return false;
    }
    if (length == 0xFFFFFFFF) {
        return true;
    }
    return length <= maxBytes && in.skipRawData(int(length)) == int(length);
}

/// Why an identity (AvatarData::identityByteArray's layout: session id, sequence number, model address, attachments,
/// display name, session display name, flags) isn't one an app sends, or empty when it is. Reads the attachment count
/// before Qt would reserve room for it, and every length, without copying a string.
inline QString identityRefusal(const QByteArray& identity) {
    QDataStream in(identity);
    hifi::stream::pin(in);
    QUuid sessionID;
    qint32 sequenceNumber;
    in >> sessionID >> sequenceNumber;
    if (in.status() != QDataStream::Ok) {
        return QStringLiteral("an identity cut short");
    }
    if (!skipCounted(in, MAX_IDENTITY_URL_BYTES)) {
        return QStringLiteral("an identity with an avatar address too long or cut short");
    }
    quint32 attachments = 0;
    in >> attachments;
    if (in.status() != QDataStream::Ok) {
        return QStringLiteral("an identity cut short");
    }
    if (attachments > MAX_IDENTITY_ATTACHMENTS) {
        return QStringLiteral("an identity with %1 attachments").arg(attachments);
    }
    for (quint32 i = 0; i < attachments; i++) {
        if (!skipCounted(in, MAX_IDENTITY_URL_BYTES) || !skipCounted(in, MAX_IDENTITY_NAME_CHARS * 2)) {
            return QStringLiteral("an identity with an attachment too long or cut short");
        }
        // translation (3), rotation (4), scale: floats at the stream's precision, as AttachmentData writes them
        float value;
        for (int f = 0; f < 8; f++) {
            in >> value;
        }
        bool isSoft;
        in >> isSoft;
        if (in.status() != QDataStream::Ok) {
            return QStringLiteral("an identity cut short");
        }
    }
    if (!skipCounted(in, MAX_IDENTITY_NAME_CHARS * 2) || !skipCounted(in, MAX_IDENTITY_NAME_CHARS * 2)) {
        return QStringLiteral("an identity with a name too long or cut short");
    }
    return QString();
}

// The instance ids an avatar may have of one kind (avatar entities, grabs, menu parameters): live ones, and all ones
// (a deleted one stays listed as a negative version, so a late older version can't bring it back). They keep the
// mixer's lists, and its relay to each listener, bounded (performance, avatars 11-02).
struct InstanceLimits {
    int maxLive;
    int maxAll;
};
constexpr InstanceLimits AVATAR_ENTITY_LIMITS { 256, 1024 };   // the app wears at most 128 (MAX_NUM_AVATAR_ENTITIES)
const InstanceLimits GRAB_LIMITS { 64, 1024 };             // two hands and a few far grabs; each grab is a new id, so a
                                                           // very long session can reach it; 4,096 once the relay loop
                                                           // finds ids by hash (security, performance, avatars 11-02)
const InstanceLimits MENU_PARAMETERS_LIMITS { 4, 4 };      // the app has one

/// Why a new instance id isn't taken (empty when it is), given how many of its kind are live and listed. An app
/// deletes only ids it added, so a delete for an id not listed is refused: there is nothing of it to delete on anyone's
/// app (an add the mixer refused was never passed on; after a mixer change the app sends its live ones again).
inline QString newInstanceRefusal(int live, int all, bool isDelete, const InstanceLimits& limits) {
    if (isDelete) {
        return QStringLiteral("a delete for an id it never added");
    }
    if (all >= limits.maxAll) {
        return QStringLiteral("more than %1 ids of one kind; new ones aren't passed on until this avatar reconnects")
            .arg(limits.maxAll);
    }
    if (live >= limits.maxLive) {
        return QStringLiteral("more than %1 of one kind at once").arg(limits.maxLive);
    }
    return QString();
}

/// How fast an avatar may add new instance ids: a burst of 256 (a whole outfit, or an avatar switch), then 5 a second
/// (fast play: catching and throwing, a scripted grab per click).
class NewInstanceRate {
public:
    static const int BURST = 256;
    static const int PER_SECOND = 5;

    /// Takes one new id's place at nowUsecs; false when the burst is used up and none has come back yet.
    bool take(quint64 nowUsecs) {
        if (nowUsecs > _lastUsecs) {
            if (_lastUsecs != 0) {
                _available = std::min<double>(BURST, _available + double(nowUsecs - _lastUsecs) * PER_SECOND / 1.0e6);
            }
            _lastUsecs = nowUsecs;
        }
        if (_available < 1.0) {
            return false;
        }
        _available -= 1.0;
        return true;
    }

private:
    double _available { BURST };
    quint64 _lastUsecs { 0 };
};

/// Why an avatar's own parent isn't passed on (empty when it is). An app parents its avatar to an entity in the world
/// (a vehicle's seat: vehicles.js) or to nothing; never to itself or another avatar, nor to anything an avatar wears
/// (its own items included: avatar, item, avatar is a loop). The mixer sets such a parent to none in its copy, so every
/// listener gets none (security #381). isNode(id): the mixer knows a node under the id; isWorn(id): an avatar in the
/// mixer wears an entity under it (WornIdIndex.h). Each is asked only when what comes before it passed.
template <typename IsNode, typename IsWorn>
QString avatarParentRefusal(const QUuid& parentID, IsNode&& isNode, IsWorn&& isWorn) {
    if (parentID.isNull()) {
        return QString();
    }
    if (parentID == AVATAR_SELF_ID) {
        return QStringLiteral("itself as its parent");
    }
    if (isNode(parentID)) {
        return QStringLiteral("an avatar or a server as its parent");
    }
    if (isWorn(parentID)) {
        return QStringLiteral("a worn entity as its parent");
    }
    return QString();
}

}

#endif // hifi_AvatarMixerChecks_h
