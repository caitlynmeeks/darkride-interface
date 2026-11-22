//
//  BuildAhead.h
//  libraries/gpu/src/gpu
//
//  Created by rendering (Darkride) on 2026-11-22.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
//  The list of drawing pipelines to build ahead of their first draw (entry 57; pipeline precompilation), its budget,
//  and the "ride in view" and "world presented" flags its drain reads. Plain values and gpu shared pointers only:
//  no backend type, no render type. It lives here because every side already links this library: the askers
//  (content, when it is made), the drain (a render job that turns waiting pairs into Batch::buildPipelineAhead
//  commands) and the backend that builds (and answers each command by its ticket).
//
//  The list exists only in a process whose backend builds ahead (BackendChoice::buildsPipelinesAhead; OpenGL does
//  not): gpu::buildahead::list() answers null otherwise, and then there is no drain job, no timer and no ask.
//
//  WHO CALLS WHAT
//    ask()               any thread (content being made). hasRoom() is read FIRST, before the lock, on every path.
//    take()              the render thread (the main view's drain job, once a frame at most: the ONE job whose
//                        identity the application gave to setDrainOwner()).
//    answer()            the backend's handler of the command, on the thread that executes frames. Nobody else.
//    refuse()            the drain job, on the render thread, for a handed pair it cannot turn into a command (a
//                        shape key its plumber does not know). Nobody else. It cannot mark a pair built or found.
//    frameBegan(), mayBuild(), built()    the backend, on that same thread (the budget).
//    setRideInView()     the main thread's timer only. setPresented(): the main thread, at the arrival gate.
//    newVisit(), close() the main thread.
//    noteSeen()          any thread (content being made). seen(): the drain job.
//
//  THE LOCK is one mutex, held for a few compares and moves. It is never held while a pipeline is built or while a
//  batch is recorded, and nothing is freed under it or by an answer: a pair that is done keeps its objects until
//  newVisit() or close(), which swap the tables out under the lock and let go of them outside it.
//
//  WHAT THE LIST HOLDS, AND FOR HOW LONG. A pair holds its Pipeline object (and through it the program) and its
//  vertex format by shared pointer, never by a raw pointer. "An equal pair" is decided by the identity of those
//  objects plus the plain values, which is sound only because the list holds them: an address cannot be given to a
//  new object while the list still holds the old one. So a pair asked in a visit keeps its objects until the next
//  newVisit(): AT MOST MAX_PAIRS_A_VISIT (256) PIPELINES AND FORMATS OUTLIVE THEIR CONTENT UNTIL THEN.
//
//  THE ONE THING THAT OUTLIVES A VISIT ON PURPOSE (entry 57's late pairs, case 1): a pair its asker marked
//  `keptOverVisits` that is still waiting or handed, NOT built, at newVisit() goes into the new visit's waiting
//  table instead of being let go. Why: its asker lives on over the world change (the client's own content) and
//  asks only when its key changes, so nothing would ask the pair again and it would be built at its first draw.
//  Its bounds: at most MAX_KEPT_OVER_A_VISIT (48) pairs a world change, the first asked first, the rest let go as
//  any pair (one log line for that world change); and a pair is carried over ONE world change at most: one that is
//  still not done at the next newVisit() is let go (one log line for that world change, with the count), unless an
//  equal marked ask came in between. A done pair is never carried (its pipeline is kept by the backend with its
//  program). So at most 48 more pipelines and formats outlive their content, for one visit more.
//  A WORLD CHANGE WITH NO DRAIN FRAME SINCE THE LAST ONE SPENDS NO CARRY (entry 57 commit 11): if take() was not
//  called between two newVisit() calls, no pair had a chance to be built in that visit, so a marked pair that is
//  not done goes over the second change as it came, carried before or not; the cap still holds. Why: the
//  application's start-up is two world changes before the first world, a refused move is two in a row, and the
//  own avatar asks before either. After any visit in which a drain frame ran, the rule above is unchanged.
//
//  THE END. close() is called by a named line of the application's shutdown, before the backend and its device go,
//  and wherever the start-up record is emptied. It lets go of every held object and refuses every later ask. The
//  List object itself is never deleted (a thread may be inside ask() or hasRoom()): nothing is left for static
//  destruction but plain values.
//
#ifndef hifi_gpu_BuildAhead_h
#define hifi_gpu_BuildAhead_h

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "Forward.h"
#include "Pipeline.h"
#include "Stream.h"

