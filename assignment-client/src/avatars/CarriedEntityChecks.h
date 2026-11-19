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
//  same rules as the entity server's, for everyone. A Web entity whose address isn't a web page's, any entity whose
//  script or server scripts aren't on the entity server's allow-list (ScriptAddressCheck), and any entity with actions
//  or constraints, is never passed on. Its data is read from a zero-padded copy and passed on only when it reads cleanly.
//

#ifndef hifi_CarriedEntityChecks_h
#define hifi_CarriedEntityChecks_h

#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QUuid>

#include <AvatarTraits.h>
#include <EntityItem.h>
#include <EntityTypes.h>
#include <NumericalConstants.h>
#include <ScriptAddressCheck.h>
#include <WebEntityItem.h>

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

// Why a worn entity isn't passed on (empty when it is), and the value refused, for the log.
struct CarriedRefusal {
    QString reason;
    QString value;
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

inline CarriedRefusal carriedRefusal(const EntityItem& entity) {
    if (!entity.getDynamicData().isEmpty()) {
        return { ACTIONS_REFUSAL, QString() };
    }
    return scriptRefusal(entity);
}

// Why an entity an avatar carries isn't passed on, or an empty reason when it is.
inline CarriedRefusal refusalForCarriedEntity(const QByteArray& data) {
    EntityTypes::EntityType type = EntityTypes::Unknown;
    QUuid id;
    EntityTypes::extractEntityTypeAndID(reinterpret_cast<const unsigned char*>(data.constData()), data.size(), type, id);
    if (data.size() > AvatarTraits::MAXIMUM_TRAIT_SIZE) {
        return { "more data than an app sends", QString() };
    }
    // one zeroed buffer per worker thread: only the data's own bytes are written, and zeroed again after
    thread_local std::vector<unsigned char> buffer(AvatarTraits::MAXIMUM_TRAIT_SIZE + READ_PADDING, 0);
    memcpy(buffer.data(), data.constData(), data.size());
    CarriedRefusal refusal { "data that doesn't read cleanly", QString() };
    try {
        // read as the apps read it (OtherAvatar), but freed here at once: EntityTypes' factory frees with deleteLater,
        // and this worker thread runs no event loop
        ReadBitstreamToTreeParams args;
        if (type == EntityTypes::Web) {
            auto entity = std::make_shared<WebEntityItem>(EntityItemID(id));
            int bytesRead = entity->readEntityDataFromBuffer(buffer.data(), data.size(), args);
            if (bytesRead > 0 && bytesRead <= data.size()) {
                refusal = WebEntityItem::isWebPageUrl(entity->getSourceUrl())
                    ? carriedRefusal(*entity)
                    : CarriedRefusal { "an address that isn't a web page's", entity->getSourceUrl().left(200) };
            }
        } else {
            // an entity of any type whose read runs past its data (a string's length running over it) is refused
            auto entity = std::make_shared<CommonPropertiesReader>(EntityItemID(id));
            int bytesRead = entity->readEntityDataFromBuffer(buffer.data(), data.size(), args);
            if (bytesRead > 0 && bytesRead <= data.size()) {
                refusal = carriedRefusal(*entity);
            }
        }
    } catch (...) {
        // unreadable: refused
    }
    memset(buffer.data(), 0, data.size());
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
