//
//  BuildAheadListTests.cpp
//  tests/gpu-vk/src
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "BuildAheadListTests.h"

#include <memory>
#include <set>
#include <vector>

#include <gpu/BuildAhead.h>
#include <gpu/Pipeline.h>
#include <gpu/Shader.h>
#include <gpu/State.h>

QTEST_GUILESS_MAIN(BuildAheadListTests)

using namespace gpu;
using namespace gpu::buildahead;

namespace {

const int64_t MS = 1000000LL;
const int64_t S = 1000 * MS;

ShaderPointer aProgram() {
    return Shader::createProgram(Shader::createVertex(Shader::Source()), Shader::createPixel(Shader::Source()));
}

PipelinePointer aPipeline() {
    return Pipeline::create(aProgram(), std::make_shared<State>());
}

// distinct pairs of one pipeline: they differ in a plain value
Pair pairNumber(const PipelinePointer& pipeline, uint16_t number) {
    Pair pair;
    pair.pipeline = pipeline;
    pair.strides[0] = number;
    return pair;
}

std::vector<Handed> take(List& list, size_t max, uint64_t drainFrame, int64_t nowNs) {
    std::vector<Handed> out;
    list.take(max, drainFrame, nowNs, out);
    return out;
}

}

void BuildAheadListTests::testTheBucketGivesEightThenOneBackEveryTwoSecondsAndNeverMoreThanEight() {
    Budget budget;
    int64_t now = 100 * S;
    int built = 0;
    for (int frame = 0; frame < 20; ++frame) {   // 20 frames 10 ms apart: the bucket's 8 and no more
        budget.frameBegan(true, now);
        if (budget.mayBuild()) {
            budget.built(1.0);
            ++built;
        }
        now += 10 * MS;
    }
    QCOMPARE(built, 8);
    QCOMPARE(budget.tokens(), uint32_t(0));
    budget.frameBegan(true, 100 * S + 1999 * MS);
    QVERIFY(!budget.mayBuild());                 // not yet two seconds since the start
    budget.frameBegan(true, 100 * S + 2000 * MS);
    QVERIFY(budget.mayBuild());                  // one back
    budget.built(1.0);
    budget.frameBegan(true, 100 * S + 2010 * MS);
    QVERIFY(!budget.mayBuild());
    // a long quiet time: the bucket is full again and holds no more than eight
    budget.frameBegan(true, 100 * S + 3600 * S);
    QCOMPARE(budget.tokens(), Budget::BUCKET);
    built = 0;
    now = 100 * S + 3600 * S;
    for (int frame = 0; frame < 20; ++frame) {
        budget.frameBegan(true, now);
        if (budget.mayBuild()) {
            budget.built(1.0);
            ++built;
        }
        now += 10 * MS;
    }
    QCOMPARE(built, 8);
    // sustained: one minute of frames after the bucket is empty builds 30 (one every two seconds)
    built = 0;
    const int64_t from = now;
    for (; now < from + 60 * S; now += 10 * MS) {
        budget.frameBegan(true, now);
        if (budget.mayBuild()) {
            budget.built(1.0);
            ++built;
        }
    }
    QVERIFY2(built >= 29 && built <= 30, qPrintable(QString::number(built)));
}

void BuildAheadListTests::testAPresentedFrameBuildsAtMostOne() {
    Budget budget;
    budget.frameBegan(true, 5 * S);
    QVERIFY(budget.mayBuild());
    budget.built(0.5);
    QVERIFY(!budget.mayBuild());                 // seven tokens left, and still no second build in this frame
    QCOMPARE(budget.tokens(), uint32_t(7));
    budget.frameBegan(true, 5 * S + 7 * MS);
    QVERIFY(budget.mayBuild());
}

void BuildAheadListTests::testBehindTheLoadingScreenTheSpendIsLookedAtBeforeEachBuild() {
    Budget budget;
    budget.frameBegan(false, 5 * S);
    int built = 0;
    while (budget.mayBuild() && built < 100) {
        budget.built(1.5);                       // 1.5 ms each: 0, 1.5, 3.0 are under 4 ms, 4.5 is not
        ++built;
    }
    QCOMPARE(built, 3);
    budget.frameBegan(false, 5 * S + 7 * MS);    // the next frame starts at nothing spent
    QVERIFY(budget.mayBuild());
    budget.built(40.0);                          // one long build runs past the 4 ms: then no more in this frame
    QVERIFY(!budget.mayBuild());
    QCOMPARE(budget.tokens(), Budget::BUCKET);   // loading builds take no token
}

void BuildAheadListTests::testThreeHundredDistinctPairsAddTwoHundredFiftySixAndTheLockIsTakenThatOften() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    int added = 0, noRoom = 0;
    for (uint16_t i = 0; i < 300; ++i) {
        const List::Asked asked = list.ask(pairNumber(pipeline, i));
        added += asked == List::Asked::Added;
        noRoom += asked == List::Asked::NoRoom;
    }
    QCOMPARE(added, 256);
    QCOMPARE(noRoom, 44);
    QVERIFY(!list.hasRoom());
    const Counts counts = list.counts();
    QCOMPARE(counts.added, MAX_PAIRS_A_VISIT);
    QCOMPARE(counts.asks, uint64_t(256));        // asks that reached the lock: the other 44 were one atomic read each
    QCOMPARE(counts.noRoom, uint64_t(44));
    QCOMPARE(counts.waiting, uint32_t(256));
}

void BuildAheadListTests::testAnEqualPairIsNotAddedAndDoesNotCount() {
    List list;
    const PipelinePointer pipeline = aPipeline(), other = aPipeline();
    QCOMPARE(list.ask(pairNumber(pipeline, 1)), List::Asked::Added);
    for (int i = 0; i < 1000; ++i) {
        QCOMPARE(list.ask(pairNumber(pipeline, 1)), List::Asked::Equal);
    }
    QCOMPARE(list.counts().added, uint32_t(1));
    QVERIFY(list.hasRoom());
    // each field makes another pair: the pipeline object, the format object, the primitive, a stride, the target,
    // the shape key's bits
    Pair pair = pairNumber(other, 1);
    QCOMPARE(list.ask(pair), List::Asked::Added);
    pair.format = std::make_shared<Stream::Format>();
    QCOMPARE(list.ask(pair), List::Asked::Added);
    pair.primitive = LINES;
    QCOMPARE(list.ask(pair), List::Asked::Added);
    pair.strides[15] = 4;
    QCOMPARE(list.ask(pair), List::Asked::Added);
    pair.target = Target::Shadow;
    QCOMPARE(list.ask(pair), List::Asked::Added);
    pair.byShapeKey = true;
    QCOMPARE(list.ask(pair), List::Asked::Added);
    pair.shapeKeyBits = 0x21;
    QCOMPARE(list.ask(pair), List::Asked::Added);
    QCOMPARE(list.ask(pair), List::Asked::Equal);
    QCOMPARE(list.counts().added, uint32_t(8));
    // equal to a pair that is handed, and to one that is done
    std::vector<Handed> handed = take(list, 2, 1, 1 * S);
    QCOMPARE(list.ask(handed[0].pair), List::Asked::Equal);
    list.answer(handed[0].ticket, Result::Built);
    QCOMPARE(list.ask(handed[0].pair), List::Asked::Equal);
    QCOMPARE(list.counts().added, uint32_t(8));
}