namespace gpu { namespace buildahead {

static const uint32_t CHANNELS = 16;              // = Batch::BUILD_AHEAD_CHANNELS (a static_assert in the .cpp)
static const uint32_t MAX_PAIRS_A_VISIT = 256;    // pairs added in one world visit; past it asks are refused
// Marked pairs carried into the next visit at one world change (see the top, "the one thing that outlives a
// visit"). Sized to the client's own content, the only content that may set the mark. MEASURED 11-22 (one Mac
// start of 016f853e64 on the stock avatar): 26 marked pairs stood unbuilt at the start-up's first world change
// (the own avatar's and the plain model's fixed trio), two more than the 24 this was first set to. 48 leaves the
// stock avatar most of its size again to spare; an avatar with many more kinds of material reaches it, and the
// cap's log line says so. They count in the new visit's "added", so they are inside its 256, never beside them.
static const uint32_t MAX_KEPT_OVER_A_VISIT = 48;
static const size_t TAKE_WHILE_LOADING = 16;      // pairs the drain hands in a frame behind the loading screen
static const size_t TAKE_WHEN_PRESENTED = 1;      // and in a frame of a presented world (only with a token)

// which framebuffer's formats the pipeline is for: the drain sets that framebuffer before the command
enum class Target : uint8_t { Forward = 0, Shadow = 1 };

// what the backend did with one command
enum class Result : uint8_t {
    Built = 0,           // the pipeline was made now
    Found,               // it was kept already
    Refused,             // nothing can be built for it (no program, a key not known, a failed make): never asked again
    HeldForBudget,       // not built: the budget of this frame or the bucket was spent; the pair waits again
    HeldNoFrame,         // not built: the backend was recording no frame when the command ran; the pair waits again
};

// One combination a draw will need a pipeline for. Either `pipeline` is set, or `byShapeKey` is true and
// `shapeKeyBits` holds a shape key's bits, which the drain turns into a Pipeline through its own plumber on the
// render thread, as a draw does (the drain then puts that Pipeline into the pair it hands on).
struct Pair {
    PipelinePointer pipeline;
    Stream::FormatPointer format;
    uint32_t shapeKeyBits { 0 };
    uint16_t strides[CHANNELS] {};
    Primitive primitive { TRIANGLES };
    Target target { Target::Forward };
    bool byShapeKey { false };
    // Set by the asker, for the client's own content only (content whose asker lives on over a world change):
    // the list carries the pair, if still not built, over ONE world change (List::newVisit). Not part of sameAs():
    // an equal ask that carries the mark marks the pair the list already holds (waiting or handed).
    bool keptOverVisits { false };
    // The list's own word, never the asker's (ask() clears it): this pair was carried over a world change already.
    bool carried { false };

    // pointers by identity and plain values only: no lookup, no object is read (the two marks above are left out)
    bool sameAs(const Pair& other) const;
};

// Kinds of content whose pairs are the same for every object of the kind AND whose pipelines only the render
// thread may look up, so the object cannot ask where it is made: making one only notes its kind (List::noteSeen),
// and the drain job, on the render thread, asks the kind's fixed pairs once a world visit. A FIXED set named here
// by the engine, one bit each in one word: never an index, a count or a name from a world.
// A kind seen once STAYS seen until close(): a new visit does not clear it. Why: objects that outlive a world
// change (the interface's own local Shapes, an avatar's) are not made again, so their note would be lost and
// their kind never asked in the new world (physics, 11-22). The price: a kind seen in an earlier world is asked
// once in every later visit, two lookups and two asks, whether or not the new world has one.
enum class Seen : uint32_t {
    SimpleShapes = 1u << 0,   // a Shape entity (the simple pipeline's instanced solid draw)
};

struct Handed {
    uint64_t ticket { 0 };   // never 0, never given twice in a process
    Pair pair;
};

// The budget: how many pipelines the backend may build ahead, counted where one is built. Behind the loading screen:
// LOADING_MS_A_FRAME of builds in one backend frame, the spend looked at before each build (so one build may run
// past it, and then no more start in that frame). In a presented world: at most one a frame, from a bucket of
// BUCKET tokens that gets one back every REFILL_NS. Used on the backend's frame thread only, except tokens().
class Budget {
public:
    static constexpr uint32_t BUCKET = 8;
    static constexpr int64_t REFILL_NS = 2000000000LL;
    static constexpr double LOADING_MS_A_FRAME = 4.0;

