//
//  SurfaceMailboxTests.cpp
//  tests/surface-mailbox/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SurfaceMailboxTests.h"

#include <array>
#include <climits>
#include <memory>
#include <set>

#include <QtTest/QtTest>

#include "SurfaceMailbox.h"

QTEST_MAIN(SurfaceMailboxTests)

using hifi::qml::impl::RemakeFloor;
using hifi::qml::impl::SurfaceMailbox;
using hifi::qml::impl::panelSurfaceSizeAllowed;

namespace {

int made = 0;
int released = 0;
std::set<int> alive;      // the stand-ins made and not yet released
bool releasedTwice = false;
bool lockHeld = false;            // the test lock is held right now
bool releasedUnderLock = false;   // a stand-in was released while it was

// a stand-in for a shared surface: a move-only owner that counts what is made and what is released
class FakeSurface {
public:
    using Handle = int;

    FakeSurface() = default;
    static FakeSurface make() {
        FakeSurface surface;
        surface._id = ++made;
        alive.insert(surface._id);
        return surface;
    }
    FakeSurface(const FakeSurface&) = delete;
    FakeSurface& operator=(const FakeSurface&) = delete;
    FakeSurface(FakeSurface&& other) noexcept : _id(other._id) { other._id = 0; }
    FakeSurface& operator=(FakeSurface&& other) noexcept {
        if (this != &other) {
            release();
            _id = other._id;
            other._id = 0;
        }
        return *this;
    }
    ~FakeSurface() { release(); }

    Handle handle() const { return _id; }
    explicit operator bool() const { return _id != 0; }

private:
    void release() {
        if (_id != 0) {
            ++released;
            if (alive.erase(_id) != 1) {
                releasedTwice = true;
            }
            if (lockHeld) {
                releasedUnderLock = true;
            }
            _id = 0;
        }
    }
    int _id { 0 };
};

// a lock the test can make busy, and that counts every lock and try
struct TestMutex {
    static bool busy;
    static int locks;
    static int tries;
    void lock() {
        ++locks;
        lockHeld = true;
    }
    void unlock() { lockHeld = false; }
    bool try_lock() {
        ++tries;
        if (busy) {
            return false;
        }
        lockHeld = true;
        return true;
    }
};
bool TestMutex::busy = false;
int TestMutex::locks = 0;
int TestMutex::tries = 0;

using Mailbox = SurfaceMailbox<FakeSurface, TestMutex>;
using Take = Mailbox::Take;
using GiveBack = Mailbox::GiveBack;
using Three = std::array<FakeSurface, Mailbox::COUNT>;

Three makeThree() {
    Three three;
    for (auto& surface : three) {
        surface = FakeSurface::make();
    }
    return three;
}

// new surfaces as the panel's thread makes them at a size change; what the mailbox drops is released here
void remake(Mailbox& mailbox) {
    Three dropped;
    mailbox.remake(makeThree(), dropped);
}

// one whole frame on the panel's thread: draws into a free surface and publishes it; -1 when none was free
int drawFrame(Mailbox& mailbox) {
    mailbox.frameStarted();
    const int index = mailbox.acquire();
    if (index >= 0) {
        mailbox.publish(index);
    }
    mailbox.frameEnded();
    return index;
}

}  // namespace

void SurfaceMailboxTests::init() {
    made = 0;
    released = 0;
    alive.clear();
    releasedTwice = false;
    lockHeld = false;
    releasedUnderLock = false;
    TestMutex::busy = false;
    TestMutex::locks = 0;
    TestMutex::tries = 0;
}

// after every row: no stand-in was released twice, and none while the lock was held
void SurfaceMailboxTests::cleanup() {
    QVERIFY(!releasedTwice);
    QVERIFY(!releasedUnderLock);
    QVERIFY(!lockHeld);
}

// before the first surfaces are made a frame may start (it is the one that makes them), and nothing can be drawn or taken
void SurfaceMailboxTests::testBeforeTheFirstSurfaces() {
    Mailbox mailbox;
    QVERIFY(!mailbox.ready());
    QVERIFY(mailbox.canStartFrame());
    QCOMPARE(mailbox.acquire(), -1);
    uint32_t hold = 0;
    int handle = 0;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Nothing);
    QCOMPARE(made, 0);
}

