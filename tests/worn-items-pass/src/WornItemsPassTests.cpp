//
//  WornItemsPassTests.cpp
//  tests/worn-items-pass/src
//
//  Other avatars' worn items as an app shows them (OtherAvatarWornItems, compiled in as it is). The bytes a wearer's app
//  sends (an entity's own data, as EntityEditPacketSender packs it) reach the avatar data as the avatar mixer's traits
//  do (storeAvatarEntityDataPayload, processDeletedTraitInstance); each frame runs the pass first and then each avatar's
//  own update with its intake, as AvatarManager::updateOtherAvatars does; the tree is the entity library's own. The rows
//  count what each pass takes and print what the pass and the intake cost: wall time on this computer, the tree's own
//  work included, nothing drawn and no physics.
//
//  What a pass touched is read from outside: each build (the stand-in avatar's hashes see it, failed ones too) and each
//  item no longer built after it. A build of an item that was built counts the items built under it (their parents as
//  last sent). A turn that builds nothing (an item the rule doesn't build, an unreadable one, one back to the version
//  that is built) isn't seen; the rows that count touched items have none.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornItemsPassTests.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <numeric>
#include <vector>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QReadWriteLock>
#include <QtCore/QSet>

#include <AccountManager.h>
#include <AddressManager.h>
#include <AvatarEntityRules.h>
#include <AvatarTraits.h>
#include <EntityItemProperties.h>
#include <EntitySimulation.h>
#include <EntityTree.h>
#include <EntityTypes.h>
#include <NodeList.h>
#include <OctreePacketData.h>
#include <SharedUtil.h>
#include <SpatialParentFinder.h>
#include <WornChainDepth.h>
#include <WornChangeTurns.h>

#include "OtherAvatarStandIn.h"
#include "avatar/OtherAvatarWornItems.h"
#include "avatar/WornItemNumbers.h"

QTEST_GUILESS_MAIN(WornItemsPassTests)

namespace {

const int K = MAX_WORN_ITEMS_TOUCHED_PER_PASS;
const int N = MAX_WORN_CHAIN_DEPTH;
const int S = MAX_WORN_ITEMS_UNDER_ONE;
const int FULL = MAX_NUM_AVATAR_ENTITIES;
const int FRAMES_A_SECOND = 90;

using Clock = std::chrono::steady_clock;

double microsecondsSince(Clock::time_point start) {
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}

QUuid avatarID(int n) {
    return QUuid(QString("{a1000000-0000-4000-8000-%1}").arg(n, 12, 16, QChar('0')));
}

// item n of avatar a
QUuid itemID(int a, int n) {
    return QUuid(QString("{f%1-0000-4000-8000-%2}").arg(a, 7, 16, QChar('0')).arg(n, 12, 16, QChar('0')));
}

uint32_t hashOfBytes(const QByteArray& bytes) {
    return qHash(bytes);  // as OtherAvatarWornItems keeps it
}

struct Figures {
    double max { 0.0 };
    double median { 0.0 };
    double p95 { 0.0 };
    double sum { 0.0 };
    int count { 0 };
};

Figures figuresOf(std::vector<double> values) {
    Figures figures;
    figures.count = (int)values.size();
    if (values.empty()) {
        return figures;
    }
    std::sort(values.begin(), values.end());
    figures.max = values.back();
    figures.median = values[values.size() / 2];
    figures.p95 = values[std::min(values.size() - 1, (size_t)(0.95 * (double)values.size()))];
    figures.sum = std::accumulate(values.begin(), values.end(), 0.0);
    return figures;
}

QString textOf(const Figures& figures) {
    return QString("max %1 us, median %2 us, p95 %3 us, over %4")
        .arg(figures.max, 0, 'f', 1)
        .arg(figures.median, 0, 'f', 1)
        .arg(figures.p95, 0, 'f', 1)
        .arg(figures.count);
}

void print(const QString& line) {
    qInfo().noquote() << line;
}

int countOf(const std::vector<QUuid>& ids, const QUuid& id) {
    return (int)std::count(ids.begin(), ids.end(), id);
}

class World;
World* theWorld { nullptr };

// as the app's parent finder: an entity of the tree, else an avatar
class AppParentFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override;
};

// one frame, as seen from outside
struct Frame {
    bool lineWasEmpty { true };    // the pass found no avatar waiting (it didn't ask for the tree)
    double passUs { 0.0 };
    std::vector<double> intakeUs;  // each intake this frame
    std::vector<QUuid> builds;     // the items built (or tried) in the pass, in order
    int gone { 0 };                // items with a version here before the pass and none after, not built in it
    int touched { 0 };             // what the builds and the items gone touched
};

// the app's side: its tree (held by the renderer's stand-in) and its avatars (in a hash with its own lock, as the avatar
// hash is); and each item's parent as its wearer's app last sent it
class World {
public:
    World() {
        tree = EntityTreePointer(new EntityTree());
        tree->createRootElement();
        simulation->setEntityTree(tree);
        tree->setSimulation(simulation);
        renderer()->tree = tree;
        OtherAvatarWornItems::get().forgetAll();
        theWorld = this;
    }
    ~World() {
        OtherAvatarWornItems::get().forgetAll();
        renderer()->tree.reset();
        theWorld = nullptr;
    }

    static QSharedPointer<EntityTreeRenderer> renderer() { return DependencyManager::get<EntityTreeRenderer>(); }

    std::shared_ptr<OtherAvatar> arrive(int n) {
        auto avatar = std::make_shared<OtherAvatar>();
        avatar->setSessionUUID(avatarID(n));
        {
            QWriteLocker locker(&hashLock);
            hash.insert(avatar->getID(), avatar);
        }
        avatars.push_back(avatar);
        return avatar;
    }

    // as AvatarHashMap::findAvatar
    AvatarSharedPointer findAvatar(const QUuid& sessionID) const {
        QReadLocker locker(&hashLock);
        auto found = hash.find(sessionID);
        if (found != hash.end()) {
            return found.value();
        }
        return nullptr;
    }

    // what a wearer's app sends for one version of an item, as EntityEditPacketSender packs it: the entity's own data,
    // with the time of its edit. An item worn on the wearer names the wearer's session id (the sender writes its own for
    // AVATAR_SELF_ID)
    QByteArray pack(const OtherAvatar& wearer, const QUuid& item, const QUuid& parent, int version,
                    EntityTypes::EntityType type = EntityTypes::Model, bool locked = false,
                    const std::function<void(EntityItemProperties&)>& more = nullptr) {
        lastEdit = std::max(usecTimestampNow(), lastEdit + 1);
        EntityItemProperties properties;
        properties.setType(type);
        properties.setName("worn item");
        properties.setLocked(locked);
        properties.setEntityHostType(entity::HostType::AVATAR);
        properties.setParentID(parent == AVATAR_SELF_ID ? wearer.getID() : parent);
        properties.setPosition(glm::vec3(0.01f * (float)(version % 100), 0.1f, 0.0f));  // in its parent's frame
        properties.setDimensions(glm::vec3(0.2f));
        properties.setUserData(QString("{\"look\":\"%1\"}").arg(QString(160, QChar('w'))));
        if (type == EntityTypes::Model) {
            properties.setModelURL("https://example.com/worn/item.fbx");
        }
        if (more) {
            more(properties);
        }
        packing = true;  // the wearer's app is elsewhere: its parents aren't looked up here
        EntityItemPointer entity = EntityTypes::constructEntityItem(type, EntityItemID(item), properties);
        QByteArray bytes;
        if (entity) {
            entity->setLastEdited(lastEdit);
            OctreePacketData packetData(false, AvatarTraits::MAXIMUM_TRAIT_SIZE);
            EncodeBitstreamParams params;
            EntityTreeElementExtraEncodeDataPointer extra { nullptr };
            if (entity->appendEntityData(&packetData, params, extra) == OctreeElement::COMPLETED) {
                bytes = QByteArray((const char*)packetData.getUncompressedData(), packetData.getUncompressedSize());
            }
        }
        packing = false;
        return bytes;
    }

    // a version of an item reaches this app's avatar data, worn on parent (AVATAR_SELF_ID: on the wearer)
    QByteArray send(OtherAvatar& wearer, const QUuid& item, const QUuid& parent, int version,
                    EntityTypes::EntityType type = EntityTypes::Model, bool locked = false) {
        const QByteArray bytes = pack(wearer, item, parent, version, type, locked);
        sendBytes(wearer, item, parent, bytes);
        return bytes;
    }
    void sendBytes(OtherAvatar& wearer, const QUuid& item, const QUuid& parent, const QByteArray& bytes) {
        parentOf[item] = parent == AVATAR_SELF_ID ? wearer.getID() : parent;
        wearer.storeAvatarEntityDataPayload(item, bytes);
    }
    void takeOff(OtherAvatar& wearer, const QUuid& item) {
        wearer.processDeletedTraitInstance(AvatarTraits::AvatarEntity, item);
    }

