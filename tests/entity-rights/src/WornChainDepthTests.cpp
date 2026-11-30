//
//  WornChainDepthTests.cpp
//  tests/entity-rights/src
//
//  How far one avatar's worn items may stack: which changes WornChainDepth lets in beside the items already accepted,
//  the same answer for the avatar mixer, the wearer's own app and every app that shows the wearer.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornChainDepthTests.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <utility>
#include <vector>

#include <AccountManager.h>
#include <AddressManager.h>
#include <EntityItemProperties.h>
#include <EntitySimulation.h>
#include <EntityTree.h>
#include <EntityTypes.h>
#include <NodeList.h>
#include <SharedUtil.h>
#include <SpatialParentFinder.h>
#include <WornChainDepth.h>

QTEST_GUILESS_MAIN(WornChainDepthTests)

namespace {

class TreeParentFinder : public SpatialParentFinder {
public:
    SpatiallyNestableWeakPointer find(QUuid parentID, bool& success, SpatialParentTree* entityTree) const override {
        SpatiallyNestablePointer found = entityTree ? entityTree->findByID(parentID) : SpatiallyNestablePointer();
        success = found != nullptr;
        return found;
    }
};

class QuietSimulation : public EntitySimulation {
public:
    void queueEraseDomainEntity(const QUuid& id) const override {}
};

const int N = MAX_WORN_CHAIN_DEPTH;
const int S = MAX_WORN_ITEMS_UNDER_ONE;
const QUuid WEARER("{b1000000-0000-4000-8000-00000000000a}");
const QUuid OTHER_WEARER("{b1000000-0000-4000-8000-00000000000b}");

// item n of set s (s from 1 to 9)
QUuid item(int set, int n) {
    return QUuid(QString("{e") + QString::number(set) + "000000-0000-4000-8000-" +
                 QString("%1").arg(n, 12, 16, QChar('0')) + "}");
}

QString nameOf(WornFit fit) {
    switch (fit) {
        case WornFit::Fits:
            return "Fits";
        case WornFit::WaitsForParent:
            return "WaitsForParent";
        case WornFit::TooDeep:
            return "TooDeep";
        case WornFit::TooMany:
            return "TooMany";
    }
    return "?";
}

// one wearer's accepted items, as a caller keeps them
struct Worn {
    QHash<QUuid, QUuid> parents;

    QString judge(const QUuid& id, const QUuid& parent, const WornOutsideParent& outside = nullptr) const {
        return nameOf(judgeWornChange(WEARER, id, parent, acceptedWornItemsOf(parents), outside));
    }
    // judged, and accepted when it fits
    QString wear(const QUuid& id, const QUuid& parent, const WornOutsideParent& outside = nullptr) {
        const QString fit = judge(id, parent, outside);
        if (fit == "Fits") {
            parents.insert(id, parent);
        }
        return fit;
    }
    int under(const QUuid& id) const {
        int count = 0, levels = 0;
        acceptedWornItemsOf(parents).under(id, count, levels);
        return count;
    }
};

// versions in the order they arrive, each judged when it arrives and again while it waits for its parent; one that
// doesn't fit is let go (it would come back only with a new version)
Worn acceptInOrder(const std::vector<std::pair<QUuid, QUuid>>& versions) {
    Worn worn;
    std::vector<std::pair<QUuid, QUuid>> waiting;
    for (const auto& version : versions) {
        waiting.push_back(version);
        bool changed = true;
        while (changed) {
            changed = false;
            std::vector<std::pair<QUuid, QUuid>> still;
            for (const auto& waits : waiting) {
                const QString fit = worn.wear(waits.first, waits.second);
                if (fit == "Fits") {
                    changed = true;
                } else if (fit == "WaitsForParent") {
                    still.push_back(waits);
                }
            }
            waiting.swap(still);
        }
    }
    return worn;
}

} // namespace

void WornChainDepthTests::initTestCase() {
    // the write-lock row's tree finds parents through the node list's dependencies
    DependencyManager::set<AccountManager>();
    DependencyManager::set<AddressManager>();
    DependencyManager::set<NodeList>(NodeType::Agent, INVALID_PORT);
    DependencyManager::set<SpatialParentFinder, TreeParentFinder>();
}