// draw, publish, take, give back: the surface is free again and nothing was released on the way
void SurfaceMailboxTests::testOneFrameRound() {
    Mailbox mailbox;
    remake(mailbox);
    QVERIFY(mailbox.ready());
    QVERIFY(mailbox.canStartFrame());
    const int index = drawFrame(mailbox);
    QVERIFY(index >= 0);
    QVERIFY(mailbox.pictureWaiting());
    QVERIFY(!mailbox.canStartFrame());   // the last picture has not been taken: a panel nobody draws stops drawing

    uint32_t hold = 0;
    int handle = 0;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
    QVERIFY(hold != 0);
    QCOMPARE(handle, mailbox.drawing(index).handle());
    QVERIFY(!mailbox.pictureWaiting());
    QVERIFY(mailbox.canStartFrame());
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Nothing);   // the same picture is never handed out twice

    FakeSurface retired;
    QCOMPARE(mailbox.giveBack(hold, retired), GiveBack::Free);
    QVERIFY(!retired);
    QCOMPARE(released, 0);
    QCOMPARE(mailbox.handedOut(), (uint64_t)1);
    QCOMPARE(mailbox.givenBack(), (uint64_t)1);
}

// two pictures published and none taken: the 3D view gets the newer one, the older surface is free again
void SurfaceMailboxTests::testNewestPictureWins() {
    Mailbox mailbox;
    remake(mailbox);
    const int first = mailbox.acquire();
    mailbox.publish(first);
    const int second = mailbox.acquire();
    QVERIFY(second >= 0 && second != first);
    mailbox.publish(second);
    QCOMPARE(mailbox.replacedUnfetched(), (uint64_t)1);

    uint32_t hold = 0;
    int handle = 0;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
    QCOMPARE(handle, mailbox.drawing(second).handle());
    // two surfaces are free (the replaced one and the third), one is held
    const int a = mailbox.acquire();
    const int b = mailbox.acquire();
    QVERIFY(a >= 0 && b >= 0 && a != b);
    QCOMPARE(mailbox.acquire(), -1);
    QCOMPARE(released, 0);
}

// no second frame starts while one is still being drawn
void SurfaceMailboxTests::testOneFrameInFlight() {
    Mailbox mailbox;
    remake(mailbox);
    QVERIFY(mailbox.canStartFrame());
    mailbox.frameStarted();
    QVERIFY(!mailbox.canStartFrame());
    const int index = mailbox.acquire();
    mailbox.unused(index);               // the frame drew nothing
    QVERIFY(!mailbox.canStartFrame());   // still in flight until the panel's thread says it ended
    mailbox.frameEnded();
    QVERIFY(mailbox.canStartFrame());
    QVERIFY(!mailbox.pictureWaiting());
}

// the 3D view's thread never waits for the mailbox: a busy lock is skipped for this frame and counted, and the picture
// is there at the next try
void SurfaceMailboxTests::testBusyLockIsSkippedNotWaitedFor() {
    Mailbox mailbox;
    remake(mailbox);
    drawFrame(mailbox);
    uint32_t hold = 0;
    int handle = 0;
    TestMutex::busy = true;
    const int locksBefore = TestMutex::locks;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Busy);
    QCOMPARE(TestMutex::locks, locksBefore);   // a try, never a waiting lock
    QCOMPARE(hold, (uint32_t)0);
    QCOMPARE(mailbox.skippedBusy(), (uint64_t)1);
    QVERIFY(mailbox.pictureWaiting());
    TestMutex::busy = false;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
    QCOMPARE(mailbox.skippedBusy(), (uint64_t)1);
}

// a panel with no new picture costs the 3D view's thread one load: no lock, no try
void SurfaceMailboxTests::testNoPictureTakesNoLock() {
    Mailbox mailbox;
    remake(mailbox);
    const int locksBefore = TestMutex::locks;
    const int triesBefore = TestMutex::tries;
    uint32_t hold = 0;
    int handle = 0;
    for (int i = 0; i < 1000; ++i) {
        QCOMPARE(mailbox.tryTake(hold, handle), Take::Nothing);
    }
    QCOMPARE(TestMutex::locks, locksBefore);
    QCOMPARE(TestMutex::tries, triesBefore);
    // and the main thread's question takes none either
    for (int i = 0; i < 1000; ++i) {
        QVERIFY(mailbox.canStartFrame());
    }
    QCOMPARE(TestMutex::locks, locksBefore);
    QCOMPARE(TestMutex::tries, triesBefore);
}