void BuildAheadListTests::testTakeHandsInOrderWithTicketsNeverZeroNeverTwice() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    QVERIFY(!list.anythingOpen());
    for (uint16_t i = 0; i < 40; ++i) {
        list.ask(pairNumber(pipeline, i));
    }
    QVERIFY(list.anythingOpen());
    std::set<uint64_t> tickets;
    uint16_t next = 0;
    uint64_t frame = 1;
    while (true) {
        const std::vector<Handed> handed = take(list, TAKE_WHILE_LOADING, frame, (int64_t)frame * 7 * MS);
        if (handed.empty()) {
            break;
        }
        QVERIFY(handed.size() <= TAKE_WHILE_LOADING);
        for (const Handed& one : handed) {
            QVERIFY(one.ticket != 0);
            QVERIFY(tickets.insert(one.ticket).second);
            QCOMPARE(one.pair.strides[0], next++);
            list.answer(one.ticket, Result::Found);
        }
        ++frame;
    }
    QCOMPARE((int)next, 40);
    QVERIFY(!list.anythingOpen());
    QCOMPARE(list.counts().done, uint32_t(40));
}

void BuildAheadListTests::testBuiltFoundAndRefusedAreDoneAndHeldGoesBackToTheFront() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    for (uint16_t i = 0; i < 6; ++i) {
        list.ask(pairNumber(pipeline, i));
    }
    const std::vector<Handed> handed = take(list, 4, 1, 1 * S);
    QCOMPARE((int)handed.size(), 4);
    list.answer(handed[0].ticket, Result::Built);
    list.answer(handed[1].ticket, Result::Found);
    list.answer(handed[2].ticket, Result::Refused);
    list.answer(handed[3].ticket, Result::HeldForBudget);
    Counts counts = list.counts();
    QCOMPARE(counts.built, uint64_t(1));
    QCOMPARE(counts.found, uint64_t(1));
    QCOMPARE(counts.refused, uint64_t(1));
    QCOMPARE(counts.heldForBudget, uint64_t(1));
    QCOMPARE(counts.done, uint32_t(3));
    QCOMPARE(counts.handed, uint32_t(0));
    QCOMPARE(counts.waiting, uint32_t(3));
    // the held one is first again, before the two that never were handed; a refused one is not asked again
    const std::vector<Handed> again = take(list, 10, 2, 1 * S + 7 * MS);
    QCOMPARE((int)again.size(), 3);
    QCOMPARE(again[0].pair.strides[0], uint16_t(3));
    QCOMPARE(again[1].pair.strides[0], uint16_t(4));
    QCOMPARE(again[2].pair.strides[0], uint16_t(5));
    QVERIFY(again[0].ticket != handed[3].ticket);
    QCOMPARE(list.ask(pairNumber(pipeline, 2)), List::Asked::Equal);   // the refused pair is known: never added again
}

void BuildAheadListTests::testAPairWithNoAnswerGoesBackOnceALaterDrainFrameRan() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    for (uint16_t i = 0; i < 3; ++i) {
        list.ask(pairNumber(pipeline, i));
    }
    // frame 1 hands pairs 0 and 1, and is never executed; frame 2 hands pair 2, 7 ms later
    const std::vector<Handed> first = take(list, 2, 1, 1 * S);
    const std::vector<Handed> second = take(list, 2, 2, 1 * S + 7 * MS);
    QCOMPARE((int)second.size(), 1);
    QCOMPARE(list.counts().handedAgain, uint64_t(0));   // nothing is known of frame 2 yet, and 7 ms is no backstop
    list.answer(second[0].ticket, Result::Built);        // frame 2 ran: frame 1 can no longer run
    const std::vector<Handed> third = take(list, 16, 3, 1 * S + 14 * MS);
    QCOMPARE(list.counts().handedAgain, uint64_t(2));
    QCOMPARE((int)third.size(), 2);
    QCOMPARE(third[0].pair.strides[0], uint16_t(0));     // in the order they were handed
    QCOMPARE(third[1].pair.strides[0], uint16_t(1));
    QVERIFY(third[0].ticket != first[0].ticket && third[1].ticket != first[1].ticket);
}

void BuildAheadListTests::testTheBackstopIsTwoSecondsLoadingAndPresented() {
    for (const bool presented : { false, true }) {
        List list;
        list.setPresented(presented);
        const PipelinePointer pipeline = aPipeline();
        list.ask(pairNumber(pipeline, 0));
        const std::vector<Handed> first = take(list, 1, 1, 10 * S);
        QCOMPARE((int)first.size(), 1);
        const int64_t limit = List::NO_ANSWER_NS;
        QCOMPARE(limit, 2 * S);
        QVERIFY(take(list, 1, 2, 10 * S + limit - 1).empty());   // just under: still handed, nothing to take
        QCOMPARE(list.counts().handedAgain, uint64_t(0));
        const std::vector<Handed> again = take(list, 1, 3, 10 * S + limit);
        QCOMPARE((int)again.size(), 1);
        QCOMPARE(list.counts().handedAgain, uint64_t(1));
        QVERIFY(again[0].ticket != first[0].ticket);
    }
}

// Behind the loading screen a frame that builds a first-ever pipeline runs for hundreds of ms while the render
// thread goes on draining. The pairs of the running frame, and of a frame queued behind it, stay handed: each
// answer finds its ticket, nothing is handed twice (the cold start of 11-22: 38 pairs were, at 250 ms).
void BuildAheadListTests::testAFrameSlowerThanAQuarterSecondIsNotHandedAgain() {
    List list;                                             // not presented: behind the loading screen
    const PipelinePointer pipeline = aPipeline();
    for (uint16_t i = 0; i < 4; ++i) {
        list.ask(pairNumber(pipeline, i));
    }
    const std::vector<Handed> first = take(list, 3, 1, 10 * S);               // frame 1: pairs 0, 1, 2
    QCOMPARE(first.size(), size_t(3));
    const std::vector<Handed> second = take(list, 16, 2, 10 * S + 7 * MS);    // frame 2, queued behind it: pair 3
    QCOMPARE(second.size(), size_t(1));
    // frame 1 is still running: the drain's later frames find nothing to take and send nothing back
    for (uint64_t frame = 3; frame < 90; ++frame) {
        QVERIFY(take(list, 16, frame, 10 * S + (int64_t)frame * 7 * MS).empty());
    }
    list.answer(first[0].ticket, Result::Built);                              // 577 ms after it was handed
    QVERIFY(take(list, 16, 90, 10 * S + 640 * MS).empty());
    list.answer(first[1].ticket, Result::Built);                              // a second slow build in the same frame
    QVERIFY(take(list, 16, 91, 10 * S + 1200 * MS).empty());
    list.answer(first[2].ticket, Result::Found);
    list.answer(second[0].ticket, Result::Built);                             // frame 2 runs next
    QVERIFY(take(list, 16, 92, 10 * S + 1800 * MS).empty());
    const Counts counts = list.counts();
    QCOMPARE(counts.handedAgain, uint64_t(0));
    QCOMPARE(counts.unknownTickets, uint64_t(0));
    QCOMPARE(counts.built, uint64_t(3));
    QCOMPARE(counts.found, uint64_t(1));
    QCOMPARE(counts.done, uint32_t(4));
    QCOMPARE(counts.waiting + counts.handed, uint32_t(0));
    QVERIFY(!list.anythingOpen());
}

