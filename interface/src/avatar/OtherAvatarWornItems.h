//
//  OtherAvatarWornItems.h
//  interface/src/avatar
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  Other avatars' worn items, built in this app's tree a few at a time. When an avatar's worn-item data changes, each
//  item with a new version, and each one taken away, waits its turn (no tree lock, nothing decoded). Each frame, before
//  the avatars update, one pass takes turns over all avatars (WornChangeTurns.h): at most MAX_WORN_ITEMS_TOUCHED_PER_PASS
//  items touched, the first change always taken. Each version is first judged by the worn-item rules
//  (AvatarEntityRules.h): one another person's avatar may not wear (its type, its parent, a part physics runs, a type
//  changed under its id) isn't built, and an earlier version built under its id is removed with the items under it; one
//  whose parent isn't the avatar, no parent or one of its built items waits for that parent to be built as one of its
//  items. The log says a refusal at most once a minute per avatar. A change is judged against the items built for that
//  avatar
//  (judgeOtherAvatarsWornChange, WornChainDepth.h): one that fits is built as before; one whose parent is another of the
//  avatar's items not built yet waits for it; one too deep or with too many under one item isn't built (and is removed,
//  with the items under it, if an earlier version was built), and is judged again when a built item of that avatar is
//  removed or moves. Others see nothing of it; the log says it at most once a minute per avatar, ids and counts only.
//
//  Main thread only, as the avatars' update is.
//

#ifndef hifi_OtherAvatarWornItems_h
#define hifi_OtherAvatarWornItems_h

#include <cstdint>
#include <functional>
#include <memory>

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QUuid>
#include <QtCore/QVector>

#include <WornChangeTurns.h>

class AvatarData;
class EntityItemProperties;
class OtherAvatar;

class OtherAvatarWornItems {
public:
    // the one store of other avatars' worn-item state. Main thread only: intake, pass, forget and forgetAll are called
    // from the avatars' update and removal there, and nothing else may call them
    static OtherAvatarWornItems& get();

    // the avatar's worn-item data changed (OtherAvatar::handleChangedAvatarEntityData)
    void intake(OtherAvatar& avatar);
    // one pass (AvatarManager::updateOtherAvatars, at its top); nothing at all, not even a lock, when no avatar waits.
    // avatarOf finds an avatar by its session id
    void pass(const std::function<std::shared_ptr<AvatarData>(const QUuid&)>& avatarOf);
    // the avatar has gone (its entities leave the tree with it)
    void forget(const QUuid& avatarID);
    void forgetAll();

private:
    enum class Held : uint8_t { No, Waits, TooDeep, TooMany };
    struct Item {
        uint32_t seenHash { 0 };
        bool seen { false };  // seenHash is the version that waits, or was taken and not built
        quint64 since { 0 };  // the pass its version was first seen in: its place in line
        QUuid parentID;       // the parent its last decoded version names (the avatar's id for AVATAR_SELF_ID)
        Held held { Held::No };
    };
    struct Wearer {
        const OtherAvatar* avatar { nullptr };
        QHash<QUuid, Item> items;                // the items in the avatar's data, and ones taken away not yet removed
        WornPendingItems pending;
        WornBuiltItems built;
        QHash<QUuid, QVector<QUuid>> waitingOn;  // one of its items not built -> the items waiting for it
        QSet<QUuid> refused;                     // too deep, or too many under one item
        quint64 lastLineUsecs { 0 };
        quint64 lastRefusedLineUsecs { 0 };      // the last line about a version the worn-item rules refuse
    };
    enum class Built { Built, LeftAsItIs, Failed };

    WornTurn takeTurn(OtherAvatar& avatar, Wearer& wearer, const EntityTreePointer& tree, int room, int& touched);
    Built build(OtherAvatar& avatar, const EntityTreePointer& tree, const QUuid& entityID, uint32_t hash,
                EntityItemProperties& properties);
    // the item's entity and the built items under it leave the tree; the items under it wait for it again
    void removeBuilt(OtherAvatar& avatar, Wearer& wearer, const EntityTreePointer& tree, const QUuid& itemID);
    void hold(Wearer& wearer, const QUuid& itemID, Item& item, Held held);
    void unhold(Wearer& wearer, const QUuid& itemID, Item& item);
    // the items waiting for itemID go back in line, each in its place
    void release(Wearer& wearer, const QUuid& itemID);
    // the items too deep or too many go back in line: a built item was removed or moved
    void releaseRefused(Wearer& wearer);
    void writeLine(const OtherAvatar& avatar, Wearer& wearer);

    QHash<QUuid, Wearer> _wearers;
    WornChangeTurns _turns;
    quint64 _passes { 0 };
};

#endif // hifi_OtherAvatarWornItems_h