// every picture handed out has a hold number of its own, never 0, also when the same surface is handed out again
void SurfaceMailboxTests::testFreshHoldForEachPicture() {
    Mailbox mailbox;
    remake(mailbox);
    std::set<uint32_t> holds;
    for (int i = 0; i < 50; ++i) {
        QVERIFY(drawFrame(mailbox) >= 0);
        uint32_t hold = 0;
        int handle = 0;
        QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
        QVERIFY(hold != 0);
        QVERIFY(holds.insert(hold).second);
        FakeSurface retired;
        QCOMPARE(mailbox.giveBack(hold, retired), GiveBack::Free);
    }
    QCOMPARE(made, 3);   // 50 pictures, three surfaces
}

// a hold given back a second time, late, names nothing: the surface, handed out again since, stays held
void SurfaceMailboxTests::testGiveBackTwice() {
    Mailbox mailbox;
    remake(mailbox);
    uint32_t firstHold = 0, hold = 0;
    int handle = 0;
    FakeSurface retired;
    drawFrame(mailbox);
    QCOMPARE(mailbox.tryTake(firstHold, handle), Take::Picture);
    QCOMPARE(mailbox.giveBack(firstHold, retired), GiveBack::Free);
    // all three surfaces are handed out again, so the first hold's surface is among them
    for (int i = 0; i < 3; ++i) {
        QVERIFY(drawFrame(mailbox) >= 0);
        QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
    }
    QCOMPARE(mailbox.acquire(), -1);
    QCOMPARE(mailbox.giveBack(firstHold, retired), GiveBack::Unknown);
    QCOMPARE(mailbox.acquire(), -1);   // nothing was freed by the late second give-back
    QCOMPARE(mailbox.giveBack(0, retired), GiveBack::Unknown);
    QCOMPARE(mailbox.giveBack(12345, retired), GiveBack::Unknown);
    QCOMPARE(mailbox.unknownGiveBacks(), (uint64_t)3);
    QVERIFY(!retired);
    QCOMPARE(released, 0);
}

// a size change with one picture still held and given back late: made == released, each once
void SurfaceMailboxTests::testSizeChangeWithOneHeld() {
    {
        Mailbox mailbox;
        remake(mailbox);
        drawFrame(mailbox);
        uint32_t oldHold = 0, newHold = 0;
        int oldHandle = 0, newHandle = 0;
        QCOMPARE(mailbox.tryTake(oldHold, oldHandle), Take::Picture);
        drawFrame(mailbox);   // a picture of the old size that nobody takes

        remake(mailbox);      // the size changes
        QCOMPARE(made, 6);
        QCOMPARE(released, 2);                 // the free one and the unfetched one; the held one is kept
        QVERIFY(alive.count(oldHandle) == 1);  // what the 3D view still reads is alive
        QVERIFY(!mailbox.pictureWaiting());    // the old size's unfetched picture is not shown

        drawFrame(mailbox);
        QCOMPARE(mailbox.tryTake(newHold, newHandle), Take::Picture);
        QVERIFY(newHandle != oldHandle);
        {
            FakeSurface retired;
            QCOMPARE(mailbox.giveBack(oldHold, retired), GiveBack::Retired);
            QCOMPARE(retired.handle(), oldHandle);
            QCOMPARE(released, 2);             // not released by the give-back itself
        }
        QCOMPARE(released, 3);                 // released where the caller let it go
        FakeSurface none;
        QCOMPARE(mailbox.giveBack(newHold, none), GiveBack::Free);
        QVERIFY(!none);
    }
    QCOMPARE(made, 6);
    QCOMPARE(released, 6);
    QVERIFY(alive.empty());
    QVERIFY(!releasedTwice);
}

// the give-back releases nothing itself, for a surface of the present size or of an older one
void SurfaceMailboxTests::testGiveBackReleasesNothing() {
    Mailbox mailbox;
    remake(mailbox);
    uint32_t holds[2] = { 0, 0 };
    int handle = 0;
    for (auto& hold : holds) {
        drawFrame(mailbox);
        QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
    }
    FakeSurface kept[2];
    QCOMPARE(mailbox.giveBack(holds[0], kept[0]), GiveBack::Free);
    QCOMPARE(released, 0);
    remake(mailbox);
    const int releasedByTheRemake = released;
    QCOMPARE(releasedByTheRemake, 2);
    QCOMPARE(mailbox.giveBack(holds[1], kept[1]), GiveBack::Retired);
    QCOMPARE(released, releasedByTheRemake);   // moved out to the caller, still alive
    QVERIFY((bool)kept[1]);
    QVERIFY(alive.count(kept[1].handle()) == 1);
}