void BuildAheadListTests::testALateAnswerOfAnyResultChangesNothing() {
    for (const Result late : { Result::Built, Result::Found, Result::Refused, Result::HeldForBudget, Result::HeldNoFrame }) {
        for (const Result second : { Result::Built, Result::HeldForBudget }) {
            List list;
            const PipelinePointer pipeline = aPipeline();
            list.ask(pairNumber(pipeline, 0));
            const std::vector<Handed> one = take(list, 1, 1, 10 * S);                 // ticket 1
            const std::vector<Handed> two = take(list, 1, 2, 10 * S + 3 * S);         // no answer: handed again, ticket 2
            QCOMPARE((int)two.size(), 1);
            QVERIFY(two[0].ticket != one[0].ticket);
            const Counts before = list.counts();
            list.answer(one[0].ticket, late);                                         // ticket 1's answer arrives late
            Counts after = list.counts();
            QCOMPARE(after.unknownTickets, before.unknownTickets + 1);
            QCOMPARE(after.handed, uint32_t(1));
            QCOMPARE(after.waiting, uint32_t(0));
            QCOMPARE(after.done, uint32_t(0));
            QCOMPARE(after.built + after.found + after.refused + after.heldForBudget + after.heldNoFrame, uint64_t(0));
            list.answer(two[0].ticket, second);                                       // ticket 2's answer alone decides
            after = list.counts();
            QCOMPARE(after.handed, uint32_t(0));
            QCOMPARE(after.done, uint32_t(second == Result::Built ? 1 : 0));
            QCOMPARE(after.waiting, uint32_t(second == Result::Built ? 0 : 1));
            // and the other order: the late answer after ticket 2's
            list.answer(one[0].ticket, late);
            const Counts last = list.counts();
            QCOMPARE(last.unknownTickets, before.unknownTickets + 2);
            QCOMPARE(last.done, after.done);
            QCOMPARE(last.waiting, after.waiting);
            QCOMPARE(last.handed, uint32_t(0));
        }
    }
}

void BuildAheadListTests::testADonePairIsNeverMovedByAnyAnswer() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    const std::vector<Handed> handed = take(list, 1, 1, 1 * S);
    list.answer(handed[0].ticket, Result::Built);
    for (const Result again : { Result::Built, Result::Found, Result::Refused, Result::HeldForBudget, Result::HeldNoFrame }) {
        list.answer(handed[0].ticket, again);
    }
    const Counts counts = list.counts();
    QCOMPARE(counts.done, uint32_t(1));
    QCOMPARE(counts.waiting, uint32_t(0));
    QCOMPARE(counts.handed, uint32_t(0));
    QCOMPARE(counts.unknownTickets, uint64_t(5));
    QCOMPARE(counts.built, uint64_t(1));
    QVERIFY(!list.anythingOpen());
    QVERIFY(take(list, 16, 2, 5 * S).empty());
}

void BuildAheadListTests::testAnUnknownTicketIsCountedAndChangesNothing() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    const std::vector<Handed> handed = take(list, 1, 1, 1 * S);
    list.answer(0, Result::Built);
    list.answer(handed[0].ticket + 1000, Result::HeldForBudget);
    const Counts counts = list.counts();
    QCOMPARE(counts.unknownTickets, uint64_t(2));
    QCOMPARE(counts.handed, uint32_t(1));
    QCOMPARE(counts.done, uint32_t(0));
    QCOMPARE(counts.waiting, uint32_t(0));
}

void BuildAheadListTests::testARefusedPairIsDoneStaysKnownAndIsNeverHandedAgainUntilANewVisit() {
    List list;
    PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    list.ask(pairNumber(pipeline, 1));
    {
        const std::vector<Handed> handed = take(list, 1, 1, 1 * S);   // (its copy of the pair ends with this block)
        QCOMPARE((int)handed.size(), 1);
        list.refuse(handed[0].ticket);
    }
    Counts counts = list.counts();
    QCOMPARE(counts.refusedByTheDrain, uint64_t(1));
    QCOMPARE(counts.refused, uint64_t(0));          // the backend's own count is not touched
    QCOMPARE(counts.built + counts.found, uint64_t(0));
    QCOMPARE(counts.done, uint32_t(1));
    QCOMPARE(counts.handed, uint32_t(0));
    QCOMPARE(counts.waiting, uint32_t(1));
    // it is not asked again every frame: an equal pair is known, and no later take hands it, however late
    for (int frame = 2; frame < 40; ++frame) {
        QCOMPARE(list.ask(pairNumber(pipeline, 0)), List::Asked::Equal);
        for (const Handed& one : take(list, 16, frame, frame * 10 * S)) {
            QCOMPARE(one.pair.strides[0], uint16_t(1));
            list.answer(one.ticket, Result::HeldForBudget);
        }
    }
    QCOMPARE(list.counts().added, uint32_t(2));
    // the list still holds the refused pair's objects (that is what makes "equal" sound)
    std::weak_ptr<Pipeline> watch = pipeline;
    pipeline.reset();
    QVERIFY(!watch.expired());
    // only a new visit ends the refusal
    list.newVisit();
    QVERIFY(watch.expired());
    const PipelinePointer next = aPipeline();
    QCOMPARE(list.ask(pairNumber(next, 0)), List::Asked::Added);
}

void BuildAheadListTests::testRefuseObeysTheLateTicketRuleAndNeverMovesADonePair() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    // a ticket that is not among the handed: 0, one never given, and one handed again since
    const std::vector<Handed> one = take(list, 1, 1, 1 * S);
    list.refuse(0);
    list.refuse(one[0].ticket + 1000);
    QCOMPARE(list.counts().unknownTickets, uint64_t(2));
    QCOMPARE(list.counts().handed, uint32_t(1));
    const std::vector<Handed> two = take(list, 1, 2, 1 * S + 3 * S);   // no answer for 3 s: handed again
    QCOMPARE((int)two.size(), 1);
    QVERIFY(two[0].ticket != one[0].ticket);
    list.refuse(one[0].ticket);                                        // the old ticket's refusal arrives late
    Counts counts = list.counts();
    QCOMPARE(counts.unknownTickets, uint64_t(3));
    QCOMPARE(counts.refusedByTheDrain, uint64_t(0));
    QCOMPARE(counts.handed, uint32_t(1));
    QCOMPARE(counts.done, uint32_t(0));
    // a pair that is done never moves, by a refusal or by an answer after a refusal
    list.answer(two[0].ticket, Result::Built);
    list.refuse(two[0].ticket);
    counts = list.counts();
    QCOMPARE(counts.built, uint64_t(1));
    QCOMPARE(counts.refusedByTheDrain, uint64_t(0));
    QCOMPARE(counts.done, uint32_t(1));
    QCOMPARE(counts.unknownTickets, uint64_t(4));
    list.ask(pairNumber(pipeline, 1));
    const std::vector<Handed> three = take(list, 1, 3, 9 * S);
    list.refuse(three[0].ticket);
    for (const Result late : { Result::Built, Result::Found, Result::Refused, Result::HeldForBudget, Result::HeldNoFrame }) {
        list.answer(three[0].ticket, late);                            // cannot make a refused pair built, or waiting
    }
    list.refuse(three[0].ticket);
    counts = list.counts();
    QCOMPARE(counts.refusedByTheDrain, uint64_t(1));
    QCOMPARE(counts.built, uint64_t(1));
    QCOMPARE(counts.found, uint64_t(0));
    QCOMPARE(counts.heldForBudget + counts.heldNoFrame, uint64_t(0));
    QCOMPARE(counts.done, uint32_t(2));
    QCOMPARE(counts.waiting, uint32_t(0));
    QCOMPARE(counts.unknownTickets, uint64_t(10));
    QVERIFY(!list.anythingOpen());
}

void BuildAheadListTests::testRefuseSaysNothingAboutWhichDrainFrameRan() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    list.ask(pairNumber(pipeline, 1));
    const std::vector<Handed> first = take(list, 1, 1, 1 * S);             // drain frame 1 hands pair 0
    const std::vector<Handed> second = take(list, 1, 2, 1 * S + 7 * MS);   // drain frame 2 hands pair 1
    list.refuse(second[0].ticket);                                         // the drain refuses frame 2's pair
    // had that counted as "frame 2 ran", pair 0 would go back now; it stays handed until the backstop
    QVERIFY(take(list, 1, 3, 1 * S + 14 * MS).empty());
    QCOMPARE(list.counts().handedAgain, uint64_t(0));
    QCOMPARE(list.counts().handed, uint32_t(1));
}