    void frameBegan(bool presented, int64_t nowNs);
    bool mayBuild() const;
    void built(double ms);
    // for the drain (any thread): the bucket as the last frameBegan() or built() left it
    uint32_t tokens() const { return _tokensShown.load(std::memory_order_relaxed); }

private:
    bool _presented { false };
    bool _started { false };
    int64_t _lastRefillNs { 0 };
    uint32_t _tokens { BUCKET };
    uint32_t _builtThisFrame { 0 };
    double _spentMsThisFrame { 0.0 };
    std::atomic<uint32_t> _tokensShown { BUCKET };
};

struct Counts {
    // this visit
    uint32_t added { 0 };             // pairs taken into the list (at most MAX_PAIRS_A_VISIT)
    uint32_t waiting { 0 }, handed { 0 }, done { 0 };
    // since the start
    uint64_t asks { 0 };              // asks that reached the lock
    uint64_t equal { 0 };             // of those: an equal pair was there already (not added)
    uint64_t noRoom { 0 };            // asks refused before the lock (the ceiling, or closed)
    uint64_t built { 0 }, found { 0 }, refused { 0 };
    uint64_t refusedByTheDrain { 0 }; // pairs the drain could not turn into a command (List::refuse)
    uint64_t heldForBudget { 0 };     // answers that sent a pair back to wait: the budget was spent
    uint64_t heldNoFrame { 0 };       // and: the backend was recording no frame
    uint64_t handedAgain { 0 };       // pairs sent back to wait for want of an answer (a frame never executed)
    uint64_t unknownTickets { 0 };    // answers for a ticket the list does not hold (a late one): nothing changed
    uint64_t heldForARide { 0 };      // drain frames that took nothing because a ride was in view
    uint64_t visits { 0 };
    uint32_t carriedOver { 0 };       // marked pairs carried into THIS visit, not built, from the visit before
    uint64_t carriedOverEver { 0 };   // and since the start
    uint64_t pastTheKeptCap { 0 };    // marked pairs let go at a world change: MAX_KEPT_OVER_A_VISIT were carried already
    uint64_t letGoAfterACarry { 0 };  // marked pairs let go at a world change: carried once already, still not done
    uint64_t twinsAsked { 0 };        // translucent twins of own content's opaque pairs that were added (since the start)
    uint32_t tokens { 0 };
    bool rideInView { true };
    bool presented { false };
    bool drainSeen { false };         // the main view's drain job ran at least once (false = nothing ever drains)
    bool drainOwner { false };        // the application named the one job that drains
    bool stopped { false };           // stopHanding() was called (the device was lost)
};

// the counts in words, for the display's end line, its diagnostics line and the line at an arrival
std::string text(const Counts& counts);

class List {
public:
    enum class Asked : uint8_t { Added = 0, Equal, NoRoom };
    // room the tables are given at once, so that an answer (on the thread that executes frames) never grows one
    // under the lock: every pair of a visit can be done; more than HANDED_ROOM handed at once is not expected
    // (the drain hands 16 a frame at most) and only take(), on the render thread, would grow that table
    static constexpr size_t DONE_ROOM = MAX_PAIRS_A_VISIT;
    static constexpr size_t HANDED_ROOM = 32;

    List();