// quit with one picture held: the panel closes, the held surface lives until it is given back, made == released
void SurfaceMailboxTests::testQuitWithOneHeld() {
    auto mailbox = std::make_shared<Mailbox>();
    remake(*mailbox);
    drawFrame(*mailbox);
    uint32_t hold = 0;
    int handle = 0;
    QCOMPARE(mailbox->tryTake(hold, handle), Take::Picture);
    {
        Three dropped;
        mailbox->close(dropped);
    }
    QVERIFY(mailbox->closed());
    QVERIFY(!mailbox->canStartFrame());
    QCOMPARE(released, 2);
    QVERIFY(alive.count(handle) == 1);
    {
        FakeSurface retired;
        QCOMPARE(mailbox->giveBack(hold, retired), GiveBack::Retired);
        QCOMPARE(retired.handle(), handle);
    }
    QCOMPARE(released, 3);
    // the last reference goes with nothing left inside: whoever drops it releases no surface
    const int before = released;
    mailbox.reset();
    QCOMPARE(released, before);
    QCOMPARE(made, 3);
    QVERIFY(alive.empty());
    QVERIFY(!releasedTwice);
}

// a hold that is never given back (the 3D view went first): the surface is released with the mailbox, once
void SurfaceMailboxTests::testNeverGivenBack() {
    {
        Mailbox mailbox;
        remake(mailbox);
        drawFrame(mailbox);
        uint32_t hold = 0;
        int handle = 0;
        QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
        remake(mailbox);
        Three dropped;
        mailbox.close(dropped);
    }
    QCOMPARE(made, 6);
    QCOMPARE(released, 6);
    QVERIFY(!releasedTwice);
}

// after the panel has closed the 3D view's take answers Nothing, whatever was waiting
void SurfaceMailboxTests::testTakeAfterCloseAnswersNothing() {
    Mailbox mailbox;
    remake(mailbox);
    drawFrame(mailbox);
    QVERIFY(mailbox.pictureWaiting());
    Three dropped;
    mailbox.close(dropped);
    uint32_t hold = 0;
    int handle = 0;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Nothing);
    QCOMPARE(hold, (uint32_t)0);
    QCOMPARE(mailbox.acquire(), -1);
    QVERIFY(!mailbox.canStartFrame());
    QCOMPARE(mailbox.handedOut(), (uint64_t)0);
}

// a closed panel takes no new surfaces in: they go straight back to the caller
void SurfaceMailboxTests::testRemakeAfterClose() {
    Mailbox mailbox;
    {
        Three dropped;
        mailbox.close(dropped);
    }
    remake(mailbox);
    QCOMPARE(made, 3);
    QCOMPARE(released, 3);
    QVERIFY(!mailbox.ready());
    QCOMPARE(mailbox.acquire(), -1);
}

// a give-back that finds the lock busy changes nothing and is counted; the caller keeps the hold and gives it back at
// its next frame: the same result as if it had not been busy, for a surface of the present size and of an older one
void SurfaceMailboxTests::testGiveBackBusyThenLate() {
    {
        Mailbox mailbox;
        remake(mailbox);
        uint32_t holds[2] = { 0, 0 };
        int handles[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i) {
            drawFrame(mailbox);
            QCOMPARE(mailbox.tryTake(holds[i], handles[i]), Take::Picture);
        }
        FakeSurface retired;
        TestMutex::busy = true;
        const int locksBefore = TestMutex::locks;
        QCOMPARE(mailbox.giveBack(holds[0], retired), GiveBack::Busy);
        QCOMPARE(mailbox.giveBack(holds[1], retired), GiveBack::Busy);
        QCOMPARE(TestMutex::locks, locksBefore);   // a try, never a waiting lock
        QCOMPARE(mailbox.giveBacksBusy(), (uint64_t)2);
        QCOMPARE(mailbox.givenBack(), (uint64_t)0);
        QVERIFY(!retired);
        TestMutex::busy = false;

        QCOMPARE(mailbox.acquire(), 2);   // both are still held: one surface is free, no more
        QCOMPARE(mailbox.acquire(), -1);
        mailbox.unused(2);

        QCOMPARE(mailbox.giveBack(holds[0], retired), GiveBack::Free);   // the next frame: present size
        remake(mailbox);                                                  // the size changes with the other still held
        QVERIFY(alive.count(handles[1]) == 1);
        TestMutex::busy = true;
        QCOMPARE(mailbox.giveBack(holds[1], retired), GiveBack::Busy);
        QVERIFY(alive.count(handles[1]) == 1);
        TestMutex::busy = false;
        QCOMPARE(mailbox.giveBack(holds[1], retired), GiveBack::Retired);   // the next frame: an older size
        QCOMPARE(retired.handle(), handles[1]);
        QCOMPARE(mailbox.givenBack(), (uint64_t)2);
        QCOMPARE(mailbox.giveBacksBusy(), (uint64_t)3);
    }
    QCOMPARE(made, 6);
    QCOMPARE(released, 6);
}