void BuildAheadListTests::testAnAnswerNeverGrowsATable() {
    // (where the room is given is read from the source in BuildAheadTests; here by behaviour:)
    // a whole visit's pairs done, a new visit, the same again
    QVERIFY(List::DONE_ROOM >= MAX_PAIRS_A_VISIT);
    List list;
    const PipelinePointer pipeline = aPipeline();
    for (int visit = 0; visit < 2; ++visit) {
        for (uint16_t i = 0; i < MAX_PAIRS_A_VISIT; ++i) {
            QCOMPARE(list.ask(pairNumber(pipeline, i)), List::Asked::Added);
        }
        uint64_t frame = 0;
        while (list.anythingOpen()) {
            ++frame;
            for (const Handed& one : take(list, 16, frame, (int64_t)frame * 7 * MS)) {
                list.answer(one.ticket, Result::Found);
            }
        }
        QCOMPARE(list.counts().done, uint32_t(MAX_PAIRS_A_VISIT));
        list.newVisit();
    }
}

void BuildAheadListTests::testHeldWithNoFrameGoesBackToTheFrontWithItsOwnCount() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    for (uint16_t i = 0; i < 3; ++i) {
        list.ask(pairNumber(pipeline, i));
    }
    const std::vector<Handed> handed = take(list, 2, 1, 1 * S);
    list.answer(handed[1].ticket, Result::HeldNoFrame);
    list.answer(handed[0].ticket, Result::HeldNoFrame);
    const Counts counts = list.counts();
    QCOMPARE(counts.heldNoFrame, uint64_t(2));
    QCOMPARE(counts.heldForBudget, uint64_t(0));
    QCOMPARE(counts.waiting, uint32_t(3));
    QCOMPARE(counts.done, uint32_t(0));
    QVERIFY(list.anythingOpen());
    const std::vector<Handed> again = take(list, 3, 2, 1 * S + 7 * MS);
    QCOMPARE((int)again.size(), 3);
    QCOMPARE(again[0].pair.strides[0], uint16_t(0));
    QCOMPARE(again[1].pair.strides[0], uint16_t(1));
    QCOMPARE(again[2].pair.strides[0], uint16_t(2));
}

void BuildAheadListTests::testTheDrainStepFollowsItsOrder() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    size_t max = 99;
    // nothing waits: nothing, behind the loading screen and after it, whatever the ride flag says
    QCOMPARE(drainStep(list, max), Drain::Nothing);
    QCOMPARE(max, size_t(0));
    list.setPresented(true);
    QCOMPARE(drainStep(list, max), Drain::Nothing);          // a ride in view (the start value), nothing waiting
    QCOMPARE(list.counts().heldForARide, uint64_t(0));       // the step itself counts nothing
    list.setPresented(false);
    list.ask(pairNumber(pipeline, 0));
    // behind the loading screen the ride flag is not read: 16, with the flag true (its start value) and false
    QVERIFY(list.rideInView());
    QCOMPARE(drainStep(list, max), Drain::Take);
    QCOMPARE(max, TAKE_WHILE_LOADING);
    list.setRideInView(false);
    QCOMPARE(drainStep(list, max), Drain::Take);
    QCOMPARE(max, TAKE_WHILE_LOADING);
    // a presented world with a ride in view: held, nothing taken
    list.setPresented(true);
    list.setRideInView(true);
    max = 99;
    QCOMPARE(drainStep(list, max), Drain::HeldForARide);
    QCOMPARE(max, size_t(0));
    // a presented world with no ride in view: one, while the bucket shows a token
    list.setRideInView(false);
    QCOMPARE(drainStep(list, max), Drain::Take);
    QCOMPARE(max, TAKE_WHEN_PRESENTED);
    int64_t now = 1 * S;
    for (uint32_t i = 0; i < Budget::BUCKET; ++i) {
        list.frameBegan(now);
        list.built(1.0);
        now += 7 * MS;
    }
    QCOMPARE(list.tokens(), uint32_t(0));
    QCOMPARE(drainStep(list, max), Drain::Take);             // still a take: it looks for pairs with no answer
    QCOMPARE(max, size_t(0));
    QVERIFY(take(list, max, 1, now).empty());                // and hands nothing
    QCOMPARE(list.counts().waiting, uint32_t(1));
    // the second arrival of a session: presented goes false again and the loading rule is back
    list.setPresented(false);
    list.setRideInView(true);
    QCOMPARE(drainStep(list, max), Drain::Take);
    QCOMPARE(max, TAKE_WHILE_LOADING);
    // a pair that is only handed (none waiting) still counts as open
    const std::vector<Handed> handed = take(list, 16, 2, now);
    QCOMPARE((int)handed.size(), 1);
    QCOMPARE(drainStep(list, max), Drain::Take);
    list.answer(handed[0].ticket, Result::Found);
    QCOMPARE(drainStep(list, max), Drain::Nothing);
}

void BuildAheadListTests::testStopHandingEndsTheDrainAndTheAsksAndLetsGoOfNothing() {
    List list;
    PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    list.ask(pairNumber(pipeline, 1));
    const long held = pipeline.use_count();
    size_t max = 0;
    QCOMPARE(drainStep(list, max), Drain::Take);
    list.stopHanding();
    QVERIFY(list.stopped());
    QCOMPARE(pipeline.use_count(), held);                    // nothing was let go
    QCOMPARE(drainStep(list, max), Drain::Nothing);          // although two pairs wait
    QCOMPARE(max, size_t(0));
    QVERIFY(!list.hasRoom());
    QCOMPARE(list.ask(pairNumber(pipeline, 2)), List::Asked::NoRoom);
    QCOMPARE(list.counts().waiting, uint32_t(2));
    QVERIFY(list.counts().stopped);
    // a new visit lets go as always, and still gives no room
    list.newVisit();
    QCOMPARE(pipeline.use_count(), 1L);
    QVERIFY(!list.hasRoom());
    QCOMPARE(list.ask(pairNumber(pipeline, 3)), List::Asked::NoRoom);
    QCOMPARE(drainStep(list, max), Drain::Nothing);
    list.close();
    QVERIFY(!list.hasRoom());
}

void BuildAheadListTests::testTheCountsTextSaysEveryCount() {
    List list;
    const PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    const std::string before = text(list.counts());
    for (const char* words : { "asked 1", "equal 0", "no room 0", "added 1", "waiting 1", "handed 0", "done 0", "built 0",
            "found kept 0", "refused 0", "refused by the drain 0", "held for the budget 0", "held with no frame recorded 0",
            "for no ticket of the list 0", "handed again after no answer 0", "drain frames held for a ride 0", "visits 0",
            "into this visit 0", "since the start 0", "let go past the cap of 48: 0", "let go after one carry 0",
            "own content's translucent twins asked 0",
            "tokens 8", "a ride in view yes", "the world presented no", "the main view's drain job named NO and ran NO" }) {
        QVERIFY2(before.find(words) != std::string::npos, words);
    }
    QVERIFY(before.find("STOPPED") == std::string::npos);
    list.noteDrainSeen();
    list.stopHanding();
    const std::string after = text(list.counts());
    QVERIFY(after.find("the main view's drain job named NO and ran yes") != std::string::npos);
    QVERIFY(after.find("STOPPED") != std::string::npos);
    list.noteTwinAsked();
    list.noteTwinAsked();
    QCOMPARE(list.counts().twinsAsked, uint64_t(2));
    QVERIFY(text(list.counts()).find("own content's translucent twins asked 2") != std::string::npos);
}

