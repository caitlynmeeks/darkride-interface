//
//  VisitorKeyCacheTests.cpp
//  tests/networking/src
//
//  Created by servers on 2026-11-12.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "VisitorKeyCacheTests.h"

#include <VisitorKeyCache.h>

QTEST_MAIN(VisitorKeyCacheTests)

using Refusal = VisitorKeyCache::Refusal;

static const quint64 SECOND = 1000ULL * 1000ULL;
static const quint64 MINUTE = 60 * SECOND;
static const quint64 HOUR = 60 * MINUTE;
static const quint64 T0 = 1800000000ULL * SECOND;   // a made-up "now": 2027, far from zero
static const QByteArray KEY("a public key");
static const QByteArray NEW_KEY("a new public key");

void VisitorKeyCacheTests::theTimesAreTheAgreedOnes() {
    const auto times = VisitorKeyCache::defaultTimes();
    QCOMPARE(times.lifetimeUsecs, 24 * HOUR);
    QCOMPARE(times.refusedUsecs, 2 * MINUTE);
    QCOMPARE(times.recheckUsecs, 10 * MINUTE);
    QCOMPARE(times.confirmUsecs, 1 * MINUTE);
    QCOMPARE(times.maxRefused, 4096);
    QCOMPARE(times.maxRechecksPerTick, 20);
}

void VisitorKeyCacheTests::aKeyCountsForItsLifetimeOnly() {
    VisitorKeyCache cache;
    cache.keyAnswered("ana", KEY, false, T0);
    bool past = true;
    QCOMPARE(cache.keyFor("ana", T0 + 24 * HOUR, nullptr, &past), KEY);   // an outage: no answer since, still within
    QVERIFY(!past);
    QCOMPARE(cache.keyFor("ana", T0 + 24 * HOUR + 1, nullptr, &past), QByteArray());
    QVERIFY(past);
    cache.keyAnswered("ana", KEY, false, T0 + 30 * HOUR);                   // the metaverse answers again
    QCOMPARE(cache.keyFor("ana", T0 + 30 * HOUR + 1, nullptr, &past), KEY);
    QVERIFY(!past);
    QCOMPARE(cache.keyFor("nobody", T0, nullptr, &past), QByteArray());
    QVERIFY(!past);
}

void VisitorKeyCacheTests::aClockGoingBackNeverRunsAKeyOut() {
    VisitorKeyCache cache;
    cache.keyAnswered("ana", KEY, false, T0);
    QCOMPARE(cache.keyFor("ana", T0 - 48 * HOUR), KEY);
    cache.refused("bo", false, T0);
    QVERIFY(cache.isRefused("bo", T0 - HOUR));   // a refusal stays too (a clock step neither opens nor closes the door)
}

void VisitorKeyCacheTests::aNoForgetsTheKeyAndRefusesAWhile() {
    VisitorKeyCache cache;
    cache.keyAnswered("ana", KEY, true, T0);
    bool optimistic = false;
    QCOMPARE(cache.keyFor("ana", T0, &optimistic), KEY);
    QVERIFY(optimistic);
    const auto result = cache.refused("ana", false, T0 + MINUTE);
    QCOMPARE(result.what, Refusal::NobodyInside);
    QVERIFY(result.hadKey);
    QVERIFY(result.remembered);
    QCOMPARE(cache.keyFor("ana", T0 + MINUTE), QByteArray());
    QVERIFY(cache.isRefused("ana", T0 + MINUTE));
    QVERIFY(cache.isRefused("ana", T0 + 3 * MINUTE - 1));
    QVERIFY(!cache.isRefused("ana", T0 + 3 * MINUTE));      // two minutes after the "no", held as before
    QVERIFY(!cache.isRefused("bo", T0));
}

void VisitorKeyCacheTests::aMadeUpNameHasNoKeyToForget() {
    VisitorKeyCache cache;
    const auto result = cache.refused("madeupname", false, T0);   // the gatekeeper logs this at debug level only
    QCOMPARE(result.what, Refusal::NobodyInside);
    QVERIFY(!result.hadKey);
    QCOMPARE(cache.keyCount(), 0);
}