void WornChainDepthTests::theLimitsAreFourDeepAndEightUnderOne() {
    QCOMPARE(N, 4);
    QCOMPARE(S, 8);
}

void WornChainDepthTests::aLineOfFourFitsAndTheFifthIsTooDeep() {
    Worn worn;
    QUuid above = WEARER;
    for (int i = 1; i <= N; ++i) {
        QCOMPARE(worn.wear(item(1, i), above), QString("Fits"));
        above = item(1, i);
    }
    QCOMPARE(worn.wear(item(1, N + 1), above), QString("TooDeep"));
    QVERIFY(!worn.parents.contains(item(1, N + 1)));

    // a second line on the second item counts on its own
    QCOMPARE(worn.wear(item(1, 20), item(1, 2)), QString("Fits"));   // 3 deep
    QCOMPARE(worn.wear(item(1, 21), item(1, 20)), QString("Fits"));  // 4 deep
    QCOMPARE(worn.wear(item(1, 22), item(1, 21)), QString("TooDeep"));
}

void WornChainDepthTests::theSelfIdAndNoParentStandForTheWearer() {
    for (const QUuid& top : { AVATAR_SELF_ID, QUuid(), WEARER }) {
        Worn worn;
        QUuid above = top;
        for (int i = 1; i <= N; ++i) {
            QCOMPARE(worn.wear(item(2, i), above), QString("Fits"));
            above = item(2, i);
        }
        QCOMPARE(worn.judge(item(2, N + 1), above), QString("TooDeep"));
    }
}

void WornChainDepthTests::eightUnderOneFitAndTheNinthIsTooMany() {
    // flat: eight on one item fit, the ninth doesn't
    Worn flat;
    const QUuid top = item(3, 1);
    QCOMPARE(flat.wear(top, WEARER), QString("Fits"));
    for (int i = 0; i < S; ++i) {
        QCOMPARE(flat.wear(item(3, 100 + i), top), QString("Fits"));
    }
    QCOMPARE(flat.under(top), S);
    QCOMPARE(flat.wear(item(3, 100 + S), top), QString("TooMany"));

    // a stack: a line of three under the top and five more on it make eight; a ninth on the top or deeper is too many
    Worn stack;
    const QUuid y = item(3, 2), y1 = item(3, 3), y2 = item(3, 4), y3 = item(3, 5);
    QCOMPARE(stack.wear(y, WEARER), QString("Fits"));
    QCOMPARE(stack.wear(y1, y), QString("Fits"));
    QCOMPARE(stack.wear(y2, y1), QString("Fits"));
    QCOMPARE(stack.wear(y3, y2), QString("Fits"));
    for (int i = 0; i < S - 3; ++i) {
        QCOMPARE(stack.wear(item(3, 200 + i), y), QString("Fits"));
    }
    QCOMPARE(stack.under(y), S);
    QCOMPARE(stack.under(y1), 2);
    QCOMPARE(stack.wear(item(3, 300), y), QString("TooMany"));
    QCOMPARE(stack.wear(item(3, 301), y1), QString("TooMany"));
    QCOMPARE(stack.wear(item(3, 302), WEARER), QString("Fits"));  // beside it, on the avatar: no limit on how many
}