void BuildAheadListTests::testTheDrainHasOneOwnerSetOnce() {
    List list;
    int main = 0, second = 0;
    QVERIFY(!list.hasDrainOwner());
    QVERIFY(!list.isDrainOwner(&main));
    QVERIFY(!list.isDrainOwner(nullptr));          // no owner yet: nobody is it, a null identity least of all
    QVERIFY(!list.setDrainOwner(nullptr));
    QVERIFY(!list.hasDrainOwner());
    QVERIFY(list.setDrainOwner(&main));
    QVERIFY(list.isDrainOwner(&main));
    QVERIFY(!list.isDrainOwner(&second));
    QVERIFY(!list.isDrainOwner(nullptr));
    QVERIFY(!list.setDrainOwner(&second));         // a second, different owner is refused
    QVERIFY(list.isDrainOwner(&main));
    QVERIFY(!list.isDrainOwner(&second));
    QVERIFY(list.setDrainOwner(&main));            // the same again: still the owner
    // a new visit, a stop and the end leave the owner as it is
    list.newVisit();
    list.stopHanding();
    list.close();
    QVERIFY(list.isDrainOwner(&main));
    QVERIFY(!list.setDrainOwner(&second));
    QVERIFY(text(list.counts()).find("the main view's drain job named yes") != std::string::npos);
}

void BuildAheadListTests::testAQueuedPairHoldsItsPipelineAndProgram() {
    List list;
    std::weak_ptr<Pipeline> pipelineSeen;
    std::weak_ptr<Shader> programSeen;
    std::weak_ptr<Stream::Format> formatSeen;
    {
        ShaderPointer program = aProgram();
        PipelinePointer pipeline = Pipeline::create(program, std::make_shared<State>());
        Stream::FormatPointer format = std::make_shared<Stream::Format>();
        pipelineSeen = pipeline;
        programSeen = program;
        formatSeen = format;
        Pair pair = pairNumber(pipeline, 0);
        pair.format = format;
        QCOMPARE(list.ask(pair), List::Asked::Added);
    }
    // every other holder is gone: the list alone keeps the three alive, waiting, handed and done alike
    QVERIFY(!pipelineSeen.expired() && !programSeen.expired() && !formatSeen.expired());
    QCOMPARE(pipelineSeen.lock()->getProgram().get(), programSeen.lock().get());
    uint64_t ticket = 0;
    {
        const std::vector<Handed> handed = take(list, 1, 1, 1 * S);
        ticket = handed[0].ticket;
    }
    QVERIFY(!pipelineSeen.expired() && !programSeen.expired() && !formatSeen.expired());
    list.answer(ticket, Result::Built);
    QVERIFY(!pipelineSeen.expired() && !programSeen.expired() && !formatSeen.expired());
    list.newVisit();
    QVERIFY(pipelineSeen.expired() && programSeen.expired() && formatSeen.expired());
}

void BuildAheadListTests::testNewVisitLetsGoOfEverythingAndLeavesTheRideFlag() {
    List list;
    list.setRideInView(false);
    list.setPresented(true);
    std::vector<std::weak_ptr<Pipeline>> seen;
    for (uint16_t i = 0; i < 300; ++i) {
        const PipelinePointer pipeline = aPipeline();
        seen.push_back(pipeline);
        list.ask(pairNumber(pipeline, i));
    }
    const std::vector<Handed> handed = take(list, 3, 1, 1 * S);
    list.answer(handed[0].ticket, Result::Built);         // one done, two handed, 253 waiting
    QVERIFY(!list.hasRoom());
    int alive = 0;
    for (const auto& one : seen) {
        alive += !one.expired();
    }
    QCOMPARE(alive, 256);                                  // the 256 the list took; the 44 refused pairs' pipelines are gone
    const uint64_t lastTicket = handed[2].ticket;
    list.newVisit();
    Counts counts = list.counts();
    QCOMPARE(counts.added, uint32_t(0));
    QCOMPARE(counts.waiting + counts.handed + counts.done, uint32_t(0));
    QCOMPARE(counts.visits, uint64_t(1));
    // the visit number an asker of one fixed set of pairs compares against: 1 at the start, one more a visit
    QCOMPARE(list.visit(), uint64_t(2));
    QCOMPARE(gpu::buildahead::List().visit(), uint64_t(1));
    QVERIFY(list.hasRoom());
    QVERIFY(!list.anythingOpen());
    QVERIFY(!list.rideInView());                           // untouched
    QVERIFY(list.presented());                             // untouched
    // an answer of the visit before: unknown now, nothing changes
    list.answer(handed[1].ticket, Result::HeldForBudget);
    counts = list.counts();
    QCOMPARE(counts.unknownTickets, uint64_t(1));
    QCOMPARE(counts.waiting, uint32_t(0));
    // the next visit has its own 256, and its tickets go on from the last one
    const PipelinePointer pipeline = aPipeline();
    int added = 0;
    for (uint16_t i = 0; i < 300; ++i) {
        added += list.ask(pairNumber(pipeline, i)) == List::Asked::Added;
    }
    QCOMPARE(added, 256);
    const std::vector<Handed> next = take(list, 1, 2, 2 * S);
    QVERIFY(next[0].ticket > lastTicket);
}

void BuildAheadListTests::testAKindSeenStaysSeenOverANewVisitUntilTheEnd() {
    using gpu::buildahead::Seen;
    List list;
    QVERIFY(!list.seen(Seen::SimpleShapes));               // nothing is seen at the start
    list.noteSeen(Seen::SimpleShapes);
    QVERIFY(list.seen(Seen::SimpleShapes));
    list.noteSeen(Seen::SimpleShapes);                     // again: still seen, nothing else changes
    QVERIFY(list.seen(Seen::SimpleShapes));
    const Counts before = list.counts();
    QCOMPARE(before.asks, uint64_t(0));                    // a note is not an ask
    QCOMPARE(before.added, uint32_t(0));
    QVERIFY(!list.anythingOpen());
    list.newVisit();                                       // a new visit keeps it (objects that outlive a world change)
    QVERIFY(list.seen(Seen::SimpleShapes));
    QCOMPARE(list.visit(), uint64_t(2));
    list.close();                                          // only the end clears it
    QVERIFY(!list.seen(Seen::SimpleShapes));
}

namespace {

Pair markedPairNumber(const PipelinePointer& pipeline, uint16_t number) {
    Pair pair = pairNumber(pipeline, number);
    pair.keptOverVisits = true;
    return pair;
}

}

void BuildAheadListTests::testAWorldChangeCarriesOnlyMarkedPairsThatAreNotDone() {
    List list;
    const PipelinePointer markedDone = aPipeline(), markedHanded = aPipeline(), markedWaiting = aPipeline();
    PipelinePointer plainHanded = aPipeline(), plainWaiting = aPipeline();
    const std::weak_ptr<Pipeline> plainHandedSeen = plainHanded, plainWaitingSeen = plainWaiting;
    list.ask(markedPairNumber(markedDone, 0));
    list.ask(pairNumber(plainHanded, 1));
    list.ask(markedPairNumber(markedHanded, 2));
    list.ask(markedPairNumber(markedWaiting, 3));
    list.ask(pairNumber(plainWaiting, 4));
    std::vector<Handed> handed = take(list, 3, 1, 1 * S);
    list.answer(handed[0].ticket, Result::Built);          // one marked pair is done; two handed; two wait
    const uint64_t carriedHandedTicket = handed[2].ticket;
    handed.clear();                                        // (the drain's copies hold the objects too: let them go)
    plainHanded.reset();
    plainWaiting.reset();
    QVERIFY(!plainHandedSeen.expired() && !plainWaitingSeen.expired());   // the list holds them
    list.newVisit();
    Counts counts = list.counts();
    QCOMPARE(counts.added, uint32_t(2));                   // the two carried count in the new visit
    QCOMPARE(counts.waiting, uint32_t(2));
    QCOMPARE(counts.handed, uint32_t(0));
    QCOMPARE(counts.done, uint32_t(0));                    // the done one was let go, marked or not
    QCOMPARE(counts.carriedOver, uint32_t(2));
    QCOMPARE(counts.carriedOverEver, uint64_t(2));
    QCOMPARE(counts.pastTheKeptCap, uint64_t(0));
    QVERIFY(list.anythingOpen());
    QVERIFY(list.hasRoom());
    QVERIFY(plainHandedSeen.expired() && plainWaitingSeen.expired());     // the unmarked ones were let go
    // the done pair is not known any more (an ask adds it); the carried ones are (an ask is equal)
    QCOMPARE(list.ask(markedPairNumber(markedHanded, 2)), List::Asked::Equal);
    QCOMPARE(list.ask(markedPairNumber(markedWaiting, 3)), List::Asked::Equal);
    // a late answer for the carried pair's old ticket changes nothing
    list.answer(carriedHandedTicket, Result::Built);
    counts = list.counts();
    QCOMPARE(counts.unknownTickets, uint64_t(1));
    QCOMPARE(counts.waiting, uint32_t(2));
    QCOMPARE(counts.built, uint64_t(1));
    // the handed one comes first (it was asked first), each with a new ticket
    const std::vector<Handed> next = take(list, 2, 2, 2 * S);
    QCOMPARE(next.size(), size_t(2));
    QVERIFY(next[0].pair.pipeline == markedHanded);
    QVERIFY(next[1].pair.pipeline == markedWaiting);
    QVERIFY(next[0].ticket > carriedHandedTicket);
    QVERIFY(!next[0].pair.carried && !next[1].pair.carried);   // asked again above: each may be carried once more
    const std::string words = text(list.counts());
    QVERIFY2(words.find("into this visit 2, since the start 2") != std::string::npos, words.c_str());
}