// the objects a caller passes to receive surfaces are empty on entry; a caller that breaks that rule has its own
// surface released after the lock is let go, never under it (cleanup() checks the tripwire)
void SurfaceMailboxTests::testReceiversNotEmpty() {
    Mailbox mailbox;
    remake(mailbox);
    drawFrame(mailbox);
    uint32_t hold = 0;
    int handle = 0;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Picture);
    {
        Three dropped = makeThree();          // not empty
        mailbox.remake(makeThree(), dropped); // the caller's three are released by the assignment, outside the lock
        QCOMPARE(released, 3);
        FakeSurface retired = FakeSurface::make();   // not empty
        const int own = retired.handle();
        QCOMPARE(mailbox.giveBack(hold, retired), GiveBack::Retired);
        QCOMPARE(retired.handle(), handle);
        QVERIFY(alive.count(own) == 0);
        Three atClose = makeThree();
        mailbox.close(atClose);
        Three atRetire = makeThree();
        mailbox.retireAll(atRetire);
    }
    QVERIFY(!releasedUnderLock);
    QCOMPARE(made, released);
}

// the 3D view holds MAX_HOLDS pictures at most, over every size the panel had; one given back, one more can be taken
void SurfaceMailboxTests::testHoldLimit() {
    Mailbox mailbox;
    uint32_t holds[Mailbox::MAX_HOLDS + 1] = {};
    int handle = 0;
    for (int i = 0; i < Mailbox::MAX_HOLDS; ++i) {
        remake(mailbox);   // a new size each time, so each hold is of an older size
        QVERIFY(drawFrame(mailbox) >= 0);
        QCOMPARE(mailbox.tryTake(holds[i], handle), Take::Picture);
    }
    remake(mailbox);
    QVERIFY(drawFrame(mailbox) >= 0);
    QCOMPARE(mailbox.refusedAtHoldLimit(), (uint64_t)0);
    QCOMPARE(mailbox.tryTake(holds[Mailbox::MAX_HOLDS], handle), Take::Nothing);
    QCOMPARE(mailbox.refusedAtHoldLimit(), (uint64_t)1);
    QVERIFY(mailbox.pictureWaiting());   // it waits; it is not lost
    FakeSurface retired;
    QCOMPARE(mailbox.giveBack(holds[0], retired), GiveBack::Retired);
    QCOMPARE(mailbox.tryTake(holds[Mailbox::MAX_HOLDS], handle), Take::Picture);
    for (int i = 1; i <= Mailbox::MAX_HOLDS; ++i) {
        FakeSurface each;
        QVERIFY(mailbox.giveBack(holds[i], each) != GiveBack::Unknown);
    }
    QCOMPARE(mailbox.handedOut(), mailbox.givenBack());
}

// a panel going back to the cache of spare panels: its unfetched picture is not handed to the next user
void SurfaceMailboxTests::testDropUnfetched() {
    Mailbox mailbox;
    remake(mailbox);
    drawFrame(mailbox);
    QVERIFY(mailbox.pictureWaiting());
    mailbox.dropUnfetched();
    QVERIFY(!mailbox.pictureWaiting());
    uint32_t hold = 0;
    int handle = 0;
    QCOMPARE(mailbox.tryTake(hold, handle), Take::Nothing);
    QVERIFY(mailbox.canStartFrame());
    int free = 0;
    while (mailbox.acquire() >= 0) {
        ++free;
    }
    QCOMPARE(free, 3);
    QCOMPARE(released, 0);
    mailbox.dropUnfetched();   // nothing waiting: nothing changes
}