void VisitorKeyCacheTests::aGoodAnswerEndsTheRefusal() {
    VisitorKeyCache cache;
    cache.refused("ana", false, T0);
    QVERIFY(cache.isRefused("ana", T0 + SECOND));
    QVERIFY(!cache.keyAnswered("ana", NEW_KEY, false, T0 + 2 * SECOND));   // the app's new key, uploaded
    QVERIFY(!cache.isRefused("ana", T0 + 3 * SECOND));
    QCOMPARE(cache.keyFor("ana", T0 + 3 * SECOND), NEW_KEY);
}

void VisitorKeyCacheTests::someoneInsideIsPutOutOnlyOnAConfirmedNo() {
    VisitorKeyCache cache;
    cache.keyAnswered("ana", KEY, false, T0);
    auto first = cache.refused("ana", true, T0 + MINUTE);
    QCOMPARE(first.what, Refusal::FirstNo);
    QVERIFY(first.hadKey);
    QCOMPARE(cache.keyFor("ana", T0 + MINUTE), QByteArray());   // forgotten at the door at once
    QVERIFY(cache.isRefused("ana", T0 + MINUTE));
    QCOMPARE(cache.refused("ana", true, T0 + 2 * MINUTE - 1).what, Refusal::WaitingToConfirm);   // too soon to confirm
    QCOMPARE(cache.refused("ana", true, T0 + 2 * MINUTE).what, Refusal::PutOut);
    // put out: a later "no" with someone inside again starts over
    QCOMPARE(cache.refused("ana", true, T0 + 3 * MINUTE).what, Refusal::FirstNo);
    // nobody inside any more: the mark goes
    QCOMPARE(cache.refused("ana", false, T0 + 4 * MINUTE).what, Refusal::NobodyInside);
    QCOMPARE(cache.refused("ana", true, T0 + 5 * MINUTE).what, Refusal::FirstNo);
}

void VisitorKeyCacheTests::aGoodAnswerBetweenTheTwoClearsTheMark() {
    VisitorKeyCache cache;
    cache.keyAnswered("ana", KEY, false, T0);
    QCOMPARE(cache.refused("ana", true, T0 + MINUTE).what, Refusal::FirstNo);   // one stray "no"
    QVERIFY(cache.keyAnswered("ana", KEY, false, T0 + 2 * MINUTE));             // true: it cleared a mark
    QCOMPARE(cache.keyFor("ana", T0 + 2 * MINUTE), KEY);
    QCOMPARE(cache.refused("ana", true, T0 + 3 * MINUTE).what, Refusal::FirstNo);   // a first "no" again, nobody put out
}

void VisitorKeyCacheTests::theRecheckTakesTurns() {
    VisitorKeyCache cache;
    cache.keyAnswered("ana", KEY, false, T0);
    cache.keyAnswered("bo", KEY, false, T0 + 5 * MINUTE);
    const QSet<QString> inside { "ana", "bo" };
    QCOMPARE(cache.recheck(inside, T0 + 10 * MINUTE - 1), QStringList());
    QCOMPARE(cache.recheck(inside, T0 + 10 * MINUTE), QStringList { "ana" });
    QCOMPARE(cache.recheck(inside, T0 + 11 * MINUTE), QStringList());          // asked: not again each tick
    QCOMPARE(cache.recheck(inside, T0 + 15 * MINUTE), QStringList { "bo" });
    QCOMPARE(cache.recheck(inside, T0 + 20 * MINUTE), QStringList { "ana" });  // no answer came: asked again 10 min on
    // someone inside with no key on record is asked once, then in turn too
    const QSet<QString> withNewcomer { "ana", "bo", "cy" };
    QCOMPARE(cache.recheck(withNewcomer, T0 + 21 * MINUTE), QStringList { "cy" });
    QCOMPARE(cache.recheck(withNewcomer, T0 + 22 * MINUTE), QStringList());
    QCOMPARE(cache.keyFor("cy", T0 + 22 * MINUTE), QByteArray());               // an entry with no key is none at the door
}