void BuildAheadListTests::testACarriedPairRidesOneWorldChangeUnlessAskedAgain() {
    List list;
    PipelinePointer once = aPipeline(), askedAgain = aPipeline(), built = aPipeline();
    const std::weak_ptr<Pipeline> onceSeen = once, askedAgainSeen = askedAgain, builtSeen = built;
    list.ask(markedPairNumber(once, 0));
    list.ask(markedPairNumber(askedAgain, 1));
    list.ask(markedPairNumber(built, 2));
    take(list, 3, 1, S / 2);                               // a drain frame ran in the first world: the change spends a carry
    list.newVisit();                                       // the first world change: all three ride
    QCOMPARE(list.counts().carriedOver, uint32_t(3));
    // in the second world: one is asked again by its living asker, one is built, one is neither
    QCOMPARE(list.ask(markedPairNumber(askedAgain, 1)), List::Asked::Equal);
    QCOMPARE(list.ask(pairNumber(once, 0)), List::Asked::Equal);   // an equal ask WITHOUT the mark does not renew it
    std::vector<Handed> handed = take(list, 3, 2, 1 * S);
    QCOMPARE(handed.size(), size_t(3));
    list.answer(handed[2].ticket, Result::Built);
    handed.clear();                                        // (the drain's copies hold the objects too: let them go)
    once.reset();
    askedAgain.reset();
    built.reset();
    list.newVisit();                                       // the second world change
    Counts counts = list.counts();
    QCOMPARE(counts.carriedOver, uint32_t(1));             // only the one asked again
    QCOMPARE(counts.carriedOverEver, uint64_t(4));
    QCOMPARE(counts.added, uint32_t(1));
    QCOMPARE(counts.letGoAfterACarry, uint64_t(1));        // `once`: counted, and one log line for this world change
    QVERIFY2(text(counts).find("let go after one carry 1") != std::string::npos, text(counts).c_str());
    take(list, 1, 3, 2 * S);                               // a drain frame in the third world too
    QVERIFY(onceSeen.expired());                           // carried once, never built or asked again: let go
    QVERIFY(builtSeen.expired());                          // done: let go
    QVERIFY(!askedAgainSeen.expired());
    list.newVisit();                                       // the third: nobody asked it again in between
    counts = list.counts();
    QCOMPARE(counts.carriedOver, uint32_t(0));
    QCOMPARE(counts.added, uint32_t(0));
    QCOMPARE(counts.letGoAfterACarry, uint64_t(2));
    QVERIFY(!list.anythingOpen());
    QVERIFY(askedAgainSeen.expired());
}

// entry 57 commit 11: the application's start-up is two world changes before the first world, and a refused move
// is two in a row; the own avatar asks before either
void BuildAheadListTests::testAWorldChangeWithNoDrainFrameSinceTheLastSpendsNoCarry() {
    List list;
    PipelinePointer marked = aPipeline(), other = aPipeline(), plain = aPipeline();
    const std::weak_ptr<Pipeline> markedSeen = marked, otherSeen = other, plainSeen = plain;
    list.ask(markedPairNumber(marked, 0));
    list.ask(markedPairNumber(other, 1));
    list.ask(pairNumber(plain, 2));
    marked.reset();
    other.reset();
    plain.reset();
    // (a) two world changes, no drain frame before or between them: every marked pair still waits, none is let
    // go, none is counted as spent; (d) the unmarked pair is let go at the first, as ever
    list.newVisit();
    QVERIFY(plainSeen.expired());
    list.newVisit();
    list.newVisit();
    Counts counts = list.counts();
    QCOMPARE(counts.visits, uint64_t(3));
    QCOMPARE(counts.carriedOver, uint32_t(2));
    QCOMPARE(counts.waiting, uint32_t(2));
    QCOMPARE(counts.added, uint32_t(2));
    QCOMPARE(counts.pastTheKeptCap, uint64_t(0));
    QCOMPARE(counts.letGoAfterACarry, uint64_t(0));
    QVERIFY(!markedSeen.expired() && !otherSeen.expired());
    // the first change AFTER a drain frame ran spends the one carry: both go over, marked carried
    std::vector<Handed> handed = take(list, 1, 1, 1 * S);
    QCOMPARE(handed.size(), size_t(1));
    QVERIFY(!handed[0].pair.carried);                      // the three changes above spent nothing
    handed.clear();
    list.newVisit();
    counts = list.counts();
    QCOMPARE(counts.carriedOver, uint32_t(2));
    QCOMPARE(counts.letGoAfterACarry, uint64_t(0));
    // a change with no drain frame since: they go over as they came, STILL marked carried
    list.newVisit();
    QCOMPARE(list.counts().carriedOver, uint32_t(2));
    QCOMPARE(list.counts().letGoAfterACarry, uint64_t(0));
    handed = take(list, 2, 2, 2 * S);
    QCOMPARE(handed.size(), size_t(2));
    QVERIFY(handed[0].pair.carried && handed[1].pair.carried);
    handed.clear();
    // (b) the next change after a drain frame ran, the carried pairs still not built: let go, counted
    list.newVisit();
    counts = list.counts();
    QCOMPARE(counts.carriedOver, uint32_t(0));
    QCOMPARE(counts.added, uint32_t(0));
    QCOMPARE(counts.letGoAfterACarry, uint64_t(2));
    QVERIFY(markedSeen.expired() && otherSeen.expired());
    QVERIFY(!list.anythingOpen());
    const std::string words = text(counts);
    QVERIFY2(words.find("let go after one carry 2; own content's translucent twins asked 0") != std::string::npos, words.c_str());
    // the cap holds over a change that spends nothing too (c): 49 marked, 48 go over, 1 let go
    List many;
    const PipelinePointer pipeline = aPipeline();
    for (uint16_t i = 0; i < MAX_KEPT_OVER_A_VISIT + 1; ++i) {
        many.ask(markedPairNumber(pipeline, i));
    }
    many.newVisit();
    many.newVisit();
    QCOMPARE(many.counts().carriedOver, MAX_KEPT_OVER_A_VISIT);
    QCOMPARE(many.counts().pastTheKeptCap, uint64_t(1));
    QCOMPARE(many.counts().letGoAfterACarry, uint64_t(0));
}