    // ---- the askers (any thread) ----
    // One atomic read. False once MAX_PAIRS_A_VISIT pairs were added in this visit, and after close().
    bool hasRoom() const { return _room.load(std::memory_order_relaxed); }
    // The number of this world visit: 1 at the start, one more at every newVisit(). One atomic read. For an asker
    // whose pairs are the same for every object of its kind (a card, a terrain, a track): it keeps the visit it
    // last asked in and asks only when this differs, so a world of thousands of them takes the lock once a visit,
    // not once an object. Read it BEFORE the asks and store it after they returned: a visit that changes in
    // between then asks again.
    uint64_t visit() const { return _visit.load(std::memory_order_relaxed); }
    // Reads hasRoom() first and returns NoRoom without the lock when it is false (the first such ask of a visit
    // writes one line, with the pair's shader file names only). Otherwise: the lock, a compare against the pairs of
    // this visit, an append. It takes no number from any object (the backend does that on its own thread).
    // An equal pair that waits or is handed takes the ask's keptOverVisits mark, and counts as asked again (it
    // may be carried over the next world change even if it was carried over the last one).
    Asked ask(const Pair& pair);
    // Content of this kind was made in this visit (see Seen). READ BEFORE WRITE: one relaxed read, and a store
    // (fetch_or) only while the bit is not set yet, so thousands of objects made in a frame write the word once
    // and after that only read it. No lock. Cleared only by close(): see Seen.
    void noteSeen(Seen kind) {
        const uint32_t bit = (uint32_t)kind;
        if ((_seen.load(std::memory_order_relaxed) & bit) == 0) {
            _seen.fetch_or(bit, std::memory_order_relaxed);
        }
    }

    // An own-content part's translucent twin was ADDED by its ask (the asker says so; a count only, no lock).
    void noteTwinAsked() { _twinsAsked.fetch_add(1, std::memory_order_relaxed); }

    // ---- the drain (the render thread) ----
    // Anything waiting or handed? One atomic read: a frame with nothing takes no lock.
    bool anythingOpen() const { return _open.load(std::memory_order_relaxed) != 0; }
    // Was content of this kind made in this process (see Seen)? One atomic read.
    bool seen(Seen kind) const { return (_seen.load(std::memory_order_relaxed) & (uint32_t)kind) != 0; }
    // Up to `max` waiting pairs become handed, each with a new ticket, and are appended to `out` (0 = only the
    // look below). First, handed pairs that got no answer go back to the FRONT of the waiting ones (counted
    // "handed again"): those of a drain frame earlier than the last one the backend is known to have run, and
    // those older than the backstop, NO_ANSWER_NS. Why: the present thread executes only the newest queued frame,
    // so a recorded command may never run. The backstop is the same behind the loading screen and after it, and
    // far longer than a frame: a frame that builds a first-ever pipeline takes hundreds of ms (577 ms on the Mac,
    // 137 ms on a laptop's integrated card), and a pair sent back while its frame was still running was handed
    // twice, its first answer then finding no ticket (the cold start of 11-22; the backstop was 250 ms there).
    // `drainFrame` must rise with every call that hands anything. Returns how many were handed.
    static constexpr int64_t NO_ANSWER_NS = 2000000000LL;
    size_t take(size_t max, uint64_t drainFrame, int64_t nowNs, std::vector<Handed>& out);
    void noteHeldForARide();
    // THE ONE DRAIN. Who may call take() is decided by an identity (an opaque address: the main view's drain job's
    // config object), given ONCE by the application on the main thread. Every view's task carries a drain job;
    // each asks isDrainOwner() with its own identity first and only the owner goes on. It is not a property of
    // anything a script can reach, and it cannot be changed: a second, different owner is refused.
    // setDrainOwner: true when `owner` (not null) is the owner after the call.
    bool setDrainOwner(const void* owner);
    bool isDrainOwner(const void* who) const { return who && _drainOwner.load(std::memory_order_relaxed) == who; }
    bool hasDrainOwner() const { return _drainOwner.load(std::memory_order_relaxed) != nullptr; }
    // the owner says once that it runs (one atomic read a frame after that)
    bool drainSeen() const { return _drainSeen.load(std::memory_order_relaxed); }
    void noteDrainSeen() { if (!_drainSeen.load(std::memory_order_relaxed)) { _drainSeen.store(true, std::memory_order_relaxed); } }
    // For a handed pair the drain cannot turn into a command: the pair is DONE as refused. It keeps its objects and
    // stays known, so an equal pair asked later in this visit is not added and it is never handed again: ONLY
    // newVisit() or close() end the refusal. A ticket the list does not hold (0, answered or refused already, or
    // handed again since): counted, and NOTHING changes, as with answer(). It says nothing about which drain
    // frame the backend ran (the no-answer rule of take() reads only the backend's answers).
    void refuse(uint64_t ticket);

