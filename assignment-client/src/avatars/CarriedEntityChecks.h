//
//  CarriedEntityChecks.h
//  assignment-client/src/avatars
//
//  Created by servers on 2026-11-19.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The avatar mixer's checks on an entity an avatar carries (worn), apart from the mixer so tests can reach them: the
//  same rules as the entity server's, for everyone. Only the kinds of entity another person may wear are passed on (an
//  allow-list shared with the app, AvatarEntityRules), and nothing with a role in the world's physics (a vehicle, a
//  frame, a track it rides); its type and parent are read here and its parent judged by the mixer with what the wearer
//  has passed on (WornParents.h: its wearer, none, or one of the wearer's passed worn entities). A Web
//  entity whose address isn't a web page's, any entity whose script or server scripts aren't on the entity server's
//  allow-list (ScriptAddressCheck), and any entity with actions or constraints, is never passed on. Its data is read
//  from a zero-padded copy and passed on only when it reads cleanly.
//

#ifndef hifi_CarriedEntityChecks_h
#define hifi_CarriedEntityChecks_h

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QUuid>

#include <AvatarEntityRules.h>
#include <AvatarTraits.h>
#include <EntityItem.h>
#include <EntityItemProperties.h>
#include <EntityTypes.h>
#include <NumericalConstants.h>
#include <ScriptAddressCheck.h>
#include <WebEntityItem.h>
#include <udt/PacketHeaders.h>