void BuildAheadListTests::testOneMoreMarkedPairThanTheCapKeepsTheCapInsideTheVisitsCount() {
    List list;
    QCOMPARE(MAX_KEPT_OVER_A_VISIT, uint32_t(48));
    std::vector<std::weak_ptr<Pipeline>> seen;
    for (uint16_t i = 0; i < MAX_KEPT_OVER_A_VISIT + 1; ++i) {
        const PipelinePointer pipeline = aPipeline();
        seen.push_back(pipeline);
        list.ask(markedPairNumber(pipeline, i));
    }
    take(list, 2, 1, 1 * S);                               // two of them handed: the cap is over both tables
    list.newVisit();
    Counts counts = list.counts();
    QCOMPARE(counts.carriedOver, MAX_KEPT_OVER_A_VISIT);
    QCOMPARE(counts.added, MAX_KEPT_OVER_A_VISIT);
    QCOMPARE(counts.waiting, MAX_KEPT_OVER_A_VISIT);
    QCOMPARE(counts.pastTheKeptCap, uint64_t(1));
    int alive = 0;
    for (const auto& one : seen) {
        alive += !one.expired();
    }
    QCOMPARE(alive, int(MAX_KEPT_OVER_A_VISIT));
    QVERIFY(seen.back().expired());                        // the last asked is the one let go
    // the carried pairs are INSIDE the new visit's 256, not beside them
    const PipelinePointer pipeline = aPipeline();
    int added = 0;
    for (uint16_t i = 0; i < 300; ++i) {
        added += list.ask(pairNumber(pipeline, i)) == List::Asked::Added;
    }
    QCOMPARE(added, int(MAX_PAIRS_A_VISIT - MAX_KEPT_OVER_A_VISIT));
    QVERIFY(!list.hasRoom());
    // a world that marks hundreds: the next visit starts with the cap, never more
    list.newVisit();
    List many;
    for (uint16_t i = 0; i < 300; ++i) {
        many.ask(markedPairNumber(pipeline, i));
    }
    many.newVisit();
    counts = many.counts();
    QCOMPARE(counts.added, MAX_KEPT_OVER_A_VISIT);
    QCOMPARE(counts.pastTheKeptCap, uint64_t(MAX_PAIRS_A_VISIT - MAX_KEPT_OVER_A_VISIT));
    const std::string words = text(counts);
    QVERIFY2(words.find("let go past the cap of 48: 208") != std::string::npos, words.c_str());
}

void BuildAheadListTests::testAnEqualMarkedAskMarksThePairTheListHolds() {
    List list;
    const PipelinePointer waits = aPipeline(), isHanded = aPipeline(), isDone = aPipeline();
    list.ask(pairNumber(isDone, 0));
    list.ask(pairNumber(isHanded, 1));
    list.ask(pairNumber(waits, 2));
    const std::vector<Handed> handed = take(list, 2, 1, 1 * S);
    list.answer(handed[0].ticket, Result::Found);
    QCOMPARE(list.ask(markedPairNumber(isDone, 0)), List::Asked::Equal);
    QCOMPARE(list.ask(markedPairNumber(isHanded, 1)), List::Asked::Equal);
    QCOMPARE(list.ask(markedPairNumber(waits, 2)), List::Asked::Equal);
    QCOMPARE(list.counts().added, uint32_t(3));            // nothing was added by the marked asks
    list.newVisit();
    const Counts counts = list.counts();
    QCOMPARE(counts.carriedOver, uint32_t(2));             // the handed and the waiting one; the done one is never carried
    // an asker cannot say "carried": the list clears it on the way in
    List other;
    Pair lying = markedPairNumber(waits, 5);
    lying.carried = true;
    other.ask(lying);
    other.newVisit();
    QCOMPARE(other.counts().carriedOver, uint32_t(1));
}

void BuildAheadListTests::testTheHoldsTargetIncludesCarriedPairs() {
    using gpu::buildahead::ArrivalHold;
    List list;
    list.noteDrainSeen();
    const PipelinePointer pipeline = aPipeline();
    list.ask(markedPairNumber(pipeline, 0));
    list.ask(markedPairNumber(pipeline, 1));
    list.ask(pairNumber(pipeline, 2));
    list.newVisit();
    ArrivalHold hold;
    QVERIFY(!hold.ready(list, false, 10 * S));             // the two carried pairs are open: the hold begins
    QVERIFY(hold.began());
    const std::vector<Handed> handed = take(list, 16, 1, 10 * S);
    QCOMPARE(handed.size(), size_t(2));
    list.answer(handed[0].ticket, Result::Built);
    QVERIFY(!hold.ready(list, false, 10 * S + S / 10));
    list.answer(handed[1].ticket, Result::Found);
    QVERIFY(hold.ready(list, false, 10 * S + S / 5));
    QVERIFY(!hold.summary().atCeiling);
    QCOMPARE(hold.summary().left, uint32_t(0));
}

void BuildAheadListTests::testAStoppedOrClosedListCarriesNothing() {
    PipelinePointer pipeline = aPipeline();
    const std::weak_ptr<Pipeline> seen = pipeline;
    {
        List list;
        list.ask(markedPairNumber(pipeline, 0));
        list.stopHanding();
        list.newVisit();
        const Counts counts = list.counts();
        QCOMPARE(counts.carriedOver, uint32_t(0));
        QCOMPARE(counts.waiting, uint32_t(0));
        QCOMPARE(counts.pastTheKeptCap, uint64_t(0));
        QVERIFY(!list.anythingOpen());
    }
    {
        List list;
        list.ask(markedPairNumber(pipeline, 0));
        list.close();
        QCOMPARE(list.counts().carriedOver, uint32_t(0));
        QCOMPARE(list.counts().waiting, uint32_t(0));
        list.newVisit();
        QCOMPARE(list.counts().carriedOver, uint32_t(0));
    }
    pipeline.reset();
    QVERIFY(seen.expired());
}

void BuildAheadListTests::testTheHoldDoesNotBeginWithNothingOpenNoDrainAStopOrAPassedCeiling() {
    using gpu::buildahead::ArrivalHold;
    {
        List list;                                         // nothing open
        list.noteDrainSeen();
        ArrivalHold hold;
        QVERIFY(hold.ready(list, false, 1 * S));
        QVERIFY(!hold.began());
        QVERIFY(!hold.summary().held);
    }
    const PipelinePointer pipeline = aPipeline();
    {
        List list;                                         // pairs wait, but no drain job has ever run
        list.ask(pairNumber(pipeline, 1));
        ArrivalHold hold;
        QVERIFY(hold.ready(list, false, 1 * S));
        QVERIFY(!hold.began());
    }
    {
        List list;                                         // the gate's ceiling has passed already
        list.noteDrainSeen();
        list.ask(pairNumber(pipeline, 1));
        ArrivalHold hold;
        QVERIFY(hold.ready(list, true, 1 * S));
        QVERIFY(!hold.began());
    }
    {
        List list;                                         // stopped (a lost device)
        list.noteDrainSeen();
        list.ask(pairNumber(pipeline, 1));
        list.stopHanding();
        ArrivalHold hold;
        QVERIFY(hold.ready(list, false, 1 * S));
        QVERIFY(!hold.began());
    }
}