    // ---- the backend (its frame thread) ----
    // The one answer to a command. Built / Found / Refused: the pair is done (and keeps its objects, see above).
    // HeldForBudget / HeldNoFrame: back to the front of the waiting ones. A ticket the list does not hold (0, answered already,
    // or handed again since): counted, and NOTHING changes; a pair that is done is never moved by any answer.
    void answer(uint64_t ticket, Result result);
    // the budget, read with the list's own "presented"
    void frameBegan(int64_t nowNs) { _budget.frameBegan(presented(), nowNs); }
    bool mayBuild() const { return _budget.mayBuild(); }
    void built(double ms) { _budget.built(ms); }
    uint32_t tokens() const { return _budget.tokens(); }

    // ---- the flags ----
    // "A ride is in view": starts TRUE. Written only by the main thread's timer; newVisit() does not touch it.
    void setRideInView(bool inView) { _rideInView.store(inView, std::memory_order_relaxed); }
    bool rideInView() const { return _rideInView.load(std::memory_order_relaxed); }
    // "The world is presented" (the loading screen has gone): the ONE source for the drain's take size, the
    // budget's rule and the ride rule. Written on the main thread where the arrival gate changes.
    void setPresented(bool presented) { _presented.store(presented, std::memory_order_relaxed); }
    bool presented() const { return _presented.load(std::memory_order_relaxed); }

    // ---- the main thread ----
    // A new world visit: every pair is let go (waiting, handed and done) and the visit's count starts again,
    // EXCEPT up to MAX_KEPT_OVER_A_VISIT marked pairs that were not done and not carried before (or carried
    // before, if no drain frame ran since the last world change: the header's top): they wait in the
    // new visit, the handed ones first (they were asked first), counted in its "added" and so in an arrival
    // hold's target. A handed one's ticket dies with the old visit: a late answer for it changes nothing. A
    // stopped list carries nothing. A few moves under the lock, once a world change; nothing a frame.
    void newVisit();
    // The end (see the header's top): as newVisit(), and no ask is taken ever again.
    void close();
    // ---- any thread ----
    // The backend can build nothing more in this run (its device was lost): from here on the drain takes nothing
    // and every ask is refused. Atomics only: no lock is taken and NOTHING is let go here (the caller may be deep
    // in the display's own locks); what the list holds goes at close(), as always. Never undone.
    void stopHanding();
    bool stopped() const { return _stopped.load(std::memory_order_relaxed); }

    Counts counts() const;

private:
    struct HandedEntry {
        uint64_t ticket { 0 };
        uint64_t drainFrame { 0 };
        int64_t handedNs { 0 };
        Pair pair;
    };
    // the equal pair the list holds, or null; `open` = it waits or is handed (not done)
    Pair* knownLocked(const Pair& pair, bool& open);
    std::vector<HandedEntry>::iterator handedLocked(uint64_t ticket);
    void letGo(bool closing);