    // one frame: the pass at the top of the avatars' update, then each avatar's own update (its intake)
    Frame frame() {
        Frame seen;
        QHash<QUuid, bool> before;  // each item with a version here: built or not
        for (const auto& avatar : avatars) {
            avatar->takeBuilds();
            const auto& versions = avatar->builtVersions();
            for (auto itr = versions.constBegin(); itr != versions.constEnd(); ++itr) {
                before.insert(itr.key(), itr.value().success);
            }
        }
        const int asked = renderer()->treeAsked;
        const auto start = Clock::now();
        OtherAvatarWornItems::get().pass([this](const QUuid& sessionID) { return findAvatar(sessionID); });
        seen.passUs = microsecondsSince(start);
        seen.lineWasEmpty = renderer()->treeAsked == asked;

        QSet<QUuid> builtNow;
        QSet<QUuid> after;
        for (const auto& avatar : avatars) {
            for (const QUuid& id : avatar->takeBuilds()) {
                seen.builds.push_back(id);
                builtNow.insert(id);
            }
            const auto& versions = avatar->builtVersions();
            for (auto itr = versions.constBegin(); itr != versions.constEnd(); ++itr) {
                after.insert(itr.key());
            }
        }
        for (const QUuid& id : seen.builds) {
            seen.touched += 1 + (before.value(id) ? builtUnder(id, before) : 0);
        }
        for (auto itr = before.constBegin(); itr != before.constEnd(); ++itr) {
            if (!after.contains(itr.key()) && !builtNow.contains(itr.key())) {
                ++seen.gone;
                ++seen.touched;
            }
        }

        for (const auto& avatar : avatars) {
            const auto intakeStart = Clock::now();
            if (avatar->simulateWornItems()) {
                seen.intakeUs.push_back(microsecondsSince(intakeStart));
            }
        }
        return seen;
    }

    // frames until one whose pass found no avatar waiting and took no intake; answers the frames run
    int settle(int most = 4000) {
        for (int n = 1; n <= most; ++n) {
            const Frame seen = frame();
            if (seen.lineWasEmpty && seen.intakeUs.empty()) {
                return n;
            }
        }
        return most + 1;
    }

    // the built items under id (by their parents as last sent)
    int builtUnder(const QUuid& id, const QHash<QUuid, bool>& built) const {
        int count = 0;
        for (auto itr = built.constBegin(); itr != built.constEnd(); ++itr) {
            if (!itr.value() || itr.key() == id) {
                continue;
            }
            QUuid at = parentOf.value(itr.key());
            for (int up = 0; up <= 2 * N && !at.isNull(); ++up) {
                if (at == id) {
                    ++count;
                    break;
                }
                at = parentOf.value(at);
            }
        }
        return count;
    }

    int builtCount(const OtherAvatar& wearer) const {
        int count = 0;
        const auto& versions = wearer.builtVersions();
        for (auto itr = versions.constBegin(); itr != versions.constEnd(); ++itr) {
            count += itr.value().success ? 1 : 0;
        }
        return count;
    }

    // the version built for an item (0 when none)
    uint32_t builtHash(const OtherAvatar& wearer, const QUuid& item) const {
        const auto& versions = wearer.builtVersions();
        auto found = versions.constFind(item);
        return found != versions.constEnd() && found.value().success ? found.value().hash : 0;
    }

    EntityItemPointer entityOf(const QUuid& item) const {
        EntityItemPointer entity;
        tree->withReadLock([&] { entity = tree->findEntityByEntityItemID(EntityItemID(item)); });
        return entity;
    }

    // the item stands in the tree as the wearer's
    bool treeHas(const OtherAvatar& wearer, const QUuid& item) const {
        EntityItemPointer entity = entityOf(item);
        return entity && entity->isAvatarEntityOf(wearer.getID());
    }

    std::shared_ptr<EntitySimulation> simulation { std::make_shared<EntitySimulation>() };
    EntityTreePointer tree;
    mutable QReadWriteLock hashLock;
    QHash<QUuid, AvatarSharedPointer> hash;
    std::vector<std::shared_ptr<OtherAvatar>> avatars;
    QHash<QUuid, QUuid> parentOf;
    bool packing { false };
    quint64 lastEdit { 0 };
};

SpatiallyNestableWeakPointer AppParentFinder::find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const {
    SpatiallyNestableWeakPointer parent;
    if (parentID.isNull()) {
        success = true;
        return parent;
    }
    if (!theWorld || theWorld->packing) {
        success = false;
        return parent;
    }
    SpatialParentTree* searched = entityTree ? entityTree : theWorld->tree.get();
    parent = searched->findByID(parentID);
    if (parent.expired()) {
        parent = theWorld->findAvatar(parentID);
    }
    success = !parent.expired();
    return parent;
}

} // namespace

void WornItemsPassTests::initTestCase() {
    // the node list reaches for the account manager (its signals at construction); the tree's adds need the node list
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<SpatialParentFinder, AppParentFinder>();
    DependencyManager::set<EntityTreeRenderer>();
}