void VisitorKeyCacheTests::aConfirmationGoesFirstAfterAMinute() {
    VisitorKeyCache cache;
    cache.keyAnswered("ana", KEY, false, T0);
    cache.keyAnswered("bo", KEY, false, T0);
    const QSet<QString> inside { "ana", "bo" };
    QCOMPARE(cache.recheck(inside, T0 + 10 * MINUTE), (QStringList { "ana", "bo" }));
    QCOMPARE(cache.refused("bo", true, T0 + 10 * MINUTE + SECOND).what, Refusal::FirstNo);
    QCOMPARE(cache.recheck(inside, T0 + 10 * MINUTE + 30 * SECOND), QStringList());        // not before the minute
    QCOMPARE(cache.recheck(inside, T0 + 11 * MINUTE + SECOND), QStringList { "bo" });        // its confirmation
    QCOMPARE(cache.recheck(inside, T0 + 11 * MINUTE + 30 * SECOND), QStringList());        // asked: a minute between asks
    QCOMPARE(cache.recheck(inside, T0 + 12 * MINUTE + SECOND), QStringList { "bo" });        // no answer came: again
    QCOMPARE(cache.refused("bo", true, T0 + 12 * MINUTE + 2 * SECOND).what, Refusal::PutOut);
}

void VisitorKeyCacheTests::theRecheckAsksAtMostTwentyLongestWaitingFirst() {
    VisitorKeyCache cache;
    QSet<QString> inside;
    for (int i = 0; i < 50; ++i) {
        const QString name = QString("v%1").arg(i, 2, 10, QChar('0'));
        cache.keyAnswered(name, KEY, false, T0 + i * SECOND);   // v00 answered first: it has waited longest
        inside.insert(name);
    }
    QCOMPARE(cache.refused("v49", true, T0 + 20 * MINUTE).what, Refusal::FirstNo);
    const QStringList first = cache.recheck(inside, T0 + 21 * MINUTE);
    QCOMPARE(first.size(), 20);
    QCOMPARE(first.first(), QString("v49"));   // the confirmation first
    QCOMPARE(first.at(1), QString("v00"));
    QCOMPARE(first.last(), QString("v18"));
    QCOMPARE(cache.refused("v49", true, T0 + 21 * MINUTE + SECOND).what, Refusal::PutOut);   // the "no" confirmed
    inside.remove("v49");
    const QStringList second = cache.recheck(inside, T0 + 22 * MINUTE);
    QCOMPARE(second.size(), 20);
    QCOMPARE(second.first(), QString("v19"));
    const QStringList third = cache.recheck(inside, T0 + 23 * MINUTE);
    QCOMPARE(third.size(), 10);                // everyone asked within three ticks, nobody left out
    QCOMPARE(third.last(), QString("v48"));
}

void VisitorKeyCacheTests::whatRunsOutIsForgotten() {
    VisitorKeyCache cache;
    cache.keyAnswered("here", KEY, false, T0);
    cache.keyAnswered("gone", KEY, false, T0);
    cache.refused("ghost", false, T0);
    cache.keyAnswered("marked", KEY, false, T0);
    QCOMPARE(cache.refused("marked", true, T0).what, Refusal::FirstNo);
    cache.recheck({ "here" }, T0 + 3 * MINUTE);
    QCOMPARE(cache.refusedCount(), 0);                        // refusals past their two minutes
    QCOMPARE(cache.refused("marked", true, T0 + 3 * MINUTE).what, Refusal::FirstNo);   // its mark went with its person
    cache.recheck({ "here" }, T0 + 24 * HOUR + SECOND);
    QCOMPARE(cache.keyFor("here", T0 + 24 * HOUR + SECOND), QByteArray());   // past its lifetime at the door...
    QCOMPARE(cache.keyCount(), 1);                                           // ...but kept while its person is inside
    cache.recheck({}, T0 + 24 * HOUR + 2 * SECOND);
    QCOMPARE(cache.keyCount(), 0);
}

void VisitorKeyCacheTests::theRefusalTableIsBounded() {
    auto times = VisitorKeyCache::defaultTimes();
    times.maxRefused = 3;
    VisitorKeyCache cache(times);
    QVERIFY(cache.refused("a", false, T0).remembered);
    QVERIFY(cache.refused("b", false, T0).remembered);
    QVERIFY(cache.refused("c", false, T0).remembered);
    QVERIFY(!cache.refused("d", false, T0 + SECOND).remembered);   // full of live refusals
    QVERIFY(!cache.isRefused("d", T0 + SECOND));
    QVERIFY(cache.refused("a", false, T0 + SECOND).remembered);    // one already in the table is renewed
    QVERIFY(cache.refused("e", false, T0 + 2 * MINUTE + SECOND / 2).remembered);   // b and c ran out and made room
    QCOMPARE(cache.refusedCount(), 2);                                              // a (renewed) and e
}