    mutable std::mutex _mutex;
    std::deque<Pair> _waiting;
    std::vector<HandedEntry> _handed;
    std::vector<Pair> _done;
    uint64_t _nextTicket { 1 };
    uint64_t _lastDrainFrameRan { 0 };   // the newest drain frame an answer came for
    bool _tookThisVisit { false };       // take() was called since the last newVisit() (under the lock, both)
    uint32_t _added { 0 };
    Counts _counts;
    std::atomic<bool> _room { true };
    std::atomic<uint64_t> _visit { 1 };
    std::atomic<uint32_t> _seen { 0 };          // Seen bits, kept until close()
    std::atomic<bool> _closed { false };
    std::atomic<bool> _saidNoRoom { false };
    std::atomic<uint32_t> _open { 0 };          // waiting + handed
    std::atomic<uint64_t> _noRoom { 0 };
    std::atomic<uint64_t> _heldForARide { 0 };
    std::atomic<uint64_t> _twinsAsked { 0 };
    std::atomic<bool> _rideInView { true };
    std::atomic<bool> _presented { false };
    std::atomic<bool> _drainSeen { false };
    std::atomic<const void*> _drainOwner { nullptr };
    std::atomic<bool> _stopped { false };
    Budget _budget;
};

// What the drain job does in one frame, decided from atomic reads only (no lock, no clock):
//   Nothing        the list was stopped (a lost device); nothing waits or is handed; or a presented world has a
//                  ride in view and nothing waits either
//   HeldForARide   a presented world has a ride in view and something waits: nothing is taken (the job counts it)
//   Take           call take(max, ...): max is TAKE_WHILE_LOADING behind the loading screen (whatever the ride flag
//                  says: nobody rides there, and things move in an arrival's view); in a presented world
//                  TAKE_WHEN_PRESENTED with a token in the bucket, else 0 (take() then only looks for pairs that
//                  got no answer)
enum class Drain : uint8_t { Nothing = 0, HeldForARide, Take };
Drain drainStep(const List& list, size_t& max);

// THE HOLD (entry 57 commit 6): whether an arrival, whose loading screen could otherwise go now, waits for
// pipelines still being built ahead. Plain values; one object, used on the main thread only, by the arrival gate.
//   ready() is asked each time the arrival's other conditions are met. It answers true (do not wait) at once when:
//   nothing waits or is handed (one atomic read, no lock); the list was stopped; no drain job has ever run (the
//   main view does not draw forward: nothing would ever build them); or the gate's own ceiling has passed.
//   Otherwise THE HOLD BEGINS at that call: the pairs added in this visit up to that moment are its target, and it
//   answers false until that many pairs of the visit are done, or the gate's ceiling passes, or OWN_CEILING_NS
//   have gone by since it began, or the list is stopped. Pairs asked after it began are counted, never waited for
//   (the list hands in the order asked, pairs sent back go to the front, so the earlier ones are done first).
//   While it holds it takes the list's lock once a call (the loading screen is up). Once it has ended it answers
//   true without reading anything, until reset() (a new arrival).
class ArrivalHold {
public:
    static constexpr int64_t OWN_CEILING_NS = 5000000000LL;
    struct Summary {
        bool held { false };          // a hold began in this arrival
        bool atCeiling { false };     // it ended by a ceiling or a stop, not because its pairs were done
        double ms { 0.0 };            // from its beginning to its end
        uint64_t built { 0 };         // pipelines built while it held
        uint32_t left { 0 };          // of its target, not done when it ended
        uint32_t askedAfter { 0 };    // pairs added to the list after it began
    };
    bool ready(const List& list, bool gateCeilingPassed, int64_t nowNs);
    void reset() { *this = ArrivalHold(); }
    bool began() const { return _began; }
    bool ended() const { return _ended; }
    const Summary& summary() const { return _summary; }

private:
    bool _began { false };
    bool _ended { false };
    int64_t _beganNs { 0 };
    uint32_t _target { 0 };
    uint32_t _addedAtBegin { 0 };
    uint64_t _builtAtBegin { 0 };
    Summary _summary;
};

// The process's one list: null until start() (called once, on the main thread, after the backend that builds
// ahead has started), the same object from then on. end() closes it (List::close) and is safe to call with no
// list; list() keeps answering the closed object, which refuses every ask.
List* list();
List* start();
void end();

} }   // namespace gpu::buildahead

#endif // hifi_gpu_BuildAhead_h