void BuildAheadListTests::testTheHoldWaitsForThePairsAskedBeforeItBeganAndNoOthers() {
    using gpu::buildahead::ArrivalHold;
    List list;
    list.noteDrainSeen();
    const PipelinePointer pipeline = aPipeline();
    for (uint16_t i = 0; i < 3; ++i) {
        list.ask(pairNumber(pipeline, i));
    }
    ArrivalHold hold;
    QVERIFY(!hold.ready(list, false, 10 * S));             // the hold begins: its target is the three
    QVERIFY(hold.began());
    QVERIFY(!hold.ended());
    list.ask(pairNumber(pipeline, 7));                     // asked after it began: counted, not waited for
    const std::vector<Handed> handed = take(list, 3, 1, 10 * S);
    QCOMPARE(handed.size(), size_t(3));
    list.answer(handed[0].ticket, Result::Built);
    list.answer(handed[1].ticket, Result::Found);
    QVERIFY(!hold.ready(list, false, 10 * S + S / 10));    // two of three done
    list.answer(handed[2].ticket, Result::HeldForBudget);  // sent back: still not done
    QVERIFY(!hold.ready(list, false, 10 * S + S / 5));
    const std::vector<Handed> again = take(list, 1, 2, 10 * S + S / 4);
    QCOMPARE(again.size(), size_t(1));                     // the pair sent back comes first, before the later ask
    list.answer(again[0].ticket, Result::Built);
    QVERIFY(hold.ready(list, false, 10 * S + S / 2));      // the three are done; the fourth still waits
    QVERIFY(hold.ended());
    QVERIFY(list.anythingOpen());
    const ArrivalHold::Summary summary = hold.summary();
    QVERIFY(summary.held);
    QVERIFY(!summary.atCeiling);
    QCOMPARE(summary.ms, 500.0);
    QCOMPARE(summary.built, uint64_t(2));
    QCOMPARE(summary.left, uint32_t(0));
    QCOMPARE(summary.askedAfter, uint32_t(1));
    QVERIFY(hold.ready(list, false, 99 * S));              // ended: true from here on, nothing read
    QCOMPARE(hold.summary().ms, 500.0);
    hold.reset();                                          // a new arrival
    QVERIFY(!hold.began());
    QVERIFY(!hold.ready(list, false, 100 * S));            // the fourth pair is open: a new hold begins
}

void BuildAheadListTests::testTheHoldEndsAtTheGatesCeilingItsOwnCeilingOrAStop() {
    using gpu::buildahead::ArrivalHold;
    const PipelinePointer pipeline = aPipeline();
    {
        List list;                                         // the gate's ceiling
        list.noteDrainSeen();
        list.ask(pairNumber(pipeline, 1));
        list.ask(pairNumber(pipeline, 2));
        ArrivalHold hold;
        QVERIFY(!hold.ready(list, false, 1 * S));
        QVERIFY(hold.ready(list, true, 2 * S));
        QVERIFY(hold.summary().atCeiling);
        QCOMPARE(hold.summary().left, uint32_t(2));
        QCOMPARE(hold.summary().ms, 1000.0);
    }
    {
        List list;                                         // its own ceiling: 5 s after it began
        list.noteDrainSeen();
        list.ask(pairNumber(pipeline, 1));
        ArrivalHold hold;
        QVERIFY(!hold.ready(list, false, 1 * S));
        QVERIFY(!hold.ready(list, false, 1 * S + ArrivalHold::OWN_CEILING_NS - 1));
        QVERIFY(hold.ready(list, false, 1 * S + ArrivalHold::OWN_CEILING_NS));
        QVERIFY(hold.summary().atCeiling);
        QCOMPARE(hold.summary().left, uint32_t(1));
    }
    {
        List list;                                         // a stop while it holds
        list.noteDrainSeen();
        list.ask(pairNumber(pipeline, 1));
        ArrivalHold hold;
        QVERIFY(!hold.ready(list, false, 1 * S));
        list.stopHanding();
        QVERIFY(hold.ready(list, false, 1 * S + 1));
        QVERIFY(hold.summary().atCeiling);
    }
}

void BuildAheadListTests::testCloseLetsGoOfEverythingAndRefusesEveryLaterAsk() {
    List list;
    std::vector<std::weak_ptr<Pipeline>> seen;
    for (uint16_t i = 0; i < 20; ++i) {
        const PipelinePointer pipeline = aPipeline();
        seen.push_back(pipeline);
        list.ask(pairNumber(pipeline, i));
    }
    uint64_t ticket = 0;
    {
        const std::vector<Handed> handed = take(list, 5, 1, 1 * S);
        list.answer(handed[0].ticket, Result::Built);
        ticket = handed[1].ticket;
    }
    for (const auto& one : seen) {
        QVERIFY(!one.expired());
    }
    list.close();
    for (const auto& one : seen) {
        QVERIFY(one.expired());                            // every held Pipeline is let go by close() itself
    }
    QVERIFY(!list.hasRoom());
    QVERIFY(!list.anythingOpen());
    const PipelinePointer pipeline = aPipeline();
    QCOMPARE(list.ask(pairNumber(pipeline, 1)), List::Asked::NoRoom);
    list.newVisit();                                       // a closed list stays closed
    QVERIFY(!list.hasRoom());
    QCOMPARE(list.ask(pairNumber(pipeline, 2)), List::Asked::NoRoom);
    list.answer(ticket, Result::Built);                    // a late answer after the end: nothing
    QVERIFY(take(list, 16, 2, 2 * S).empty());
    const Counts counts = list.counts();
    QCOMPARE(counts.waiting + counts.handed + counts.done, uint32_t(0));
    QCOMPARE(counts.unknownTickets, uint64_t(1));
    QCOMPARE(pipeline.use_count(), 1L);                    // the refused asks kept nothing
}

void BuildAheadListTests::testTheLockIsFreeBetweenATakeAndItsAnswer() {
    // "while a build runs" is the time between a take and its answer. The list's mutex is not recursive, so each
    // call below would hang this test if a take, or an answer, kept the lock.
    List list;
    const PipelinePointer pipeline = aPipeline();
    list.ask(pairNumber(pipeline, 0));
    const std::vector<Handed> handed = take(list, 1, 1, 1 * S);
    QCOMPARE(list.ask(pairNumber(pipeline, 1)), List::Asked::Added);
    QCOMPARE(list.counts().handed, uint32_t(1));
    QVERIFY(list.hasRoom());
    list.frameBegan(1 * S);
    QVERIFY(list.mayBuild());
    list.built(2.0);
    list.answer(handed[0].ticket, Result::Built);
    QCOMPARE(list.ask(pairNumber(pipeline, 2)), List::Asked::Added);
    QCOMPARE(list.counts().done, uint32_t(1));
}

void BuildAheadListTests::testTheFlagsStartOnTheSafeSide() {
    List list;
    QVERIFY(list.rideInView());      // "a ride is in view" until the timer says otherwise
    QVERIFY(!list.presented());      // behind the loading screen until the arrival gate says otherwise
    QVERIFY(list.hasRoom());
    QVERIFY(!list.anythingOpen());
    QCOMPARE(list.tokens(), Budget::BUCKET);
    list.noteHeldForARide();
    QCOMPARE(list.counts().heldForARide, uint64_t(1));
    // the budget follows the list's own "presented"
    list.frameBegan(1 * S);
    list.built(1.0);
    QVERIFY(list.mayBuild());        // loading: 1 ms of 4 spent
    list.setPresented(true);
    list.frameBegan(1 * S + 7 * MS);
    list.built(1.0);
    QVERIFY(!list.mayBuild());       // presented: one a frame
    QCOMPARE(list.tokens(), Budget::BUCKET - 1);
}

void BuildAheadListTests::testTheProcessHasOneListAndEndClosesIt() {
    QVERIFY(buildahead::list() == nullptr);   // no list until a backend that builds ahead has started
    buildahead::end();                        // safe with none
    QVERIFY(buildahead::list() == nullptr);
    List* const made = buildahead::start();
    QVERIFY(made != nullptr);
    QCOMPARE(buildahead::list(), made);
    QCOMPARE(buildahead::start(), made);
    const PipelinePointer pipeline = aPipeline();
    QCOMPARE(made->ask(pairNumber(pipeline, 0)), List::Asked::Added);
    QCOMPARE(pipeline.use_count(), 2L);
    buildahead::end();
    QCOMPARE(pipeline.use_count(), 1L);       // the named line lets go of everything
    QCOMPARE(buildahead::list(), made);       // the closed object stays, and refuses
    QCOMPARE(made->ask(pairNumber(pipeline, 1)), List::Asked::NoRoom);
}