namespace carried_entity_checks {

const int READ_PADDING = 1 << 20;

// Reads the properties every entity has, its scripts and action data among them. They come before a type's own in the
// data (EntityItem::readEntityDataFromBuffer), so they read the same as in the app, whatever the type; a type's own are
// left. It has no tree, so its action data is kept as bytes, never unpacked.
class CommonPropertiesReader : public EntityItem {
public:
    CommonPropertiesReader(const EntityItemID& entityItemID) : EntityItem(entityItemID) {}
    ALLOW_INSTANTIATION
};

// Why a worn entity isn't passed on (empty when it is), and the value refused, for the log; and, when it was read,
// its type and parent (judged by the caller with what the wearer has passed on: WornParents.h).
struct CarriedRefusal {
    QString reason;
    QString value;
    EntityTypes::EntityType type { EntityTypes::Unknown };
    QUuid parent;
};

inline CarriedRefusal scriptRefusal(const EntityItem& entity) {
    for (const QString& script : { entity.getScript(), entity.getServerScripts() }) {
        QString refusal = script_address::refusalReason(script);
        if (!refusal.isEmpty()) {
            return { "a script that has " + refusal, script.left(200) };
        }
    }
    return {};
}

// A worn entity with actions or constraints (its action data not empty) isn't passed on: no app's grab or worn item
// makes them, and their bytes would be read by every app that receives the entity. The next version without them is.
const char* const ACTIONS_REFUSAL = "actions or constraints";

// A worn entity of a kind another person may not wear (avatar_entity_rules::typeMayBeWornByAnother) isn't passed on;
// the log names its kind only.
const char* const KIND_REFUSAL = "a kind of entity others aren't given:";

// A worn material is passed on only when its parent is its wearer's own avatar (the wearer's session id, which the app
// sends in place of AVATAR_SELF_ID, or AVATAR_SELF_ID itself) or one of the wearer's worn entities passed on now that
// isn't a material; any other worn entity only when its parent is its wearer, none, or such a worn entity
// (avatar_entity_rules::refusalFor, judged by WornParents with what the wearer has passed on).
const char* const MATERIAL_PARENT_REFUSAL = "a material whose parent isn't its wearer's avatar";
const char* const PARENT_REFUSAL = "a parent that isn't its wearer or one of its worn entities passed on";
// a version whose type isn't the type passed on under its id
const char* const TYPE_CHANGE_REFUSAL = "a type other than the one passed on under its id";

// A worn entity holding a NaN or an infinity in a number the mixer reads (the properties every entity has, and a Web
// entity's own) isn't passed on.
const char* const NOT_FINITE_REFUSAL = "a number that isn't finite";
const char* const UNREAD_REFUSAL = "data that doesn't read cleanly";

// Why what a clean read of a worn entity took isn't passed on for its numbers, or nullptr when it is: the edit decoders'
// rule (isFiniteEditValue on every number, with the particle effect's named exception), applied by the edit decoder
// itself. The properties read are written as an edit (encodeEntityEditPacket) and read back
// (decodeEntityEditPacket), which marks an edit holding a NaN or an infinity (lastEditReadWholeButNotFinite). The
// shared entity readers are left as they are: their macro is expanded in the frozen vehicle files. A value the read's
// own setter didn't keep (a NaN position: SpatiallyNestable::setLocalPosition) is kept by no app either, since the apps
// read the same properties with the same setters. An edit that can't be written whole or read back counts as unread:
// refused, never passed unchecked. Any worker thread may call it.
inline const char* numbersRefusal(const EntityItem& entity) {
    static const int EDIT_BUFFER_SIZE = 2 * AvatarTraits::MAXIMUM_TRAIT_SIZE;   // a whole worn entity's edit, with room
    thread_local QByteArray edit;
    edit.resize(EDIT_BUFFER_SIZE);   // the writer shortens it to the edit's own length
    EntityItemProperties properties = entity.getProperties();
    properties.markAllChanged();
    EntityPropertyFlags didntFit;
    {
        // one worker writes an edit at a time; the read back below needs no lock
        static std::mutex editWriter;
        std::lock_guard<std::mutex> lock(editWriter);
        if (EntityItemProperties::encodeEntityEditPacket(PacketType::EntityAdd, entity.getEntityItemID(), properties, edit,
                                                         properties.getChangedProperties(), didntFit) !=
            OctreeElement::COMPLETED) {
            return UNREAD_REFUSAL;
        }
    }
    int processed = 0;
    EntityItemID id;
    EntityItemProperties readBack;
    if (EntityItemProperties::decodeEntityEditPacket(reinterpret_cast<const unsigned char*>(edit.constData()), edit.size(),
                                                     processed, id, readBack)) {
        return nullptr;
    }
    return EntityItemProperties::lastEditReadWholeButNotFinite() ? NOT_FINITE_REFUSAL : UNREAD_REFUSAL;
}

// A worn entity with a role in the world's physics (avatar_entity_rules::hasPhysicsRole: a vehicle group of any type
// but "none", a frame by its property or its userData marker, or a track it rides) isn't passed on: no app wears one.
// The log names the rule only.
const char* const ROLE_REFUSAL = "a role others aren't given:";

inline CarriedRefusal carriedRefusal(const EntityItem& entity) {
    if (avatar_entity_rules::hasPhysicsRole(entity)) {
        return { ROLE_REFUSAL,
                 avatar_entity_rules::refusalText(avatar_entity_rules::Refusal::PhysicsRole, EntityTypes::Unknown) };
    }
    if (!entity.getDynamicData().isEmpty()) {
        return { ACTIONS_REFUSAL, QString() };
    }
    return scriptRefusal(entity);
}

// Why an entity an avatar carries isn't passed on, or an empty reason when it is. `wearer`: the session id of the
// avatar that wears it.
inline CarriedRefusal refusalForCarriedEntity(const QByteArray& data, const QUuid& wearer) {
    (void)wearer;  // its parent is judged by the caller, with what this wearer has passed on (WornParents::judge)
    EntityTypes::EntityType type = EntityTypes::Unknown;
    QUuid id;
    EntityTypes::extractEntityTypeAndID(reinterpret_cast<const unsigned char*>(data.constData()), data.size(), type, id);
    if (data.size() > AvatarTraits::MAXIMUM_TRAIT_SIZE) {
        return { "more data than an app sends", QString() };
    }
    // the kind is known before anything is copied or read: one that isn't allowed costs nothing more
    if (!avatar_entity_rules::typeMayBeWornByAnother(type)) {
        return { KIND_REFUSAL, avatar_entity_rules::refusalText(avatar_entity_rules::Refusal::Type, type) };
    }
    // one zeroed buffer per worker thread: only the data's own bytes are written, and zeroed again after
    thread_local std::vector<unsigned char> buffer(AvatarTraits::MAXIMUM_TRAIT_SIZE + READ_PADDING, 0);
    memcpy(buffer.data(), data.constData(), data.size());
    CarriedRefusal refusal { UNREAD_REFUSAL, QString() };
    try {
        // read as the apps read it (OtherAvatar), but freed here at once: EntityTypes' factory frees with deleteLater,
        // and this worker thread runs no event loop. A read that fails is refused: the reader marks it (args.readFailed)
        // and may still count every byte as read, so the count alone doesn't tell
        ReadBitstreamToTreeParams args;
        if (type == EntityTypes::Web) {
            auto entity = std::make_shared<WebEntityItem>(EntityItemID(id));
            int bytesRead = entity->readEntityDataFromBuffer(buffer.data(), data.size(), args);
            if (bytesRead > 0 && bytesRead <= data.size() && !args.readFailed) {
                refusal = WebEntityItem::isWebPageUrl(entity->getSourceUrl())
                    ? carriedRefusal(*entity)
                    : CarriedRefusal { "an address that isn't a web page's", entity->getSourceUrl().left(200) };
                refusal.parent = entity->getParentID();
                // its numbers last, only when nothing else refused it
                if (refusal.reason.isEmpty()) {
                    if (const char* numbers = numbersRefusal(*entity)) {
                        refusal.reason = numbers;
                    }
                }
            }
        } else {
            // the properties every entity has, whatever its type; a read that fails is refused
            auto entity = std::make_shared<CommonPropertiesReader>(EntityItemID(id));
            int bytesRead = entity->readEntityDataFromBuffer(buffer.data(), data.size(), args);
            if (bytesRead > 0 && bytesRead <= data.size() && !args.readFailed) {
                refusal = carriedRefusal(*entity);
                // the parent is read with the properties every entity has, on every version, and judged by the caller
                // with what the wearer has passed on (WornParents::judge)
                refusal.parent = entity->getParentID();
                if (refusal.reason.isEmpty()) {
                    if (const char* numbers = numbersRefusal(*entity)) {
                        refusal.reason = numbers;
                    }
                }
            }
        }
    } catch (...) {
        // unreadable: refused
    }
    memset(buffer.data(), 0, data.size());
    refusal.type = type;
    return refusal;
}

// How many worn entities with actions or constraints weren't passed on, for a log line at most once a minute while any
// are. Any worker thread may add.
class RefusalCount {
public:
    static constexpr quint64 LINE_INTERVAL_USECS = 60 * USECS_PER_SECOND;

    // one more refused at `now`: how many the line to write now should say, or 0 when no line is due yet
    int add(quint64 now) {
        const int refused = ++_sinceLine;
        quint64 last = _lastLine.load();
        if ((last != 0 && now - last < LINE_INTERVAL_USECS) || !_lastLine.compare_exchange_strong(last, now)) {
            return 0;
        }
        _sinceLine -= refused;
        return refused;
    }

private:
    std::atomic<int> _sinceLine { 0 };
    std::atomic<quint64> _lastLine { 0 };
};

}

#endif // hifi_CarriedEntityChecks_h