void WornChainDepthTests::aBroomOfSixteenKeepsEightUnderItsTop() {
    // a top, a handle of two under it, then thirteen on the handle's end (sixteen in all): the top keeps eight
    Worn worn;
    const QUuid top = item(4, 1), h1 = item(4, 2), h2 = item(4, 3);
    QCOMPARE(worn.wear(top, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(h1, top), QString("Fits"));
    QCOMPARE(worn.wear(h2, h1), QString("Fits"));
    int fits = 0, tooMany = 0;
    for (int i = 0; i < 13; ++i) {
        const QString fit = worn.wear(item(4, 100 + i), h2);
        fits += fit == "Fits";
        tooMany += fit == "TooMany";
    }
    QCOMPARE(fits, S - 2);
    QCOMPARE(tooMany, 13 - (S - 2));
    QCOMPARE(worn.under(top), S);
    QCOMPARE(worn.parents.size(), 1 + S);
}

void WornChainDepthTests::aMoveTakesItsItemsAlong() {
    // X holds six; Y holds two. Y on X would put nine under X; with one under Y, eight
    Worn worn;
    const QUuid x = item(5, 1), y = item(5, 2), ya = item(5, 3), yb = item(5, 4);
    QCOMPARE(worn.wear(x, WEARER), QString("Fits"));
    for (int i = 0; i < 6; ++i) {
        QCOMPARE(worn.wear(item(5, 100 + i), x), QString("Fits"));
    }
    QCOMPARE(worn.wear(y, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(ya, y), QString("Fits"));
    QCOMPARE(worn.wear(yb, y), QString("Fits"));
    QCOMPARE(worn.judge(y, x), QString("TooMany"));
    worn.parents.remove(yb);
    QCOMPARE(worn.judge(y, x), QString("Fits"));

    // two brooms that fit alone don't fit one on the other
    Worn brooms;
    const QUuid b1 = item(5, 10), b2 = item(5, 11);
    QCOMPARE(brooms.wear(b1, WEARER), QString("Fits"));
    QCOMPARE(brooms.wear(b2, WEARER), QString("Fits"));
    for (int i = 0; i < S; ++i) {
        QCOMPARE(brooms.wear(item(5, 200 + i), b1), QString("Fits"));
        QCOMPARE(brooms.wear(item(5, 300 + i), b2), QString("Fits"));
    }
    QCOMPARE(brooms.judge(b2, b1), QString("TooMany"));

    // the deepest item under a moved one counts for depth: a line of three fits on a top, not one level lower
    Worn deep;
    const QUuid l = item(5, 20), l1 = item(5, 21), l2 = item(5, 22), p = item(5, 23), p1 = item(5, 24);
    QCOMPARE(deep.wear(l, WEARER), QString("Fits"));
    QCOMPARE(deep.wear(l1, l), QString("Fits"));
    QCOMPARE(deep.wear(l2, l1), QString("Fits"));
    QCOMPARE(deep.wear(p, WEARER), QString("Fits"));
    QCOMPARE(deep.wear(p1, p), QString("Fits"));
    QCOMPARE(deep.judge(l, p), QString("Fits"));      // l2 would be 4 deep
    QCOMPARE(deep.judge(l, p1), QString("TooDeep"));  // l2 would be 5 deep
}

void WornChainDepthTests::aMoveInsideItsOwnBranchAddsNothing() {
    // X holds eight: p, q on p, and six more. q moved from p to X, or another item moved from X to p, is still eight
    Worn worn;
    const QUuid x = item(6, 1), p = item(6, 2), q = item(6, 3);
    QCOMPARE(worn.wear(x, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(p, x), QString("Fits"));
    QCOMPARE(worn.wear(q, p), QString("Fits"));
    for (int i = 0; i < S - 2; ++i) {
        QCOMPARE(worn.wear(item(6, 100 + i), x), QString("Fits"));
    }
    QCOMPARE(worn.under(x), S);
    QCOMPARE(worn.judge(q, x), QString("Fits"));
    QCOMPARE(worn.judge(item(6, 100), p), QString("Fits"));
    QCOMPARE(worn.judge(item(6, 999), x), QString("TooMany"));
}

void WornChainDepthTests::anItemSentAgainFindsTheItemsLeftUnderIt() {
    // P with a line of three under it; P alone is taken away (the three stay, naming P), then sent again under the same
    // id below a line of two: with the three it would be six deep, so it doesn't fit, and P with eight left under it
    // doesn't fit under X with one there already
    Worn worn;
    const QUuid p = item(5, 1), c1 = item(5, 2), c2 = item(5, 3), c3 = item(5, 4), q1 = item(5, 5), q2 = item(5, 6);
    QCOMPARE(worn.wear(p, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(c1, p), QString("Fits"));
    QCOMPARE(worn.wear(c2, c1), QString("Fits"));
    QCOMPARE(worn.wear(c3, c2), QString("Fits"));
    QCOMPARE(worn.wear(q1, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(q2, q1), QString("Fits"));
    worn.parents.remove(p);
    QCOMPARE(worn.under(p), 3);
    QCOMPARE(worn.judge(p, q2), QString("TooDeep"));
    QCOMPARE(worn.judge(p, WEARER), QString("Fits"));

    Worn wide;
    const QUuid x = item(5, 10), y = item(5, 11), r = item(5, 12);
    QCOMPARE(wide.wear(x, WEARER), QString("Fits"));
    QCOMPARE(wide.wear(y, x), QString("Fits"));
    QCOMPARE(wide.wear(r, WEARER), QString("Fits"));
    for (int i = 0; i < S; ++i) {
        QCOMPARE(wide.wear(item(5, 100 + i), r), QString("Fits"));
    }
    wide.parents.remove(r);
    QCOMPARE(wide.judge(r, x), QString("TooMany"));
}

void WornChainDepthTests::anUnchangedParentAlwaysFits() {
    // every accepted item of a full shape, sent again with the parent it has (a colour change, a move in place), fits
    Worn worn;
    const QUuid x = item(7, 1), a = item(7, 2), b = item(7, 3), c = item(7, 4);
    QCOMPARE(worn.wear(x, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(a, x), QString("Fits"));
    QCOMPARE(worn.wear(b, a), QString("Fits"));
    QCOMPARE(worn.wear(c, b), QString("Fits"));
    for (int i = 0; i < S - 3; ++i) {
        QCOMPARE(worn.wear(item(7, 100 + i), x), QString("Fits"));
    }
    for (auto itr = worn.parents.constBegin(); itr != worn.parents.constEnd(); ++itr) {
        QCOMPARE(worn.judge(itr.key(), itr.value()), QString("Fits"));
    }
}

void WornChainDepthTests::bothLimitsBrokenIsTooDeep() {
    Worn worn;
    const QUuid x = item(8, 1), a = item(8, 2), b = item(8, 3), c = item(8, 4);
    QCOMPARE(worn.wear(x, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(a, x), QString("Fits"));
    QCOMPARE(worn.wear(b, a), QString("Fits"));
    QCOMPARE(worn.wear(c, b), QString("Fits"));
    for (int i = 0; i < S - 3; ++i) {
        QCOMPARE(worn.wear(item(8, 100 + i), x), QString("Fits"));
    }
    QCOMPARE(worn.judge(item(8, 999), c), QString("TooDeep"));  // 5 deep and a ninth under X
}

void WornChainDepthTests::loopsAreTooDeep() {
    Worn worn;
    const QUuid a = item(9, 1), b = item(9, 2), c = item(9, 3), d = item(9, 4);
    QCOMPARE(worn.judge(a, a), QString("TooDeep"));  // its own parent
    QCOMPARE(worn.wear(a, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(b, a), QString("Fits"));
    QCOMPARE(worn.judge(a, b), QString("TooDeep"));  // under its own child

    // accepted items in a loop (a caller's mistake, or a view of them that is wrong): the walk ends at the limit
    Worn looped;
    looped.parents.insert(c, d);
    looped.parents.insert(d, c);
    QCOMPARE(looped.judge(item(9, 5), c), QString("TooDeep"));
}

void WornChainDepthTests::aParentNotAcceptedWaits() {
    Worn worn;
    const QUuid parent = item(1, 501), child = item(1, 502);
    QCOMPARE(worn.judge(child, parent), QString("WaitsForParent"));
    const WornOutsideParent nothingHere = [](const QUuid&, QUuid&) { return false; };
    QCOMPARE(worn.judge(child, parent, nothingHere), QString("WaitsForParent"));
    QCOMPARE(worn.judge(child, OTHER_WEARER), QString("WaitsForParent"));  // another avatar is never a parent here
    QCOMPARE(worn.wear(parent, WEARER), QString("Fits"));
    QCOMPARE(worn.wear(child, parent), QString("Fits"));
}

void WornChainDepthTests::outsideParentsCountThroughTheTree() {
    // entities in this app's tree that aren't the wearer's accepted items: a world line w1 <- w2; another wearer's y1 on
    // that avatar; a loop o1 <-> o2; a world line of 40
    QHash<QUuid, QUuid> outside;
    const QUuid w1 = item(2, 501), w2 = item(2, 502), y1 = item(2, 503), o1 = item(2, 504), o2 = item(2, 505);
    outside.insert(w1, QUuid());
    outside.insert(w2, w1);
    outside.insert(y1, OTHER_WEARER);
    outside.insert(o1, o2);
    outside.insert(o2, o1);
    std::vector<QUuid> longWorld;
    for (int i = 0; i < 40; ++i) {
        longWorld.push_back(item(2, 600 + i));
        outside.insert(longWorld.back(), i == 0 ? QUuid() : longWorld[i - 1]);
    }
    int asked = 0;
    const WornOutsideParent lookup = [&](const QUuid& id, QUuid& parentID) {
        ++asked;
        auto found = outside.find(id);
        if (found == outside.end()) {
            return false;
        }
        parentID = found.value();
        return true;
    };

    Worn worn;
    QCOMPARE(worn.wear(item(3, 501), w2, lookup), QString("Fits"));            // 3 deep
    QCOMPARE(worn.wear(item(3, 502), item(3, 501), lookup), QString("Fits"));  // 4 deep
    QCOMPARE(worn.wear(item(3, 503), item(3, 502), lookup), QString("TooDeep"));
    QCOMPARE(worn.judge(item(3, 504), y1, lookup), QString("Fits"));  // the line ends at the other avatar: 2 deep
    asked = 0;
    QCOMPARE(worn.judge(item(3, 505), o1, lookup), QString("TooDeep"));
    QVERIFY(asked <= N);
    asked = 0;
    QCOMPARE(worn.judge(item(3, 506), longWorld.back(), lookup), QString("TooDeep"));
    QVERIFY(asked <= N);
    QCOMPARE(worn.judge(item(3, 507), item(2, 999), lookup), QString("WaitsForParent"));  // not here (yet)
}

void WornChainDepthTests::theLookupsAreBounded() {
    // a view of accepted items far past the limits (a line of 50, 200 on one item); the rule asks no more than it says
    QHash<QUuid, QUuid> parents;
    QUuid above = WEARER;
    for (int i = 0; i < 50; ++i) {
        parents.insert(item(4, 500 + i), above);
        above = item(4, 500 + i);
    }
    const QUuid wide = item(4, 1);
    parents.insert(wide, WEARER);
    for (int i = 0; i < 200; ++i) {
        parents.insert(item(4, 1000 + i), wide);
    }
    const AcceptedWornItems plain = acceptedWornItemsOf(parents);
    int parentAsks = 0, underAsks = 0, outsideAsks = 0;
    AcceptedWornItems counted;
    counted.parentOf = [&](const QUuid& id, QUuid& parentID) {
        ++parentAsks;
        return plain.parentOf(id, parentID);
    };
    counted.under = [&](const QUuid& id, int& countUnder, int& levelsUnder) {
        ++underAsks;
        plain.under(id, countUnder, levelsUnder);
    };
    const WornOutsideParent outside = [&](const QUuid& id, QUuid& parentID) {
        ++outsideAsks;
        parentID = id;  // every outside id its own parent: a loop
        return true;
    };
    auto check = [&](const QUuid& id, const QUuid& parent, WornFit expected) {
        parentAsks = underAsks = outsideAsks = 0;
        QCOMPARE(nameOf(judgeWornChange(WEARER, id, parent, counted, outside)), nameOf(expected));
        QVERIFY2(parentAsks <= 2 * (N + 1), qPrintable(QString::number(parentAsks)));
        QVERIFY2(underAsks <= N + 1, qPrintable(QString::number(underAsks)));
        QVERIFY2(outsideAsks <= N, qPrintable(QString::number(outsideAsks)));
    };
    check(item(4, 9999), above, WornFit::TooDeep);

    // a flat item (on the avatar, or on no parent), new or sent again, never asks for the items under anything
    parents.insert(item(4, 2), WEARER);
    for (const QUuid& flat : { item(4, 2), item(4, 3) }) {
        for (const QUuid& top : { WEARER, AVATAR_SELF_ID, QUuid() }) {
            parentAsks = underAsks = outsideAsks = 0;
            QCOMPARE(nameOf(judgeWornChange(WEARER, flat, top, counted, outside)), QString("Fits"));
            QCOMPARE(underAsks, 0);
            QVERIFY(parentAsks <= 2);
        }
    }
    check(above, parents.value(above), WornFit::TooDeep);
    check(item(4, 9998), wide, WornFit::TooMany);
    check(item(4, 9997), item(4, 7777), WornFit::TooDeep);
}

void WornChainDepthTests::theSameItemsInTheSameOrderGiveTheSameItems() {
    // one wearer's versions in the order the mixer passes them on: a top with twelve on it, a line of five on the top,
    // and children sent before their parents. Two apps that see them in that order keep the same items; an app that
    // sees only those items, in id order, keeps them all.
    std::vector<std::pair<QUuid, QUuid>> versions;
    const QUuid top = item(5, 1);
    versions.push_back({ item(5, 100), top });  // before its parent: waits
    versions.push_back({ top, WEARER });
    for (int i = 1; i < 12; ++i) {
        versions.push_back({ item(5, 100 + i), top });
    }
    QUuid above = top;
    for (int i = 0; i < 5; ++i) {
        versions.push_back({ item(5, 200 + i), above });
        above = item(5, 200 + i);
    }
    const Worn first = acceptInOrder(versions);
    const Worn second = acceptInOrder(versions);
    QCOMPARE(second.parents, first.parents);
    QCOMPARE(first.under(top), S);
    QCOMPARE(first.parents.size(), 1 + S);

    std::vector<std::pair<QUuid, QUuid>> passedOn;
    for (auto itr = first.parents.constBegin(); itr != first.parents.constEnd(); ++itr) {
        passedOn.push_back({ itr.key(), itr.value() });
    }
    std::sort(passedOn.begin(), passedOn.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const Worn late = acceptInOrder(passedOn);
    QCOMPARE(late.parents, first.parents);
}

void WornChainDepthTests::theOutsideLookupAnswersUnderTheWriteLock() {
    // this app's tree with a world entity and another wearer's item on it
    EntityTreePointer tree(new EntityTree());
    tree->createRootElement();
    auto simulation = std::make_shared<QuietSimulation>();
    simulation->setEntityTree(tree);
    tree->setSimulation(simulation);
    tree->setIsServerlessMode(true);
    const QUuid world = item(6, 501), theirs = item(6, 502);
    auto add = [&](const QUuid& id, entity::HostType hostType, const QUuid& owner, const QUuid& parent) {
        EntityItemProperties properties;
        properties.setType(EntityTypes::Box);
        properties.setPosition(glm::vec3(110.0f));
        properties.setDimensions(glm::vec3(0.2f));
        properties.setEntityHostType(hostType);
        if (!owner.isNull()) {
            properties.setOwningAvatarID(owner);
        }
        if (!parent.isNull()) {
            properties.setParentID(parent);
        }
        properties.setCreated(usecTimestampNow());
        tree->withWriteLock([&] { tree->addEntity(EntityItemID(id), properties); });
    };
    add(world, entity::HostType::DOMAIN, QUuid(), QUuid());
    add(theirs, entity::HostType::AVATAR, OTHER_WEARER, world);
    const QHash<QUuid, QUuid> none;
    const WornOutsideParent lookup = treeOutsideParent(tree);

    // the lookup must not wait on the tree's own lock: a wait here ends the run with code 3 after 20 s
    std::atomic<bool> returned { false };
    std::thread watchdog([&returned] {
        for (int i = 0; i < 200 && !returned; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!returned) {
            qCritical() << "the outside lookup didn't return within 20 s under the tree's write lock";
            std::_Exit(3);
        }
    });
    bool worldFound = false, theirsFound = false, nullFound = true, avatarFound = true;
    QUuid worldParent, theirsParent, unused;
    WornFit fit = WornFit::TooMany;
    tree->withWriteLock([&] {
        worldFound = lookup(world, worldParent);
        theirsFound = lookup(theirs, theirsParent);
        nullFound = lookup(QUuid(), unused);
        avatarFound = lookup(OTHER_WEARER, unused);
        fit = judgeWornChange(WEARER, item(7, 501), theirs, acceptedWornItemsOf(none), lookup);
    });
    returned = true;
    watchdog.join();
    QVERIFY(worldFound);
    QVERIFY(worldParent.isNull());
    QVERIFY(theirsFound);
    QCOMPARE(theirsParent, world);
    QVERIFY(!nullFound);
    QVERIFY(!avatarFound);
    QCOMPARE(nameOf(fit), QString("Fits"));  // 3 deep: theirs, then the world entity
}