// a zero size, or surfaces that could not be made: nothing is drawn; the next frame may start and make them
void SurfaceMailboxTests::testRetireAllStopsDrawing() {
    Mailbox mailbox;
    remake(mailbox);
    drawFrame(mailbox);
    {
        Three dropped;
        mailbox.retireAll(dropped);
    }
    QCOMPARE(released, 3);
    QVERIFY(!mailbox.ready());
    QVERIFY(!mailbox.pictureWaiting());
    QCOMPARE(mailbox.acquire(), -1);
    QVERIFY(mailbox.canStartFrame());
    remake(mailbox);
    QVERIFY(drawFrame(mailbox) >= 0);
}

// one remake per 100 ms at most; a clock that went back holds nothing up
void SurfaceMailboxTests::testRemakeFloor() {
    RemakeFloor floor;
    QVERIFY(floor.allows(0));   // the first remake is never held up
    QCOMPARE(floor.waitMs(0), (int64_t)0);
    floor.made(1000);
    QVERIFY(!floor.allows(1000));
    QVERIFY(!floor.allows(1099));
    QCOMPARE(floor.waitMs(1000), (int64_t)100);
    QCOMPARE(floor.waitMs(1099), (int64_t)1);
    QVERIFY(floor.allows(1100));
    QCOMPARE(floor.waitMs(1100), (int64_t)0);
    QVERIFY(floor.allows(999));
    QCOMPARE(floor.waitMs(999), (int64_t)0);
}

// a size changed every frame for 5 s at 144 a second: 10 remakes a second at most, and the last size is made
void SurfaceMailboxTests::testRemakeFloorEveryFrame() {
    RemakeFloor floor;
    int remakes = 0;
    int remakesInSecond[5] = {};
    int wanted = 0, madeAt = -1;
    for (int frame = 0; frame < 5 * 144; ++frame) {
        const int64_t nowMs = (int64_t)frame * 1000 / 144;
        wanted = frame;   // a new size every frame
        if (floor.allows(nowMs)) {
            floor.made(nowMs);
            madeAt = wanted;
            ++remakes;
            ++remakesInSecond[nowMs / 1000];
        }
    }
    for (int count : remakesInSecond) {
        QVERIFY2(count <= 10, qPrintable(QString::number(count)));
    }
    QVERIFY(remakes <= 50);
    QVERIFY(remakes >= 45);   // and it is not starved: the panel does follow its size
    // the size stops changing: the floor's wait is under 100 ms, then the last size is made
    const int64_t endMs = (int64_t)(5 * 144 - 1) * 1000 / 144;
    QVERIFY(floor.waitMs(endMs) < RemakeFloor::FLOOR_MS);
    QVERIFY(floor.allows(endMs + floor.waitMs(endMs)));
    QVERIFY(madeAt <= wanted);
}

// a size is tested before anything is made: no side of 0 or less, none over the cap or the device's own limit
void SurfaceMailboxTests::testSizeAllowed() {
    using hifi::qml::impl::MAX_PANEL_SURFACE_SIDE;
    QVERIFY(panelSurfaceSizeAllowed(1, 1, 16384));
    QVERIFY(panelSurfaceSizeAllowed(MAX_PANEL_SURFACE_SIDE, MAX_PANEL_SURFACE_SIDE, 16384));
    QVERIFY(!panelSurfaceSizeAllowed(MAX_PANEL_SURFACE_SIDE + 1, 100, 16384));
    QVERIFY(!panelSurfaceSizeAllowed(100, MAX_PANEL_SURFACE_SIDE + 1, 16384));
    QVERIFY(!panelSurfaceSizeAllowed(0, 100, 16384));
    QVERIFY(!panelSurfaceSizeAllowed(100, 0, 16384));
    QVERIFY(!panelSurfaceSizeAllowed(-1, 100, 16384));
    QVERIFY(!panelSurfaceSizeAllowed(100, INT_MIN, 16384));
    QVERIFY(!panelSurfaceSizeAllowed(INT_MAX, INT_MAX, 16384));
    // a device with a smaller limit than the cap
    QVERIFY(panelSurfaceSizeAllowed(4096, 4096, 4096));
    QVERIFY(!panelSurfaceSizeAllowed(4097, 100, 4096));
    QVERIFY(!panelSurfaceSizeAllowed(100, 100, 0));
}