// the stand-in sees every build: OtherAvatarWornItems finds a built version's hash for writing in its build step only
void WornItemsPassTests::onlyTheBuildStepFindsAHashForWriting() {
    QFile source(WORN_ITEMS_SOURCE);
    QVERIFY(source.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(source.readAll());
    const QString findForWriting = "_avatarEntityDataHashes.find(";
    QCOMPARE(text.count(findForWriting), 1);
    const int build = text.indexOf("OtherAvatarWornItems::Built OtherAvatarWornItems::build(");
    const int buildEnd = text.indexOf("\nvoid OtherAvatarWornItems::removeBuilt(");
    const int at = text.indexOf(findForWriting);
    QVERIFY(build > 0 && at > build && at < buildEnd);
    // and nothing in the build step returns before it
    QVERIFY(!text.mid(build, at - build).contains("return"));
}

// R1: with no avatar waiting, a pass asks for neither the tree nor an avatar
void WornItemsPassTests::anEmptyLineAsksNothing() {
    World world;
    world.arrive(1);
    int avatarsAsked = 0;
    const int treeAsked = World::renderer()->treeAsked;
    const int PASSES = 100000;
    const auto start = Clock::now();
    for (int n = 0; n < PASSES; ++n) {
        // the function object is made at the call, as AvatarManager makes it each frame
        OtherAvatarWornItems::get().pass([&avatarsAsked](const QUuid&) {
            ++avatarsAsked;
            return AvatarSharedPointer();
        });
    }
    const double us = microsecondsSince(start);
    QCOMPARE(avatarsAsked, 0);
    QCOMPARE(World::renderer()->treeAsked, treeAsked);
    print(QString("R1 empty line: %1 ns a pass over %2 passes; the tree asked 0 times, avatars 0 times")
              .arg(1000.0 * us / PASSES, 0, 'f', 1)
              .arg(PASSES));
}

// R2: 8 wearers of a full outfit, one item of each moving every frame: what each intake costs
void WornItemsPassTests::intakeOfEightWearersOfAFullOutfit() {
    World world;
    const int WEARERS = 8;
    std::vector<std::shared_ptr<OtherAvatar>> wearers;
    for (int a = 1; a <= WEARERS; ++a) {
        auto wearer = world.arrive(a);
        for (int n = 0; n < FULL; ++n) {
            world.send(*wearer, itemID(a, n), AVATAR_SELF_ID, 0);
        }
        wearers.push_back(wearer);
    }
    const int framesToBuild = world.settle();
    for (const auto& wearer : wearers) {
        QCOMPARE(world.builtCount(*wearer), FULL);
    }
    const int bytesEach = world.pack(*wearers.front(), itemID(1, 0), AVATAR_SELF_ID, 0).size();

    const int FRAMES = 300;
    std::vector<double> intakes;
    std::vector<double> passes;
    std::vector<QByteArray> latest(WEARERS);
    int builds = 0;
    for (int f = 1; f <= FRAMES; ++f) {
        for (int a = 1; a <= WEARERS; ++a) {
            latest[a - 1] = world.send(*wearers[a - 1], itemID(a, 0), AVATAR_SELF_ID, f);
        }
        const Frame seen = world.frame();
        intakes.insert(intakes.end(), seen.intakeUs.begin(), seen.intakeUs.end());
        passes.push_back(seen.passUs);
        builds += (int)seen.builds.size();
        QVERIFY(seen.touched <= K);
    }
    world.settle();
    for (int a = 1; a <= WEARERS; ++a) {
        QCOMPARE(world.builtHash(*wearers[a - 1], itemID(a, 0)), hashOfBytes(latest[a - 1]));
    }
    print(QString("R2 intake: %1 wearers x %2 items (%3 bytes each), one item of each moving every frame: %4")
              .arg(WEARERS)
              .arg(FULL)
              .arg(bytesEach)
              .arg(textOf(figuresOf(intakes))));
    print(QString("R2 the pass beside it: %1; %2 versions built of %3 sent (the outfits were built in %4 frames)")
              .arg(textOf(figuresOf(passes)))
              .arg(builds)
              .arg(WEARERS * FRAMES)
              .arg(framesToBuild));
}

// R2: 100 wearers in line (each looked up every pass), one item of each moving every frame: what the pass costs
void WornItemsPassTests::aPassWithAHundredWearersInLine() {
    World world;
    const int WEARERS = 100;
    std::vector<std::shared_ptr<OtherAvatar>> wearers;
    for (int a = 1; a <= WEARERS; ++a) {
        wearers.push_back(world.arrive(a));
        world.send(*wearers.back(), itemID(a, 0), AVATAR_SELF_ID, 0);
    }
    world.settle();
    for (const auto& wearer : wearers) {
        QCOMPARE(world.builtCount(*wearer), 1);
    }
    const int FRAMES = 300;
    std::vector<double> passes;
    int mostBuilt = 0;
    for (int f = 1; f <= FRAMES; ++f) {
        for (int a = 1; a <= WEARERS; ++a) {
            world.send(*wearers[a - 1], itemID(a, 0), AVATAR_SELF_ID, f);
        }
        const Frame seen = world.frame();
        if (f > 1) {
            passes.push_back(seen.passUs);  // from the second frame on, all 100 stand in line
        }
        QVERIFY(seen.touched <= K);
        mostBuilt = std::max(mostBuilt, (int)seen.builds.size());
    }
    QCOMPARE(mostBuilt, K);
    print(QString("R2 a pass with %1 wearers in line, one item of each moving every frame: %2; items built a pass: %3")
              .arg(WEARERS)
              .arg(textOf(figuresOf(passes)))
              .arg(mostBuilt));
}

// R3: a full flat outfit arriving, alone, then beside a wearer whose top item (with S built under it) moves every frame
void WornItemsPassTests::aFlatArrivalAloneAndBesideAMovingParent() {
    int alonePasses = 0;
    {
        World world;
        auto arriving = world.arrive(1);
        for (int n = 0; n < FULL; ++n) {
            world.send(*arriving, itemID(1, n), AVATAR_SELF_ID, 0);
        }
        world.frame();  // its intake
        std::vector<double> times;
        int mostTouched = 0;
        while (world.builtCount(*arriving) < FULL && alonePasses < 4 * FULL) {
            const Frame seen = world.frame();
            ++alonePasses;
            times.push_back(seen.passUs);
            mostTouched = std::max(mostTouched, seen.touched);
            QVERIFY(seen.touched <= K);
        }
        QCOMPARE(world.builtCount(*arriving), FULL);
        for (int n = 0; n < FULL; ++n) {
            QVERIFY(world.treeHas(*arriving, itemID(1, n)));
        }
        QCOMPARE(alonePasses, FULL / K);
        QCOMPARE(mostTouched, K);
        print(QString("R3a %1 flat items arriving alone: built in %2 passes, touched a pass at most %3; the pass %4")
                  .arg(FULL)
                  .arg(alonePasses)
                  .arg(mostTouched)
                  .arg(textOf(figuresOf(times))));
    }
    {
        World world;
        auto mover = world.arrive(1);
        const QUuid top = itemID(1, 0);
        world.send(*mover, top, AVATAR_SELF_ID, 0);
        for (int n = 1; n <= S; ++n) {
            world.send(*mover, itemID(1, n), top, 0);
        }
        world.settle();
        QCOMPARE(world.builtCount(*mover), 1 + S);

        auto arriving = world.arrive(2);
        for (int n = 0; n < FULL; ++n) {
            world.send(*arriving, itemID(2, n), AVATAR_SELF_ID, 0);
        }
        int version = 0;
        world.send(*mover, top, AVATAR_SELF_ID, ++version);
        world.frame();  // the intakes
        int passes = 0;
        int mostTouched = 0;
        int topBuilds = 0;
        std::vector<double> times;
        while (world.builtCount(*arriving) < FULL && passes < 4 * FULL) {
            world.send(*mover, top, AVATAR_SELF_ID, ++version);  // the top moves every frame
            const Frame seen = world.frame();
            ++passes;
            times.push_back(seen.passUs);
            mostTouched = std::max(mostTouched, seen.touched);
            topBuilds += countOf(seen.builds, top);
            // more than K only for the pass's first change, taken alone; never more than the top and the items under it
            QVERIFY(seen.touched <= K || seen.builds.size() == 1);
            QVERIFY(seen.touched <= 1 + S);
        }
        QCOMPARE(world.builtCount(*arriving), FULL);
        QVERIFY(passes <= 2 * FULL);  // one wearer ahead: each change taken within 2 passes
        print(QString("R3b the same arrival beside a top with %1 under it moving every frame: built in %2 passes (alone: %3), "
                      "touched a pass at most %4, the top built %5 times; the pass %6")
                  .arg(S)
                  .arg(passes)
                  .arg(alonePasses)
                  .arg(mostTouched)
                  .arg(topBuilds)
                  .arg(textOf(figuresOf(times))));
    }
}

// R4: a hundred items the rule doesn't build (each N + 1 deep), while one built item moves every frame for 2 seconds;
// each move of a built item judges the hundred again, a few each pass
void WornItemsPassTests::aHundredItemsNotBuiltWhileABuiltOneMoves() {
    World world;
    auto wearer = world.arrive(1);
    QUuid parent = AVATAR_SELF_ID;
    for (int n = 0; n < N; ++n) {
        world.send(*wearer, itemID(1, n), parent, 0);
        parent = itemID(1, n);
    }
    const int NOT_BUILT = 100;
    for (int n = 0; n < NOT_BUILT; ++n) {
        world.send(*wearer, itemID(1, 0x100 + n), parent, 0);
    }
    const QUuid stand = itemID(1, 0x200);
    const QUuid moving = itemID(1, 0x201);
    world.send(*wearer, stand, AVATAR_SELF_ID, 0);
    world.send(*wearer, moving, AVATAR_SELF_ID, 0);
    world.settle();
    QCOMPARE(world.builtCount(*wearer), N + 2);

    const int FRAMES = 2 * FRAMES_A_SECOND;
    std::vector<double> times;
    int movesBuilt = 0;
    int builds = 0;
    for (int f = 1; f <= FRAMES; ++f) {
        world.send(*wearer, moving, f % 2 ? stand : AVATAR_SELF_ID, f);
        const Frame seen = world.frame();
        times.push_back(seen.passUs);
        builds += (int)seen.builds.size();
        movesBuilt += countOf(seen.builds, moving);
    }
    for (int n = 0; n < NOT_BUILT; ++n) {
        QVERIFY(!world.treeHas(*wearer, itemID(1, 0x100 + n)));
    }
    QCOMPARE(world.builtCount(*wearer), N + 2);
    QVERIFY(movesBuilt > 0);
    const Figures figures = figuresOf(times);
    print(QString("R4 %1 items not built (%2 deep) while a built item moves every frame for 2 s: the pass %3; "
                  "%4 us a second in all; the moves built %5 of %6, builds in all %7")
              .arg(NOT_BUILT)
              .arg(N + 1)
              .arg(textOf(figures))
              .arg(figures.sum / 2.0, 0, 'f', 1)
              .arg(movesBuilt)
              .arg(FRAMES)
              .arg(builds));
}

// R5: a full flat outfit taken off at once
void WornItemsPassTests::aFullOutfitTakenOffAtOnce() {
    World world;
    auto wearer = world.arrive(1);
    for (int n = 0; n < FULL; ++n) {
        world.send(*wearer, itemID(1, n), AVATAR_SELF_ID, 0);
    }
    world.settle();
    QCOMPARE(world.builtCount(*wearer), FULL);
    QCOMPARE((int)wearer->attached().size(), FULL);

    for (int n = 0; n < FULL; ++n) {
        world.takeOff(*wearer, itemID(1, n));
    }
    world.frame();  // its intake
    int passes = 0;
    int mostTouched = 0;
    std::vector<double> times;
    while (world.builtCount(*wearer) > 0 && passes < 4 * FULL) {
        const Frame seen = world.frame();
        ++passes;
        times.push_back(seen.passUs);
        mostTouched = std::max(mostTouched, seen.touched);
        QVERIFY(seen.builds.empty());
        QVERIFY(seen.touched <= K);
    }
    QCOMPARE(world.builtCount(*wearer), 0);
    QCOMPARE(passes, FULL / K);
    QCOMPARE(mostTouched, K);
    for (int n = 0; n < FULL; ++n) {
        QVERIFY(!world.entityOf(itemID(1, n)));
    }
    QVERIFY(wearer->attached().empty());
    QCOMPARE(world.settle(), 1);
    print(QString("R5 a full outfit of %1 taken off at once: gone in %2 passes, touched a pass at most %3; the pass %4")
              .arg(FULL)
              .arg(passes)
              .arg(mostTouched)
              .arg(textOf(figuresOf(times))));
}

// R6: a broom: a top, then 2 S items put under it one at a time (S are built, S aren't), then the top's new version
void WornItemsPassTests::aBroomOfSixteenThenItsTopChanged() {
    World world;
    auto wearer = world.arrive(1);
    const QUuid top = itemID(1, 0);
    world.send(*wearer, top, AVATAR_SELF_ID, 0);
    world.settle();
    for (int n = 1; n <= 2 * S; ++n) {
        world.send(*wearer, itemID(1, n), top, 0);
        world.settle();
    }
    QCOMPARE(world.builtCount(*wearer), 1 + S);
    for (int n = 1; n <= 2 * S; ++n) {
        QCOMPARE(world.treeHas(*wearer, itemID(1, n)), n <= S);
    }

    world.send(*wearer, top, AVATAR_SELF_ID, 1);  // the top's new version, on the same parent
    world.frame();                                // its intake
    const Frame seen = world.frame();
    QCOMPARE((int)seen.builds.size(), 1);
    QCOMPARE(seen.builds.front(), top);
    QCOMPARE(seen.touched, 1 + S);
    QCOMPARE(world.settle(), 1);
    QCOMPARE(world.builtCount(*wearer), 1 + S);
    print(QString("R6 a broom of %1 under one top (%2 built): the top's new version touched %3 in one pass of %4 us")
              .arg(2 * S)
              .arg(S)
              .arg(seen.touched)
              .arg(seen.passUs, 0, 'f', 1));
}

// R7: an item built at version A; B arrives and waits; A arrives again before B's turn, and the turn finds the version
// that is built; then B arrives again: B is built
void WornItemsPassTests::anItemBackToItsBuiltVersionIsBuiltAtItsNextChange() {
    World world;
    auto wearer = world.arrive(1);
    const QUuid item = itemID(1, 0);
    const QByteArray a = world.send(*wearer, item, AVATAR_SELF_ID, 0);
    world.settle();
    QCOMPARE(world.builtHash(*wearer, item), hashOfBytes(a));

    const QByteArray b = world.pack(*wearer, item, AVATAR_SELF_ID, 1);
    QVERIFY(hashOfBytes(a) != hashOfBytes(b));
    world.sendBytes(*wearer, item, AVATAR_SELF_ID, b);
    world.frame();  // its intake: B waits
    world.sendBytes(*wearer, item, AVATAR_SELF_ID, a);
    const Frame turn = world.frame();  // the turn reads A, the version that is built
    QVERIFY(!turn.lineWasEmpty);
    QVERIFY(turn.builds.empty());
    QCOMPARE(world.builtHash(*wearer, item), hashOfBytes(a));
    world.settle();

    world.sendBytes(*wearer, item, AVATAR_SELF_ID, b);
    world.settle();
    QCOMPARE(world.builtHash(*wearer, item), hashOfBytes(b));
    EntityItemPointer entity = world.entityOf(item);
    QVERIFY(entity);
    QVERIFY(glm::distance(entity->getLocalPosition(), glm::vec3(0.01f, 0.1f, 0.0f)) < 1.0e-5f);  // version 1's place
    print("R7 an item back to its built version before its turn, then changed again: the new version is built");
}

// R7: a built item's new version this app fails to build (it locks the item, which a visitor who can't edit the world
// can't do: the tree refuses the edit), beside an item moving every frame: it is tried once, and again only at its next
// version; the tree keeps the version it built
void WornItemsPassTests::aFailedItemIsReadAgainOnlyAtItsNextVersion() {
    World world;
    auto wearer = world.arrive(1);
    QVERIFY(!DependencyManager::get<NodeList>()->isAllowedEditor());
    const QUuid moving = itemID(1, 0);
    const QUuid failing = itemID(1, 1);
    world.send(*wearer, moving, AVATAR_SELF_ID, 0);
    world.send(*wearer, failing, AVATAR_SELF_ID, 0);
    world.settle();
    QCOMPARE(world.builtCount(*wearer), 2);

    std::vector<int> triesEachSecond(3, 0);
    int movingBuilt = 0;
    int version = 0;
    world.send(*wearer, failing, AVATAR_SELF_ID, 1, EntityTypes::Model, true);
    for (int f = 0; f < 3 * FRAMES_A_SECOND; ++f) {
        if (f == 2 * FRAMES_A_SECOND) {
            // its next version, still locked, in the third second
            world.send(*wearer, failing, AVATAR_SELF_ID, 2, EntityTypes::Model, true);
        }
        world.send(*wearer, moving, AVATAR_SELF_ID, ++version);  // the item beside it moves every frame
        const Frame seen = world.frame();
        triesEachSecond[f / FRAMES_A_SECOND] += countOf(seen.builds, failing);
        movingBuilt += countOf(seen.builds, moving);
    }
    QCOMPARE(triesEachSecond[0], 1);
    QCOMPARE(triesEachSecond[1], 0);
    QCOMPARE(triesEachSecond[2], 1);
    // each build takes the newest bytes, so an item sent before every pass is built every other frame
    QVERIFY(movingBuilt >= 3 * FRAMES_A_SECOND / 2 - 1);
    EntityItemPointer entity = world.entityOf(failing);
    QVERIFY(entity && !entity->getLocked());
    QVERIFY(glm::distance(entity->getLocalPosition(), glm::vec3(0.0f, 0.1f, 0.0f)) < 1.0e-5f);  // version 0's place

    // a version that leaves it unlocked is built
    world.send(*wearer, failing, AVATAR_SELF_ID, 3);
    world.settle();
    QCOMPARE(world.builtCount(*wearer), 2);
    QVERIFY(glm::distance(entity->getLocalPosition(), glm::vec3(0.03f, 0.1f, 0.0f)) < 1.0e-5f);  // version 3's place
    print(QString("R7 a built item's locked versions (refused here) beside one moving every frame: tried %1, %2 and %3 "
                  "times in seconds 1, 2 and 3 (its next version in the third); the moving item, sent every frame, "
                  "built %4 times in %5 frames")
              .arg(triesEachSecond[0])
              .arg(triesEachSecond[1])
              .arg(triesEachSecond[2])
              .arg(movingBuilt)
              .arg(3 * FRAMES_A_SECOND));
}

namespace {

const float NOT_FINITE[] = { std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                             std::numeric_limits<float>::quiet_NaN() };
const char* NOT_FINITE_NAMES[] = { "+infinity", "-infinity", "NaN" };

int countOf(const QByteArray& data, float marker) {
    const QByteArray bytes((const char*)&marker, sizeof(marker));
    return data.count(bytes);
}

// the bytes with their one marker float replaced by value (empty if the marker isn't there exactly once): the bytes a
// changed app could send, whatever the setters on the sending side keep
QByteArray replaced(QByteArray data, float marker, float value) {
    if (countOf(data, marker) != 1) {
        return QByteArray();
    }
    const int at = data.indexOf(QByteArray((const char*)&marker, sizeof(marker)));
    std::memcpy(data.data() + at, &value, sizeof(value));
    return data;
}

// an entity's own data, as a wearer's app packs it
QByteArray dataOf(EntityTypes::EntityType type, const QUuid& id, const EntityItemProperties& properties) {
    EntityItemPointer entity = EntityTypes::constructEntityItem(type, EntityItemID(id), properties);
    if (!entity) {
        return QByteArray();
    }
    OctreePacketData packetData(false, AvatarTraits::MAXIMUM_TRAIT_SIZE);
    EncodeBitstreamParams params;
    EntityTreeElementExtraEncodeDataPointer extra { nullptr };
    if (entity->appendEntityData(&packetData, params, extra) != OctreeElement::COMPLETED) {
        return QByteArray();
    }
    return QByteArray((const char*)packetData.getUncompressedData(), packetData.getUncompressedSize());
}

// what the intake does with an item's bytes before its rule: read them, then the check
struct Checked {
    bool read { false };
    bool finite { false };
    EntityItemProperties properties;
};
Checked check(const QUuid& id, const QByteArray& data) {
    Checked checked;
    checked.read = checked.properties.constructFromBuffer(reinterpret_cast<const unsigned char*>(data.constData()),
                                                          data.size());
    checked.finite = checked.read && wornItemNumbersFinite(checked.properties);
    return checked;
}

bool finite3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// one float of one entity type, made with a marker value; what the item holds once read; whether security named it as
// one the check must refuse for each of +infinity, -infinity, NaN (else: refused exactly when the item holds it)
struct Kind {
    const char* name;
    EntityTypes::EntityType type;
    float marker;
    std::function<void(EntityItemProperties&)> make;
    std::function<float(const EntityItemProperties&)> held;
    bool mustRefuse[3];
};

std::vector<Kind> kinds() {
    using P = EntityItemProperties;
    return {
        { "place (x)", EntityTypes::Box, 1234.567f,
          [](P& p) { p.setPosition(glm::vec3(1234.567f, 2.0f, 3.0f)); },
          [](const P& p) { return p.getPosition().x; }, { true, true, false } },
        { "registration point (z)", EntityTypes::Box, 0.3141593f,
          [](P& p) { p.setRegistrationPoint(glm::vec3(0.5f, 0.5f, 0.3141593f)); },
          [](const P& p) { return p.getRegistrationPoint().z; }, { true, true, true } },
        { "dimensions (y)", EntityTypes::Box, 0.2718282f,
          [](P& p) { p.setDimensions(glm::vec3(0.2f, 0.2718282f, 0.2f)); },
          [](const P& p) { return p.getDimensions().y; }, { true, false, false } },
        { "a light's intensity", EntityTypes::Light, 3.456789f,
          [](P& p) { p.setIntensity(3.456789f); },
          [](const P& p) { return p.getIntensity(); }, { true, true, true } },
        { "a model's animation fps (a property group)", EntityTypes::Model, 23.45678f,
          [](P& p) { p.getAnimation().setFPS(23.45678f); },
          [](const P& p) { return p.getAnimation().getFPS(); }, { true, true, true } },
        { "a model's animation frame (a property group)", EntityTypes::Model, 7.654321f,
          [](P& p) { p.getAnimation().setCurrentFrame(7.654321f); },
          [](const P& p) { return p.getAnimation().getCurrentFrame(); }, { true, true, true } },
        // the item's own setter clamps the start radius to 0 .. TREE_SCALE (ParticleEffectEntityItem::setRadiusStart),
        // so an infinity read there is held as one of those ends, a finite number the check passes; none named
        { "a particle effect's start radius (NaN = not set; clamped)", EntityTypes::ParticleEffect, 0.0123457f,
          [](P& p) { p.setRadiusStart(0.0123457f); },
          [](const P& p) { return p.getRadiusStart(); }, { false, false, false } },
        // the start colour's setter keeps what it is given: an infinity read there is held, and the check refuses it
        { "a particle effect's start colour (red) (NaN = not set)", EntityTypes::ParticleEffect, 0.4567891f,
          [](P& p) { p.setColorStart(glm::vec3(0.4567891f, 0.5f, 0.5f)); },
          [](const P& p) { return p.getColorStart().x; }, { true, true, false } },
    };
}

EntityItemProperties wornProperties(EntityTypes::EntityType type) {
    EntityItemProperties properties;
    properties.setType(type);
    properties.setName("worn item");
    properties.setEntityHostType(entity::HostType::AVATAR);
    properties.setPosition(glm::vec3(0.1f, 0.2f, 0.3f));
    properties.setDimensions(glm::vec3(0.2f));
    properties.setLastEdited(usecTimestampNow());
    return properties;
}

const QUuid CHECKED_ID("{e4430000-0000-0000-0000-0000000000c1}");

}  // namespace

// R9: versions of a built item holding a number that isn't finite where the item keeps it (its place as +infinity and
// -infinity, its registration point as NaN; the bytes a changed app could send) are refused whole at the intake: nothing
// of them is built and the item stays as its last version left it. A NaN place is dropped by the item's own setter as
// today (SpatiallyNestable keeps no NaN place), so that version holds only finite numbers and is built. Its next
// version is built at its own place.
void WornItemsPassTests::aVersionHoldingANumberNotFiniteIsNotBuilt() {
    World world;
    auto wearer = world.arrive(1);
    const QUuid item = itemID(1, 0);
    world.send(*wearer, item, AVATAR_SELF_ID, 0);
    world.settle();
    QCOMPARE(world.builtCount(*wearer), 1);
    EntityItemPointer entity = world.entityOf(item);
    QVERIFY(entity);
    const glm::vec3 builtPlace(0.0f, 0.1f, 0.0f);  // version 0's place
    QVERIFY(glm::distance(entity->getLocalPosition(), builtPlace) < 1.0e-5f);

    // its place's x is 0.01 x version (a marker found once in its bytes), or a marker registration point
    const float REGISTRATION_MARKER = 0.4142136f;
    struct Bad {
        const char* name;
        int version;
        bool registration;
        float value;
    };
    const Bad bad[] = { { "place +infinity", 37, false, NOT_FINITE[0] },
                        { "place -infinity", 38, false, NOT_FINITE[1] },
                        { "registration point NaN", 39, true, NOT_FINITE[2] } };
    for (const auto& b : bad) {
        const QByteArray sent = world.pack(*wearer, item, AVATAR_SELF_ID, b.version, EntityTypes::Model, false,
                                           [&](EntityItemProperties& p) {
                                               if (b.registration) {
                                                   p.setRegistrationPoint(glm::vec3(0.5f, 0.5f, REGISTRATION_MARKER));
                                               }
                                           });
        const QByteArray bytes = replaced(sent, b.registration ? REGISTRATION_MARKER : 0.01f * (float)b.version, b.value);
        QVERIFY2(!bytes.isEmpty(), b.name);
        world.sendBytes(*wearer, item, AVATAR_SELF_ID, bytes);
        world.settle();
        QCOMPARE(world.builtCount(*wearer), 1);
        QVERIFY(world.entityOf(item) == entity);
        QVERIFY2(glm::distance(entity->getLocalPosition(), builtPlace) < 1.0e-5f, b.name);
        QVERIFY2(finite3(entity->getRegistrationPoint()), b.name);
    }

    // a NaN place: the item's own setter keeps none, so the version is built and holds only finite numbers
    QByteArray nanPlace = replaced(world.pack(*wearer, item, AVATAR_SELF_ID, 40), 0.01f * (float)40, NOT_FINITE[2]);
    QVERIFY(!nanPlace.isEmpty());
    world.sendBytes(*wearer, item, AVATAR_SELF_ID, nanPlace);
    world.settle();
    QCOMPARE(world.builtCount(*wearer), 1);
    QVERIFY(finite3(entity->getLocalPosition()) && finite3(entity->getWorldPosition()));

    // its next version, every number finite, is built at its own place
    world.send(*wearer, item, AVATAR_SELF_ID, 41);
    world.settle();
    QCOMPARE(world.builtCount(*wearer), 1);
    QVERIFY(glm::distance(entity->getLocalPosition(), glm::vec3(0.01f * (float)41, 0.1f, 0.0f)) < 1.0e-5f);
    print(QString("R9 a built item's versions with its place +infinity and -infinity and its registration point NaN: "
                  "none built, the item kept its last place; a NaN place (dropped by the item's own setter) built with "
                  "finite numbers; its next finite version built at its own place"));
}

// R10: the check over what the reader keeps, for each kind and +infinity, -infinity and NaN: an item holding a number
// that isn't finite is refused, and an item the check passes holds only finite numbers there; the ones security named
// are refused; the particle effect's NaN ("not set") passes, and an infinity in a "not set" field is refused where the
// item holds it (the start colour) and held as a finite end where its setter clamps (the start radius). Each kind's
// bytes as made pass and read back the marker, so no row passes because the value never reached the reader.
void WornItemsPassTests::theCheckOverWhatTheReaderKeeps() {
    QStringList table;
    for (const auto& kind : kinds()) {
        EntityItemProperties properties = wornProperties(kind.type);
        kind.make(properties);
        const QByteArray data = dataOf(kind.type, CHECKED_ID, properties);
        QVERIFY2(countOf(data, kind.marker) == 1, kind.name);
        const Checked good = check(CHECKED_ID, data);
        QVERIFY2(good.read && good.finite && kind.held(good.properties) == kind.marker, kind.name);
        for (int n = 0; n < 3; n++) {
            const QString row = QString("%1 %2").arg(kind.name).arg(NOT_FINITE_NAMES[n]);
            const Checked checked = check(CHECKED_ID, replaced(data, kind.marker, NOT_FINITE[n]));
            QVERIFY2(checked.read, qPrintable(row + ": not read"));
            const float held = kind.held(checked.properties);
            const bool unset = kind.type == EntityTypes::ParticleEffect && std::isnan(held);
            QVERIFY2(checked.finite == (std::isfinite(held) || unset),
                     qPrintable(row + QString(": check %1, the item holds %2").arg(checked.finite).arg(held)));
            if (kind.mustRefuse[n]) {
                QVERIFY2(!checked.finite, qPrintable(row + ": passed"));
            }
            table << row + (checked.finite ? QString(": passed, the item holds %1").arg(held) : ": refused");
        }
    }
    print("R10 the check over what the reader keeps: " + table.join("; "));
}

// R11: an item of every type, with its default values, passes the check (a particle effect's "not set" values
// included), and so does a model with a long text near the largest worn item; the check's time for a model as the
// rows send it, a zone and a particle effect
void WornItemsPassTests::stockItemsOfEveryTypePassTheCheck() {
    const EntityTypes::EntityType TYPES[] = { EntityTypes::Box, EntityTypes::Sphere, EntityTypes::Shape,
        EntityTypes::Model, EntityTypes::Text, EntityTypes::Image, EntityTypes::Web, EntityTypes::ParticleEffect,
        EntityTypes::Line, EntityTypes::PolyLine, EntityTypes::Grid, EntityTypes::Gizmo, EntityTypes::Light,
        EntityTypes::Zone, EntityTypes::Material, EntityTypes::Terrain, EntityTypes::Track };
    for (auto type : TYPES) {
        const QByteArray data = dataOf(type, CHECKED_ID, wornProperties(type));
        QVERIFY2(!data.isEmpty(), qPrintable(EntityTypes::getEntityTypeName(type)));
        const Checked checked = check(CHECKED_ID, data);
        QVERIFY2(checked.read && checked.finite, qPrintable(EntityTypes::getEntityTypeName(type) + ": refused"));
    }
    EntityItemProperties big = wornProperties(EntityTypes::Model);
    big.setUserData(QString("{\"look\":\"%1\"}").arg(QString(30000, QChar('w'))));
    const QByteArray bigData = dataOf(EntityTypes::Model, CHECKED_ID, big);
    QVERIFY(bigData.size() > 30000);
    QVERIFY(check(CHECKED_ID, bigData).finite);

    // the check's time: a model, a zone and a particle effect with their defaults, and the 30 KB model (the most a
    // pass pays: MAX_WORN_ITEMS_TOUCHED_PER_PASS of these)
    QStringList times;
    for (int n = 0; n < 4; n++) {
        const EntityTypes::EntityType type =
            n == 1 ? EntityTypes::Zone : n == 2 ? EntityTypes::ParticleEffect : EntityTypes::Model;
        const QByteArray data = n == 3 ? bigData : dataOf(type, CHECKED_ID, wornProperties(type));
        const Checked read = check(CHECKED_ID, data);
        const int RUNS = 1000;
        int passed = 0;
        auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < RUNS; i++) {
            passed += wornItemNumbersFinite(read.properties) ? 1 : 0;
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / RUNS;
        QCOMPARE(passed, RUNS);
        // the read it follows (constructFromBuffer), timed the same way, so the check reads as a multiple of it
        int readOK = 0;
        start = std::chrono::steady_clock::now();
        for (int i = 0; i < RUNS; i++) {
            EntityItemProperties again;
            readOK += again.constructFromBuffer(reinterpret_cast<const unsigned char*>(data.constData()), data.size()) ? 1 : 0;
        }
        const double readUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / RUNS;
        QCOMPARE(readOK, RUNS);
        times << QString("%1 (%2 bytes): check %3 us, read %4 us")
                     .arg(EntityTypes::getEntityTypeName(type))
                     .arg(data.size())
                     .arg(us, 0, 'f', 1)
                     .arg(readUs, 0, 'f', 1);
    }
    print("R11 every type's defaults and a 30 KB model pass the check; its time an item: " + times.join(", "));
}

// R12: the check's list (WornItemNumbers.h) covers every float-holding property a reader carries: each
// READ_ENTITY_PROPERTY line in libraries/entities' sources (the entity readers that fill a read item, the edit decoder
// and the property groups' decoders) whose type holds a float names a property the list has. A property added later
// without a line in the list fails here. Every line of a .cpp or .h there that names a READ_ENTITY_PROPERTY macro,
// outside a #define and a // comment line, must be one this reads (a call split over lines or behind other code fails),
// so no reader line is passed over.
void WornItemsPassTests::theListCoversEveryNumberAReaderCarries() {
    const QDir entities(QFileInfo(QStringLiteral(WORN_ITEMS_SOURCE)).absolutePath() + "/../../../libraries/entities/src");
    QVERIFY2(entities.exists(), qPrintable(entities.path()));
    QSet<QString> listed;
    for (const auto& field : wornItemNumberFields()) {
        listed.insert(QString(field.name));
    }
    QCOMPARE(listed.size(), (int)wornItemNumberFields().size());  // no property twice
    const QRegularExpression macro(
        R"RX(^\s*READ_ENTITY_PROPERTY(?:_NAN_UNSET|_TO_PROPERTIES|_TO_PROPERTIES_NAN_UNSET|_FROM_EDIT)?\(\s*(PROP_\w+)\s*,\s*([^,]+?)\s*,)RX");
    const QRegularExpression define(R"RX(^\s*#\s*(?:define|undef)\b)RX");
    const auto floatHolding = [](QString type) {
        type.remove(' ');
        if (type.contains("u8vec")) {
            return false;
        }
        for (const char* part : { "float", "double", "vec2", "vec3", "vec4", "quat", "AACube", "mat" }) {
            if (type.contains(part)) {
                return true;
            }
        }
        return false;
    };
    int lines = 0;
    int floatLines = 0;
    QSet<QString> carried;
    QStringList missing;
    QStringList unread;
    for (const QString& file : entities.entryList({ "*.cpp", "*.h" }, QDir::Files)) {
        QFile source(entities.filePath(file));
        QVERIFY2(source.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(file));
        bool inDefine = false;
        int lineNumber = 0;
        for (const QString& text : QString::fromUtf8(source.readAll()).split('\n')) {
            lineNumber++;
            if (inDefine || define.match(text).hasMatch()) {
                inDefine = text.trimmed().endsWith('\\');  // a #define's lines run on while each ends in a backslash
                continue;
            }
            if (!text.contains("READ_ENTITY_PROPERTY") || text.trimmed().startsWith("//")) {
                continue;
            }
            const QRegularExpressionMatch match = macro.match(text);
            if (!match.hasMatch()) {
                unread << QString("%1:%2").arg(file).arg(lineNumber);
                continue;
            }
            lines++;
            if (!floatHolding(match.captured(2))) {
                continue;
            }
            floatLines++;
            carried.insert(match.captured(1));
            if (!listed.contains(match.captured(1))) {
                missing << QString("%1: %2 (%3)").arg(file, match.captured(1), match.captured(2));
            }
        }
    }
    QVERIFY2(lines > 300, qPrintable(QString("only %1 reader lines found").arg(lines)));  // the scan found the readers
    QVERIFY2(unread.isEmpty(),
             qPrintable("lines naming a READ_ENTITY_PROPERTY macro this can't read: " + unread.join(", ")));
    QVERIFY2(missing.isEmpty(), qPrintable("float-holding properties a reader carries, not in the list: " + missing.join(", ")));
    QStringList notRead;
    for (const QString& name : listed) {
        if (!carried.contains(name)) {
            notRead << name;
        }
    }
    notRead.sort();
    print(QString("R12 %1 READ_ENTITY_PROPERTY lines in libraries/entities (.cpp, .h), none it can't read; %2 "
                  "float-holding, naming %3 properties: all in the list of %4; listed but read by none: %5")
              .arg(lines)
              .arg(floatLines)
              .arg(carried.size())
              .arg(listed.size())
              .arg(notRead.isEmpty() ? QString("none") : notRead.join(" ")));
}

// R8: one build's time (the pass that builds it: decode, rule, tree) on an avatar wearing 16, 64 and a full outfit: an
// item added, ten times, and an item's new version, about twenty times
void WornItemsPassTests::aBuildsTimeBesideSixteenSixtyFourAndAFullOutfit() {
    for (const int worn : { 16, 64, FULL }) {
        World world;
        auto wearer = world.arrive(1);
        for (int n = 0; n < worn - 1; ++n) {
            world.send(*wearer, itemID(1, n), AVATAR_SELF_ID, 0);
        }
        world.settle();
        QCOMPARE(world.builtCount(*wearer), worn - 1);

        const QUuid added = itemID(1, worn - 1);
        std::vector<double> adds;
        for (int k = 0; k < 10; ++k) {
            world.send(*wearer, added, AVATAR_SELF_ID, k);
            world.frame();  // its intake
            const Frame seen = world.frame();
            QCOMPARE((int)seen.builds.size(), 1);
            QCOMPARE(seen.builds.front(), added);
            adds.push_back(seen.passUs);
            world.takeOff(*wearer, added);
            world.settle();
        }
        world.send(*wearer, added, AVATAR_SELF_ID, 0);
        world.settle();
        QCOMPARE(world.builtCount(*wearer), worn);

        std::vector<double> versions;
        for (int f = 1; f <= 40; ++f) {
            world.send(*wearer, itemID(1, 0), AVATAR_SELF_ID, f);
            const Frame seen = world.frame();
            if (seen.builds.size() == 1) {
                versions.push_back(seen.passUs);
            }
        }
        QVERIFY(versions.size() >= 19);
        print(QString("R8 one build with %1 worn on one avatar: an item added %2; a new version %3")
                  .arg(worn)
                  .arg(textOf(figuresOf(adds)))
                  .arg(textOf(figuresOf(versions))));
    }
}

namespace {

// a world entity in the app's tree, as the world's server sends one (a visitor's app adds one only from there; the tree
// takes it here as a local world's does)
bool addWorldEntity(World& world, const QUuid& id) {
    EntityItemProperties box;
    box.setType(EntityTypes::Box);
    box.setEntityHostType(entity::HostType::DOMAIN);
    box.setCreated(usecTimestampNow());
    box.setDimensions(glm::vec3(1.0f));
    EntityItemPointer added;
    world.tree->setIsServerlessMode(true);
    world.tree->withWriteLock([&] { added = world.tree->addEntity(EntityItemID(id), box); });
    world.tree->setIsServerlessMode(false);
    return (bool)added;
}

}

// R13: another person's avatar wears only the types on the worn-item rules' list (AvatarEntityRules.h): one item of each
// type, worn on the wearer; the ones on the list are built, the others aren't; the others' versions sent again aren't
// read again (their intake finds them taken, and the next pass has no one in line)
void WornItemsPassTests::onlyTypesOnTheListAreBuilt() {
    World world;
    auto wearer = world.arrive(1);
    struct Case {
        EntityTypes::EntityType type;
        bool worn;
    };
    const Case CASES[] = { { EntityTypes::Box, true },       { EntityTypes::Sphere, true },
                           { EntityTypes::Shape, true },     { EntityTypes::Model, true },
                           { EntityTypes::Text, true },      { EntityTypes::Image, true },
                           { EntityTypes::Web, true },       { EntityTypes::ParticleEffect, true },
                           { EntityTypes::PolyLine, true },  { EntityTypes::Material, true },
                           { EntityTypes::Line, false },     { EntityTypes::Grid, false },
                           { EntityTypes::Gizmo, false },    { EntityTypes::Light, false },
                           { EntityTypes::Zone, false },     { EntityTypes::Terrain, false },
                           { EntityTypes::Track, false } };
    QHash<QUuid, QByteArray> sent;
    int n = 0;
    for (const Case& c : CASES) {
        const QUuid item = itemID(1, n++);
        const QByteArray bytes = world.send(*wearer, item, AVATAR_SELF_ID, 0, c.type);
        QVERIFY2(!bytes.isEmpty(), qPrintable(EntityTypes::getEntityTypeName(c.type)));
        sent.insert(item, bytes);
    }
    QVERIFY(world.settle() <= 4000);
    n = 0;
    int built = 0;
    int notBuilt = 0;
    for (const Case& c : CASES) {
        const QUuid item = itemID(1, n++);
        QVERIFY2(world.treeHas(*wearer, item) == c.worn, qPrintable(EntityTypes::getEntityTypeName(c.type)));
        QVERIFY2(c.worn || !world.entityOf(item), qPrintable(EntityTypes::getEntityTypeName(c.type)));
        built += c.worn ? 1 : 0;
        notBuilt += c.worn ? 0 : 1;
    }
    QCOMPARE(world.builtCount(*wearer), built);

    n = 0;
    for (const Case& c : CASES) {
        const QUuid item = itemID(1, n++);
        if (!c.worn) {
            world.sendBytes(*wearer, item, AVATAR_SELF_ID, sent.value(item));
        }
    }
    const Frame intake = world.frame();
    QCOMPARE((int)intake.intakeUs.size(), 1);
    const Frame next = world.frame();
    QVERIFY(next.lineWasEmpty);
    print(QString("R13 one item of each type on the wearer: %1 on the list built, %2 others not; the others sent again "
                  "aren't read again")
              .arg(built)
              .arg(notBuilt));
}

// R14: a built Box whose next version is a Sphere (a shape's type follows its shape) is built as the Sphere, in place;
// one whose next version claims another kind of entity (Text) under its id is removed, with the built item under it
// (which waits for it), and that version isn't built; its next version, Text again, is built as a new item, and the item
// under it with it
void WornItemsPassTests::aBuiltItemWhoseTypeChangesIsRemoved() {
    World world;
    auto wearer = world.arrive(1);
    const QUuid top = itemID(1, 0);
    const QUuid under = itemID(1, 1);
    world.send(*wearer, top, AVATAR_SELF_ID, 0, EntityTypes::Box);
    world.send(*wearer, under, top, 0);
    world.settle();
    QVERIFY(world.treeHas(*wearer, top));
    QVERIFY(world.treeHas(*wearer, under));
    EntityItemPointer box = world.entityOf(top);

    const QByteArray sphere = world.send(*wearer, top, AVATAR_SELF_ID, 1, EntityTypes::Sphere);
    world.settle();
    QCOMPARE(world.builtHash(*wearer, top), hashOfBytes(sphere));
    QVERIFY(world.entityOf(top) == box);
    QVERIFY(box->getType() == EntityTypes::Sphere);
    QVERIFY(world.treeHas(*wearer, under));

    world.send(*wearer, top, AVATAR_SELF_ID, 2, EntityTypes::Text);
    world.settle();
    QVERIFY(!world.entityOf(top));
    QVERIFY(!world.entityOf(under));
    QCOMPARE(world.builtCount(*wearer), 0);

    world.send(*wearer, top, AVATAR_SELF_ID, 3, EntityTypes::Text);
    world.settle();
    EntityItemPointer text = world.entityOf(top);
    QVERIFY(text && text->isAvatarEntityOf(wearer->getID()));
    QVERIFY(text->getType() == EntityTypes::Text);
    QVERIFY(world.treeHas(*wearer, under));
    QCOMPARE(world.builtCount(*wearer), 2);
    print("R14 a built Box whose next version is a Sphere: built in place as the Sphere; then Text under its id: removed "
          "with the item under it; Text's next version is built, and the item under it again");
}

// R15: a version that would play a part physics runs on this computer isn't built: a vehicle of any kind (one added
// later too), a wheel, a moving frame (its property or its userData marker), a car on a track. One that only seems to (a
// vehicle type "none", a userData key that isn't the marker, the marker false) is built. A built item whose next version
// is an airship is removed
void WornItemsPassTests::aVehicleAFrameOrATrackCarIsNotBuilt() {
    World world;
    auto wearer = world.arrive(1);
    using Set = std::function<void(EntityItemProperties&)>;
    struct Case {
        const char* what;
        Set set;
        bool built;
    };
    const QUuid TRACK("{7a000000-0000-4000-8000-000000000001}");
    const std::vector<Case> CASES = {
        { "a wheeled vehicle", [](EntityItemProperties& p) { p.getVehicle().setType("wheeled"); }, false },
        { "a wheel", [](EntityItemProperties& p) { p.getVehicle().setType("wheel"); }, false },
        { "an aircraft", [](EntityItemProperties& p) { p.getVehicle().setType("aircraft"); }, false },
        { "a vehicle kind added later", [](EntityItemProperties& p) { p.getVehicle().setType("hovercraft"); }, false },
        { "a moving frame", [](EntityItemProperties& p) { p.setFrame(true); }, false },
        { "a frame by its userData marker", [](EntityItemProperties& p) { p.setUserData("{\"frame\": true}"); }, false },
        { "a car on a track", [&TRACK](EntityItemProperties& p) { p.setTrackID(TRACK); }, false },
        { "vehicle type none", [](EntityItemProperties& p) { p.getVehicle().setType("none"); }, true },
        { "a userData key that isn't the marker",
          [](EntityItemProperties& p) { p.setUserData("{\"frameName\": \"deck\"}"); }, true },
        { "the userData marker false", [](EntityItemProperties& p) { p.setUserData("{\"frame\": false}"); }, true },
    };
    int n = 0;
    for (const Case& c : CASES) {
        const QUuid item = itemID(1, n++);
        const QByteArray bytes = world.pack(*wearer, item, AVATAR_SELF_ID, 0, EntityTypes::Model, false, c.set);
        QVERIFY2(!bytes.isEmpty(), c.what);
        world.sendBytes(*wearer, item, AVATAR_SELF_ID, bytes);
    }
    world.settle();
    n = 0;
    QStringList notBuilt;
    for (const Case& c : CASES) {
        const QUuid item = itemID(1, n++);
        QVERIFY2(world.treeHas(*wearer, item) == c.built, c.what);
        QVERIFY2(c.built || !world.entityOf(item), c.what);
        if (!c.built) {
            notBuilt << c.what;
        }
    }

    const QUuid later = itemID(1, 0x40);
    world.send(*wearer, later, AVATAR_SELF_ID, 0);
    world.settle();
    QVERIFY(world.treeHas(*wearer, later));
    world.sendBytes(*wearer, later, AVATAR_SELF_ID,
                    world.pack(*wearer, later, AVATAR_SELF_ID, 1, EntityTypes::Model, false,
                               [](EntityItemProperties& p) { p.getVehicle().setType("airship"); }));
    world.settle();
    QVERIFY(!world.entityOf(later));
    print("R15 not built: " + notBuilt.join(", ") + "; built: the three that only seem to; a built item whose next "
          "version is an airship: removed");
}

// R16: another person's worn item sits only on its wearer, on no parent or on one of the wearer's own items. One on a
// world entity, on another avatar or on an id that is nothing here isn't built (it waits for that id to be built as one
// of the wearer's items, which it never is); one on the wearer, on no parent or on one of its built items is. A refused
// one moved onto the wearer is built; a built one moved onto the world entity is removed with the item under it, and
// both are built again when it moves back
void WornItemsPassTests::aWornItemSitsOnlyOnItsWearerOrItsOwnItems() {
    World world;
    auto wearer = world.arrive(1);
    auto other = world.arrive(2);
    const QUuid worldEntity("{70000000-0000-4000-8000-000000000001}");
    QVERIFY(addWorldEntity(world, worldEntity));

    const QUuid onWorld = itemID(1, 0);
    const QUuid onOther = itemID(1, 1);
    const QUuid onNothing = itemID(1, 2);
    const QUuid onWearer = itemID(1, 3);
    const QUuid onNoParent = itemID(1, 4);
    const QUuid onOwn = itemID(1, 5);
    world.send(*wearer, onWorld, worldEntity, 0);
    world.send(*wearer, onOther, other->getID(), 0);
    world.send(*wearer, onNothing, QUuid("{70000000-0000-4000-8000-0000000000ff}"), 0);
    world.send(*wearer, onWearer, AVATAR_SELF_ID, 0);
    world.send(*wearer, onNoParent, QUuid(), 0);
    world.send(*wearer, onOwn, onWearer, 0);
    world.settle();
    QVERIFY(!world.entityOf(onWorld));
    QVERIFY(!world.entityOf(onOther));
    QVERIFY(!world.entityOf(onNothing));
    QVERIFY(world.treeHas(*wearer, onWearer));
    QVERIFY(world.treeHas(*wearer, onNoParent));
    QVERIFY(world.treeHas(*wearer, onOwn));
    QCOMPARE(world.builtCount(*wearer), 3);
    // the world entity is the world's still
    EntityItemPointer worldBox = world.entityOf(worldEntity);
    QVERIFY(worldBox && !worldBox->isAvatarEntity());

    world.send(*wearer, onWorld, AVATAR_SELF_ID, 1);
    world.settle();
    QVERIFY(world.treeHas(*wearer, onWorld));

    world.send(*wearer, onWearer, worldEntity, 1);
    world.settle();
    QVERIFY(!world.entityOf(onWearer));
    QVERIFY(!world.entityOf(onOwn));

    world.send(*wearer, onWearer, AVATAR_SELF_ID, 2);
    world.settle();
    QVERIFY(world.treeHas(*wearer, onWearer));
    QVERIFY(world.treeHas(*wearer, onOwn));
    QCOMPARE(world.builtCount(*wearer), 4);
    print("R16 items on a world entity, on another avatar and on an id that is nothing here: not built; on the wearer, "
          "on no parent and on a built item: built; one moved onto the wearer: built; a built one moved onto the world "
          "entity: removed with the item under it, both built again when it moves back");
}

// R17: a Material sits on its wearer or on one of the wearer's built items that isn't a Material: one on no parent or on
// a built Material isn't built; one on the wearer or on a built Box is. One sent before the Box it sits on (in an earlier
// frame) waits for it, and is built when the Box is
void WornItemsPassTests::aMaterialSitsOnItsWearerOrAWornItemThatIsntAMaterial() {
    World world;
    auto wearer = world.arrive(1);
    const QUuid box = itemID(1, 0);
    const QUuid onNoParent = itemID(1, 1);
    const QUuid onWearer = itemID(1, 2);
    const QUuid onBox = itemID(1, 3);
    const QUuid onMaterial = itemID(1, 4);
    world.send(*wearer, box, AVATAR_SELF_ID, 0, EntityTypes::Box);
    world.send(*wearer, onNoParent, QUuid(), 0, EntityTypes::Material);
    world.send(*wearer, onWearer, AVATAR_SELF_ID, 0, EntityTypes::Material);
    world.send(*wearer, onBox, box, 0, EntityTypes::Material);
    world.send(*wearer, onMaterial, onWearer, 0, EntityTypes::Material);
    world.settle();
    QVERIFY(world.treeHas(*wearer, box));
    QVERIFY(!world.entityOf(onNoParent));
    QVERIFY(world.treeHas(*wearer, onWearer));
    QVERIFY(world.treeHas(*wearer, onBox));
    QVERIFY(!world.entityOf(onMaterial));

    const QUuid lateBox = itemID(1, 5);
    const QUuid early = itemID(1, 6);
    world.send(*wearer, early, lateBox, 0, EntityTypes::Material);
    world.settle();  // its intake and its turn: lateBox is nothing here yet
    QVERIFY(!world.entityOf(early));
    world.send(*wearer, lateBox, AVATAR_SELF_ID, 0, EntityTypes::Box);
    world.settle();
    QVERIFY(world.treeHas(*wearer, lateBox));
    QVERIFY(world.treeHas(*wearer, early));
    QCOMPARE(world.builtCount(*wearer), 5);
    print("R17 Materials: on no parent and on a built Material not built; on the wearer and on a built Box built; one "
          "sent a frame before its Box waits and is built with it");
}

// R18: the stand-in's time in a turn (versionHasPhysicsRole, AvatarEntityRules.h). A version whose userData holds the
// word "frame" without being a frame (here a keyframe) builds a stand-in for every version. A Model and a Box, each with
// 4 KB of userData, read from the bytes a wearer's app sends, asked 1,000 times each; beside them the same version
// without the word (no stand-in) and the version's read (constructFromBuffer), for scale. performance's line: the
// stand-in's middle under 30 us
void WornItemsPassTests::theStandInsTimeATurn() {
    QStringList times;
    for (const EntityTypes::EntityType type : { EntityTypes::Model, EntityTypes::Box }) {
        const QString filler(4000, QChar('w'));
        EntityItemProperties withWord = wornProperties(type);
        withWord.setUserData(QString("{\"animation\":\"keyframe\",\"look\":\"%1\"}").arg(filler));
        EntityItemProperties withoutWord = wornProperties(type);
        withoutWord.setUserData(QString("{\"animation\":\"still\",\"look\":\"%1\"}").arg(filler));
        const QByteArray data = dataOf(type, CHECKED_ID, withWord);
        const Checked read = check(CHECKED_ID, data);
        const Checked plain = check(CHECKED_ID, dataOf(type, CHECKED_ID, withoutWord));
        QVERIFY(read.read && plain.read);
        QVERIFY(read.properties.getUserData().size() > 4000);
        QVERIFY(avatar_entity_rules::mayHavePhysicsRole(read.properties));
        QVERIFY(!avatar_entity_rules::mayHavePhysicsRole(plain.properties));

        const int RUNS = 1000;
        std::vector<double> standIns;
        std::vector<double> noStandIns;
        std::vector<double> reads;
        int roles = 0;
        for (int i = 0; i < RUNS; ++i) {
            auto start = Clock::now();
            roles += avatar_entity_rules::versionHasPhysicsRole(read.properties) ? 1 : 0;
            standIns.push_back(microsecondsSince(start));
            start = Clock::now();
            roles += avatar_entity_rules::versionHasPhysicsRole(plain.properties) ? 1 : 0;
            noStandIns.push_back(microsecondsSince(start));
            EntityItemProperties again;
            start = Clock::now();
            const bool readOK =
                again.constructFromBuffer(reinterpret_cast<const unsigned char*>(data.constData()), data.size());
            reads.push_back(microsecondsSince(start));
            QVERIFY(readOK);
        }
        QCOMPARE(roles, 0);
        times << QString("%1 (%2 bytes): stand-in %3; no stand-in %4; the read %5")
                     .arg(EntityTypes::getEntityTypeName(type))
                     .arg(data.size())
                     .arg(textOf(figuresOf(standIns)))
                     .arg(textOf(figuresOf(noStandIns)))
                     .arg(textOf(figuresOf(reads)));
    }
    print("R18 a version with 4 KB of userData holding \"frame\" (not a frame), asked whether it plays a physics part "
          "(line: the stand-in's median under 30 us): " + times.join("; "));
}

// R19: nor is one built on this computer's own avatar (its session id), on another wearer's built item, or under one of
// the wearer's refused items (a worn Zone); the wearer's item beside them is
void WornItemsPassTests::aWornItemOnTheViewerOnAnotherWearersItemOrUnderARefusedOneIsNotBuilt() {
    World world;
    auto wearer = world.arrive(1);
    auto otherWearer = world.arrive(2);
    auto viewer = world.arrive(9);  // this computer's own avatar, found by its session id as the app finds it
    auto nodeList = DependencyManager::get<NodeList>();
    const QUuid sessionBefore = nodeList->getSessionUUID();
    nodeList->setSessionUUID(viewer->getID());

    const QUuid othersItem = itemID(2, 0);
    world.send(*otherWearer, othersItem, AVATAR_SELF_ID, 0);
    const QUuid onViewer = itemID(1, 0);
    const QUuid onOthersItem = itemID(1, 1);
    const QUuid zone = itemID(1, 2);
    const QUuid underZone = itemID(1, 3);
    const QUuid beside = itemID(1, 4);
    world.send(*wearer, onViewer, viewer->getID(), 0);
    world.send(*wearer, onOthersItem, othersItem, 0);
    world.send(*wearer, zone, AVATAR_SELF_ID, 0, EntityTypes::Zone);
    world.send(*wearer, underZone, zone, 0, EntityTypes::Box);
    world.send(*wearer, beside, AVATAR_SELF_ID, 0);
    world.settle();
    nodeList->setSessionUUID(sessionBefore);

    QVERIFY(world.treeHas(*otherWearer, othersItem));
    QVERIFY(!world.entityOf(onViewer));
    QVERIFY(!world.entityOf(onOthersItem));
    QVERIFY(!world.entityOf(zone));
    QVERIFY(!world.entityOf(underZone));
    QVERIFY(world.treeHas(*wearer, beside));
    QCOMPARE(world.builtCount(*wearer), 1);
    print("R19 items on this computer's own avatar, on another wearer's built item and under a refused Zone: not "
          "built; the one beside them on the wearer: built");
}

// R20: another avatar's worn items never collide or fall on this computer, whatever a version says: a Box sent
// collidable and dynamic, one on the wearer and one with no parent, is built collisionless and not dynamic; their next
// versions, collidable and dynamic again, keep them so
void WornItemsPassTests::anotherAvatarsWornItemsNeverCollide() {
    World world;
    auto wearer = world.arrive(1);
    const auto collidable = [](EntityItemProperties& p) {
        p.setCollisionless(false);
        p.setDynamic(true);
    };
    const QUuid onWearer = itemID(1, 0);
    const QUuid noParent = itemID(1, 1);
    for (int version = 0; version < 2; ++version) {
        for (const QUuid& item : { onWearer, noParent }) {
            const QUuid parent = item == onWearer ? AVATAR_SELF_ID : QUuid();
            const QByteArray bytes = world.pack(*wearer, item, parent, version, EntityTypes::Box, false, collidable);
            // the bytes say collidable and dynamic
            EntityItemProperties sent;
            QVERIFY(sent.constructFromBuffer(reinterpret_cast<const unsigned char*>(bytes.constData()), bytes.size()));
            QVERIFY(!sent.getCollisionless());
            QVERIFY(sent.getDynamic());
            world.sendBytes(*wearer, item, parent, bytes);
        }
        world.settle();
        for (const QUuid& item : { onWearer, noParent }) {
            EntityItemPointer entity = world.entityOf(item);
            QVERIFY(entity && entity->isAvatarEntityOf(wearer->getID()));
            QVERIFY(entity->getCollisionless());
            QVERIFY(!entity->getDynamic());
        }
    }
    print("R20 a Box sent collidable and dynamic, on the wearer and with no parent, two versions each: built "
          "collisionless and not dynamic every time");
}
