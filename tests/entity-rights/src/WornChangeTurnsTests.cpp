//
//  WornChangeTurnsTests.cpp
//  tests/entity-rights/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "WornChangeTurnsTests.h"

#include <algorithm>
#include <vector>

#include <SharedUtil.h>
#include <WornChangeTurns.h>

QTEST_GUILESS_MAIN(WornChangeTurnsTests)

namespace {

const QUuid WEARER("{b2000000-0000-4000-8000-00000000000a}");
const QUuid OTHER_AVATAR("{b2000000-0000-4000-8000-00000000000b}");
const int K = MAX_WORN_ITEMS_TOUCHED_PER_PASS;
const int N = MAX_WORN_CHAIN_DEPTH;
const int S = MAX_WORN_ITEMS_UNDER_ONE;

// an id in one of ten sets (0 to 9)
QUuid id(int set, int n) {
    Q_ASSERT(set >= 0 && set <= 9);
    return QUuid(QString("{f") + QString::number(set) + "000000-0000-4000-8000-" +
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

// wearers with changes, each change touching a given number of items; every change taken is written down in order
struct Wearers {
    WornChangeTurns turns;
    QHash<QUuid, std::vector<int>> changes;  // each wearer's changes, front first: the items each touches
    QHash<QUuid, bool> endless;              // a wearer whose changes never run out (its front change stays)
    std::vector<QUuid> taken;
    int calls { 0 };

    void add(const QUuid& wearer, const std::vector<int>& touches, bool neverRunsOut = false) {
        changes[wearer] = touches;
        endless[wearer] = neverRunsOut;
        turns.wants(wearer);
    }
    int pass() {
        return turns.pass([this](const QUuid& wearer, int room, int& touched, bool& more) {
            ++calls;
            std::vector<int>& left = changes[wearer];
            if (left.empty()) {
                return WornTurn::NothingToTake;
            }
            if (left.front() > room) {
                return WornTurn::NeedsMoreRoom;
            }
            touched = left.front();
            taken.push_back(wearer);
            if (!endless.value(wearer)) {
                left.erase(left.begin());
            }
            more = !left.empty();
            return WornTurn::Took;
        });
    }
};

WornFit judgeHere(const WornBuiltItems& built, const QSet<QUuid>& own, const QHash<QUuid, QUuid>& tree,
                  const QUuid& item, const QUuid& parent) {
    return judgeOtherAvatarsWornChange(
        WEARER, item, parent, built.accepted(), [&own](const QUuid& ownID) { return own.contains(ownID); },
        [&tree](const QUuid& outsideID, QUuid& parentID) {
            auto found = tree.constFind(outsideID);
            if (found == tree.constEnd()) {
                return false;
            }
            parentID = found.value();
            return true;
        });
}

} // namespace

void WornChangeTurnsTests::anEmptyLineCallsNothing() {
    Wearers wearers;
    QCOMPARE(wearers.pass(), 0);
    QCOMPARE(wearers.calls, 0);
    QVERIFY(wearers.turns.isEmpty());
}

void WornChangeTurnsTests::theFirstChangeOfAPassIsAlwaysTaken() {
    // a change touching more than the budget (an item with eight under it) is still taken when it comes first
    Wearers wearers;
    wearers.add(id(1, 1), { 1 + S, 1 });
    QCOMPARE(wearers.pass(), 1 + S);
    QCOMPARE((int)wearers.taken.size(), 1);
    QCOMPARE(wearers.pass(), 1);
    QCOMPARE((int)wearers.taken.size(), 2);
    QCOMPARE(wearers.pass(), 0);
    QVERIFY(wearers.turns.isEmpty());
}

void WornChangeTurnsTests::aPassStopsAtItsBudget() {
    Wearers wearers;
    wearers.add(id(1, 2), std::vector<int>(10, 1));
    QCOMPARE(wearers.pass(), K);
    QCOMPARE((int)wearers.taken.size(), K);
    QVERIFY(wearers.turns.isWaiting(id(1, 2)));
    QCOMPARE(wearers.pass(), K);
    QCOMPARE(wearers.pass(), 10 - 2 * K);
    QCOMPARE((int)wearers.taken.size(), 10);
}

void WornChangeTurnsTests::aChangeNeedingMoreRoomWaitsAtTheFront() {
    // A's 1 leaves room for 3; B's 4 doesn't fit: the pass ends and B goes first in the next one, before C
    Wearers wearers;
    const QUuid a = id(1, 3), b = id(1, 4), c = id(1, 5);
    wearers.add(a, { 1 });
    wearers.add(b, { 4 });
    wearers.add(c, { 1 });
    QCOMPARE(wearers.pass(), 1);
    QCOMPARE(wearers.taken, std::vector<QUuid>({ a }));
    QCOMPARE(wearers.pass(), 4);
    QCOMPARE(wearers.taken, std::vector<QUuid>({ a, b }));
    QCOMPARE(wearers.pass(), 1);
    QCOMPARE(wearers.taken, std::vector<QUuid>({ a, b, c }));
}

void WornChangeTurnsTests::wearersTakeTurns() {
    Wearers wearers;
    const QUuid a = id(1, 6), b = id(1, 7), c = id(1, 8);
    wearers.add(a, { 1, 1, 1 });
    wearers.add(b, { 1, 1, 1 });
    wearers.add(c, { 1, 1, 1 });
    wearers.pass();
    wearers.pass();
    wearers.pass();
    QCOMPARE(wearers.taken, std::vector<QUuid>({ a, b, c, a, b, c, a, b, c }));
}

void WornChangeTurnsTests::aWearerWithNothingToTakeLeavesTheLine() {
    Wearers wearers;
    const QUuid a = id(1, 9), b = id(1, 10);
    wearers.add(a, {});
    wearers.add(b, { 1 });
    QCOMPARE(wearers.pass(), 1);
    QVERIFY(!wearers.turns.isWaiting(a));
    QVERIFY(wearers.turns.isEmpty());
    wearers.turns.wants(a);  // a change again
    wearers.changes[a] = { 1 };
    QCOMPARE(wearers.pass(), 1);
}

void WornChangeTurnsTests::aFairWearerWaitsAtMostOnePassPerWearerAhead() {
    // H wearers ahead that never run out of changes, each touching the most one change can (an item with eight under
    // it), or the least: a wearer behind them with one change is taken within H + 1 passes
    const int H = 8;
    for (int touches : { 1 + S, 1 }) {
        Wearers wearers;
        for (int i = 0; i < H; ++i) {
            wearers.add(id(2, i), { touches }, true);
        }
        const QUuid fair = id(3, 1);
        wearers.add(fair, { 1 });
        int passes = 0;
        while (std::find(wearers.taken.begin(), wearers.taken.end(), fair) == wearers.taken.end() && passes < 100) {
            wearers.pass();
            ++passes;
        }
        QVERIFY2(passes <= H + 1, qPrintable(QString("touches %1: %2 passes").arg(touches).arg(passes)));
        if (touches > K) {
            QCOMPARE(passes, H + 1);  // one change a pass: exactly the bound
        }
        // and its next change, sent now, again within H + 1
        wearers.changes[fair] = { 1 };
        wearers.turns.wants(fair);
        const size_t before = wearers.taken.size();
        passes = 0;
        while (std::find(wearers.taken.begin() + before, wearers.taken.end(), fair) == wearers.taken.end() &&
               passes < 100) {
            wearers.pass();
            ++passes;
        }
        QVERIFY2(passes <= H + 1, qPrintable(QString("again, touches %1: %2 passes").arg(touches).arg(passes)));
    }
}

void WornChangeTurnsTests::aNewerVersionKeepsItsPlace() {
    WornPendingItems pending;
    const QUuid x = id(4, 2), y = id(4, 1), z = id(4, 3);
    pending.changed(x, 1);
    pending.changed(y, 2);
    pending.changed(x, 5);  // a newer version of x: still first
    QCOMPARE(pending.oldest(), x);
    pending.done(x);
    QCOMPARE(pending.oldest(), y);
    pending.changed(z, 2);  // seen in the same pass as y: the lower id first
    QCOMPARE(pending.oldest(), y);
    pending.done(y);
    QCOMPARE(pending.oldest(), z);
    pending.done(z);
    QVERIFY(pending.isEmpty());
    QVERIFY(pending.oldest().isNull());
}

void WornChangeTurnsTests::builtItemsKeepTheirIndexAsTheyMove() {
    // X with eight under it (P with two under it, and five more); P moves to Y: X keeps 5, Y has 3; the next change is
    // judged on that (a move, then the next change)
    WornBuiltItems built;
    const QUuid x = id(5, 1), y = id(5, 2), p = id(5, 3), p1 = id(5, 4), p2 = id(5, 5);
    built.build(x, WEARER);
    built.build(y, WEARER);
    built.build(p, x);
    built.build(p1, p);
    built.build(p2, p);
    for (int i = 0; i < S - 3; ++i) {
        built.build(id(5, 100 + i), x);
    }
    QCOMPARE((int)built.under(x).size(), S);
    QCOMPARE(nameOf(judgeWornChange(WEARER, id(5, 999), x, built.accepted())), QString("TooMany"));
    built.build(p, y);
    QCOMPARE((int)built.under(x).size(), S - 3);
    QCOMPARE((int)built.under(y).size(), 3);
    QCOMPARE(nameOf(judgeWornChange(WEARER, id(5, 999), x, built.accepted())), QString("Fits"));
    QCOMPARE(nameOf(judgeWornChange(WEARER, id(5, 999), p2, built.accepted())), QString("Fits"));
    // building with the parent it has changes nothing
    built.build(p, y);
    QCOMPARE((int)built.under(y).size(), 3);
    QCOMPARE(built.size(), 5 + S - 3);
}

void WornChangeTurnsTests::removingAnItemTakesTheItemsUnderIt() {
    WornBuiltItems built;
    const QUuid a = id(6, 1), b = id(6, 2), c = id(6, 3), d = id(6, 4), e = id(6, 5);
    built.build(a, WEARER);
    built.build(b, a);
    built.build(c, b);
    built.build(d, a);
    built.build(e, WEARER);
    const std::vector<QUuid> removed = built.remove(b);
    QCOMPARE((int)removed.size(), 2);
    QCOMPARE(removed.front(), b);
    QVERIFY(!built.contains(b) && !built.contains(c));
    QCOMPARE((int)built.under(a).size(), 1);
    QVERIFY(built.remove(b).empty());  // not built: nothing
    QCOMPARE((int)built.remove(a).size(), 2);
    QCOMPARE(built.size(), 1);
    QVERIFY(built.contains(e));
}

void WornChangeTurnsTests::builtItemsAnswerAsAPlainMapDoes() {
    // the same shape built step by step and as a plain map: the rule gives the same answer for every item on every parent
    QHash<QUuid, QUuid> parents;
    WornBuiltItems built;
    auto add = [&](const QUuid& item, const QUuid& parent) {
        parents.insert(item, parent);
        built.build(item, parent);
    };
    add(id(7, 1), WEARER);
    add(id(7, 2), id(7, 1));
    add(id(7, 3), id(7, 2));
    add(id(7, 4), id(7, 3));
    add(id(7, 5), WEARER);
    for (int i = 0; i < 6; ++i) {
        add(id(7, 10 + i), id(7, 5));
    }
    add(id(7, 20), id(7, 10));
    std::vector<QUuid> candidates { WEARER, QUuid(), AVATAR_SELF_ID };
    for (auto itr = parents.constBegin(); itr != parents.constEnd(); ++itr) {
        candidates.push_back(itr.key());
    }
    std::vector<QUuid> items = candidates;
    items.push_back(id(7, 99));
    for (const QUuid& item : items) {
        if (item == WEARER || item.isNull() || item == AVATAR_SELF_ID) {
            continue;
        }
        for (const QUuid& parent : candidates) {
            const WornFit plain = judgeWornChange(WEARER, item, parent, acceptedWornItemsOf(parents));
            const WornFit kept = judgeWornChange(WEARER, item, parent, built.accepted());
            QCOMPARE(nameOf(kept), nameOf(plain));
        }
    }
}

void WornChangeTurnsTests::aParentThatIsNeitherOwnNorHereEndsTheLine() {
    // another avatar's body, or an entity not here: the item counts as worn on no parent (1 deep), with what is under it
    WornBuiltItems built;
    QSet<QUuid> own;
    const QHash<QUuid, QUuid> tree;
    const QUuid a = id(8, 1), b = id(8, 2), c = id(8, 3), d = id(8, 4);
    for (const QUuid& item : { a, b, c, d }) {
        own.insert(item);
    }
    built.build(a, WEARER);
    built.build(b, a);
    built.build(c, b);
    built.build(d, c);
    QCOMPARE(nameOf(judgeHere(built, own, tree, id(8, 50), OTHER_AVATAR)), QString("Fits"));
    QCOMPARE(nameOf(judgeHere(built, own, tree, id(8, 51), id(8, 777))), QString("Fits"));
    // a (with three levels under it) moves onto another avatar: 4 deep, fits; the rule alone says it waits
    QCOMPARE(nameOf(judgeHere(built, own, tree, a, OTHER_AVATAR)), QString("Fits"));
    QCOMPARE(nameOf(judgeWornChange(WEARER, a, OTHER_AVATAR, built.accepted())), QString("WaitsForParent"));
}

void WornChangeTurnsTests::anOwnParentNotBuiltWaits() {
    // a parent that is one of the wearer's own items not built (not here yet, held back, or an entity of the same id in
    // this app's tree) waits for it, and is never looked for outside the wearer's items
    WornBuiltItems built;
    const QUuid parent = id(9, 1), child = id(9, 2);
    QSet<QUuid> own { parent, child };
    QHash<QUuid, QUuid> tree;
    tree.insert(parent, QUuid());  // an entity with that id in the tree
    QCOMPARE(nameOf(judgeHere(built, own, tree, child, parent)), QString("WaitsForParent"));
    built.build(parent, WEARER);
    QCOMPARE(nameOf(judgeHere(built, own, tree, child, parent)), QString("Fits"));
}

void WornChangeTurnsTests::outsideParentsCountThroughTheTree() {
    // a world line of three in this app's tree: an item on its lowest is 4 deep and fits; one under that item doesn't
    WornBuiltItems built;
    QSet<QUuid> own;
    QHash<QUuid, QUuid> tree;
    const QUuid w1 = id(0, 1), w2 = id(0, 2), w3 = id(0, 3), a = id(0, 4), b = id(0, 5);
    tree.insert(w1, QUuid());
    tree.insert(w2, w1);
    tree.insert(w3, w2);
    own.insert(a);
    own.insert(b);
    QCOMPARE(nameOf(judgeHere(built, own, tree, a, w3)), QString("Fits"));
    built.build(a, w3);
    QCOMPARE(nameOf(judgeHere(built, own, tree, b, a)), QString("TooDeep"));
    QCOMPARE(N, 4);
}

void WornChangeTurnsTests::theLineIsWrittenAtMostOnceAMinute() {
    quint64 last = 0;
    const quint64 start = 1000ULL * 1000ULL * 1000ULL;
    int written = 0;
    for (int i = 0; i < 100000; ++i) {
        written += wornLineDue(last, start + (quint64)i * 500ULL) ? 1 : 0;  // asked every half millisecond for 50 s
    }
    QCOMPARE(written, 1);
    QVERIFY(!wornLineDue(last, start + WORN_LINE_INTERVAL_USECS - 1));
    QVERIFY(wornLineDue(last, start + WORN_LINE_INTERVAL_USECS));
    QVERIFY(!wornLineDue(last, start + WORN_LINE_INTERVAL_USECS + 1));
}
