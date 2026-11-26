//
//  WebPanelFailedStart.h
//  libraries/entities-renderer/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_WebPanelFailedStart_h
#define hifi_WebPanelFailedStart_h

#include <algorithm>
#include <cstdint>

#include <QtCore/QString>

// What a Web entity's renderer remembers about a panel that could not start, and when it may try again. No surface, no
// GPU object and no timer in here: the caller passes the time in, so every rule can be tested alone
// (tests/web-panel-failed-start). Used by RenderableWebEntityItem.cpp, on the Mac with Qt 6 only.
//
// Nothing here locks. Every call that CHANGES anything is made on the main thread, from the Web entity renderer's own
// update, under that renderer's write lock. The const questions of FailedStart (failed, silences, showsCard) may be
// asked from another thread under the renderer's read lock: an entity's change can be reported from any thread. The
// back-off is touched on the main thread only.
namespace webpanel {

// One exponential back-off for the whole session, shared by every failed panel's retry builds (a retry build is a web
// view made on the main thread). After a retry build starts, the next one by ANY panel waits: 1 s, and after each
// retry that fails twice as long, up to 32 s. A retry that works puts the wait back to 1 s. The wait is counted from
// the build's start, and a first show that fails (not a retry) does not touch it. So failed panels can ask for about
// one build a second at most, however many there are and however fast their sizes change.
//
// ONE RETRY AT A TIME. The surface reports "failed" or its first picture some time after the build. Until then the
// retry is unresolved and no other retry build starts, whatever the wait says: else a late report would let the next
// panel build before the wait has doubled. A retry with no report UNRESOLVED_LIMIT_MS after its start is taken as
// failed (the wait doubles) and the next may start; its own report, if it still comes, doubles nothing again, and a
// late first picture still puts the wait back to 1 s. The limit is 10 s (performance's ruling, 11-24). THIS IS THE
// RULED FORM (performance, 11:09 11-24): a wait always counts from a build's START; at the 10 s mark the unreported
// retry is failed and the wait is doubled for the NEXT build. It replaces performance's earlier words "after the
// doubled wait from that moment". With every retry unreported, builds start at 0, 10, 20, 30, 40, 56 s. NOT MEASURED:
// how long an honest start can take on a slow machine; one cut short costs only a wait doubled early.
//
// nowMs is a steady clock's time (never the wall clock: a clock set back would hold every retry).
class RetryBackoff {
public:
    static constexpr uint64_t FIRST_WAIT_MS = 1000;
    static constexpr uint64_t LONGEST_WAIT_MS = 32000;
    static constexpr uint64_t UNRESOLVED_LIMIT_MS = 10000;
    static constexpr int64_t NOT_ARMED = -1;

    // An unresolved retry past its limit is taken as failed here. Called before allows() by whoever asks.
    void settle(uint64_t nowMs) {
        if (_unresolved != 0 && nowMs >= _lastStartMs + UNRESOLVED_LIMIT_MS) {
            _unresolved = 0;
            doubleTheWait();
        }
    }

    bool allows(uint64_t nowMs) const { return _unresolved == 0 && nowMs >= _nextAllowedMs; }

    // the wait the next retry build will be followed by
    uint64_t waitMs() const { return _waitMs; }
    bool unresolved() const { return _unresolved != 0; }
    // whether this ticket's retry is the one still without a report
    bool unresolvedIs(uint64_t ticket) const { return ticket != 0 && ticket == _unresolved; }

    // A retry build starts (allows() was true). The ticket names it in its report; never 0.
    uint64_t retryStarted(uint64_t nowMs) {
        _lastStartMs = nowMs;
        _nextAllowedMs = nowMs + _waitMs;
        _unresolved = ++_lastTicket;
        return _unresolved;
    }

    // the report of a retry that failed; one already taken as failed at its limit doubles nothing again
    void retryFailed(uint64_t ticket) {
        if (ticket != 0 && ticket == _unresolved) {
            _unresolved = 0;
            doubleTheWait();
        }
    }

    // The report of a retry that works, however late: the wait goes back to 1 s. If it is the unresolved one, the
    // wait running now goes back to 1 s too: the panels still waiting are not held for what is left of a long wait
    // earned by failures that are over.
    void retrySucceeded(uint64_t ticket) {
        _waitMs = FIRST_WAIT_MS;
        if (ticket != 0 && ticket == _unresolved) {
            _unresolved = 0;
            _nextAllowedMs = std::min(_nextAllowedMs, _lastStartMs + FIRST_WAIT_MS);
        }
    }

    // the retrying panel went away (its entity was deleted) before any report: the wait stands, nothing doubles
    void retryAbandoned(uint64_t ticket) {
        if (ticket != 0 && ticket == _unresolved) {
            _unresolved = 0;
        }
    }

    // How many panels wait for the clock with a retry wanted. The one single-shot timer is armed only while this is
    // not 0.
    int waiting() const { return _waiting; }
    void waitingChanged(bool nowWaiting) { _waiting += nowWaiting ? 1 : -1; }

    // NOT_ARMED when no panel waits; else how long the single-shot timer runs before it asks the waiting panels:
    // to the end of the wait, and with a retry unresolved to its limit if that is later. A report may end an
    // unresolved retry sooner, so the caller reads this again after every report and arms the timer anew.
    int64_t timerDelayMs(uint64_t nowMs) const {
        if (_waiting == 0) {
            return NOT_ARMED;
        }
        uint64_t at = _nextAllowedMs;
        if (_unresolved != 0) {
            at = std::max(at, _lastStartMs + UNRESOLVED_LIMIT_MS);
        }
        return nowMs >= at ? 0 : (int64_t)(at - nowMs);
    }

private:
    void doubleTheWait() { _waitMs = std::min(_waitMs * 2, LONGEST_WAIT_MS); }

    uint64_t _waitMs { FIRST_WAIT_MS };
    uint64_t _nextAllowedMs { 0 };
    uint64_t _lastStartMs { 0 };
    uint64_t _unresolved { 0 };    // the ticket of the one retry with no report yet, or 0
    uint64_t _lastTicket { 0 };
    int _waiting { 0 };
};

// One Web entity's panel. "Failed at size W x H, address A" stands from the surface's failed-start report until a
// retry's first picture arrives. While it stands the renderer shows the card, the panel has no surface, and a retry
// is built only for a size or an address other than the failed one, when the back-off allows.
class FailedStart {
public:
    enum class Ask {
        Today,      // nothing failed, or a retry is under way: the update runs today's lines
        Nothing,    // failed at this very size and address: no build
        Wait,       // a retry is wanted at the newest size; the back-off does not allow it yet
        Build       // build now, as at first show
    };

    explicit FailedStart(RetryBackoff& backoff) : _backoff(backoff) {}
    ~FailedStart() {
        setWaiting(false);
        if (_phase == Phase::Retrying) {
            _backoff.retryAbandoned(_ticket);
        }
    }
    FailedStart(const FailedStart&) = delete;
    FailedStart& operator=(const FailedStart&) = delete;

    bool failed() const { return _phase == Phase::Failed; }
    bool retrying() const { return _phase == Phase::Retrying; }
    bool waiting() const { return _waiting; }
    // the card stays up through every later try, until a try's first picture
    bool showsCard() const { return _phase != Phase::Started; }

    // The surface's report that it could not start at this size and address. After it the caller asks retryAsk() with
    // the entity's size and address as they are now, in the same update (they may have changed during the try).
    void startFailed(int width, int height, const QString& address) {
        if (_phase == Phase::Retrying) {
            _backoff.retryFailed(_ticket);
        }
        _phase = Phase::Failed;
        _width = width;
        _height = height;
        _address = address;
    }

    // a first picture has arrived
    void started() {
        if (_phase == Phase::Retrying) {
            _backoff.retrySucceeded(_ticket);
        }
        _phase = Phase::Started;
        setWaiting(false);
    }

    // Build was answered but no surface was made (Web entities are switched off, or the limit of web views is
    // reached): failed as before, at the size and address it failed at. Nothing doubles; the wait that began with the
    // ask stands, so a refused build is asked for at most once a wait.
    void buildNotStarted() {
        if (_phase == Phase::Retrying) {
            _backoff.retryAbandoned(_ticket);
            _phase = Phase::Failed;
        }
    }

    // A retry that has had no report by the back-off's limit (asked while retrying, after settle has run for nowMs):
    // the back-off has taken it as failed, and so does the panel, at the size and address the retry was built for.
    // True ONCE; the caller then lets the retry's surface go. Without this the panel would stay "retrying" for
    // ever: card up, never tried again.
    bool retryOverdue(uint64_t nowMs) {
        if (_phase != Phase::Retrying) {
            return false;
        }
        _backoff.settle(nowMs);
        if (_backoff.unresolvedIs(_ticket)) {
            return false;
        }
        _phase = Phase::Failed;
        _width = _retryWidth;
        _height = _retryHeight;
        _address = _retryAddress;
        return true;
    }

    // The entity no longer shows a web page (its address was emptied or refused, or it shows the app's own QML now):
    // nothing is failed any more, no card, no retry. A retry under way is abandoned.
    void forget() {
        if (_phase == Phase::Retrying) {
            _backoff.retryAbandoned(_ticket);
        }
        _phase = Phase::Started;
        setWaiting(false);
    }

    // True while failed at exactly this size and address: the two Web-specific update askers answer "no". The base
    // entity check is never asked through here, so a failed panel carried on a vehicle is still refreshed and its card
    // rides with it.
    bool silences(int width, int height, const QString& address) const {
        return _phase == Phase::Failed && width == _width && height == _height && address == _address;
    }

    // Asked in the renderer's update, after the plain property copy. Build is answered once: the back-off's wait
    // starts with it and the retry is unresolved until this panel's report (startFailed or started), so of many
    // panels asking at one moment one builds and the others wait.
    Ask retryAsk(int width, int height, const QString& address, uint64_t nowMs) {
        if (_phase != Phase::Failed) {
            return Ask::Today;
        }
        if (silences(width, height, address)) {
            setWaiting(false);
            return Ask::Nothing;
        }
        _backoff.settle(nowMs);
        if (!_backoff.allows(nowMs)) {
            setWaiting(true);
            return Ask::Wait;
        }
        setWaiting(false);
        _ticket = _backoff.retryStarted(nowMs);
        _phase = Phase::Retrying;
        // what the retry is built for: where it has failed, if it never reports (retryOverdue)
        _retryWidth = width;
        _retryHeight = height;
        _retryAddress = address;
        return Ask::Build;
    }

private:
    enum class Phase { Started, Failed, Retrying };

    void setWaiting(bool waiting) {
        if (_waiting != waiting) {
            _waiting = waiting;
            _backoff.waitingChanged(waiting);
        }
    }

    RetryBackoff& _backoff;
    Phase _phase { Phase::Started };
    int _width { 0 };
    int _height { 0 };
    QString _address;
    int _retryWidth { 0 };         // what the retry under way was built for
    int _retryHeight { 0 };
    QString _retryAddress;
    uint64_t _ticket { 0 };        // the back-off's name for this panel's retry under way
    bool _waiting { false };
};

// The Web entity renderer's two own update askers (no surface yet; the surface's size or the page's sound position
// differs), with the failed state's test in front of them. Without a state (nullptr) the answer is today's.
inline bool webSpecificUpdateAsked(const FailedStart* state, int width, int height, const QString& address,
                                   bool hasSurface, bool surfaceSizeDiffers, bool contextPositionDiffers) {
    if (state && state->silences(width, height, address)) {
        return false;
    }
    return !hasSurface || surfaceSizeDiffers || contextPositionDiffers;
}

// How the card is drawn on a failed panel of width x height pixels (the panel's own page size). One quad, no shader
// of its own. The two pictures are both 2:1 with the card's fill out to every edge, sampled with a clamp, so texture
// coordinates outside 0..1 give the fill (mary's rules, 11:15 11-24):
// - a page with its own background: the quad covers the panel; the picture is fitted inside it, centred, never
//   stretched, and the rest is fill. 320 x 150 or more: title and line. Under that, and 160 x 80 or more: the title
//   alone. Under that: fill only (every coordinate at the picture's first texel).
// - a see-through page: only the fitted picture is drawn, centred and at most 512 x 256 of the panel's pixels, the
//   rest stays see-through; under 160 x 80 nothing is drawn.
// The quad's corners are in the panel's own unit square (-0.5 .. 0.5 both ways).
struct CardFit {
    enum class Picture { None, Fill, Title, Full };
    Picture picture { Picture::None };
    float quadHalfWidth { 0.5f };
    float quadHalfHeight { 0.5f };
    float texMinU { 0.0f }, texMinV { 0.0f }, texMaxU { 1.0f }, texMaxV { 1.0f };
};

inline CardFit fitCard(int width, int height, bool seeThrough) {
    static constexpr float PICTURE_ASPECT = 2.0f;
    static constexpr float SEE_THROUGH_MAX_WIDTH = 512.0f;
    CardFit fit;
    if (width <= 0 || height <= 0) {
        return fit;
    }
    const bool full = width >= 320 && height >= 150;
    const bool title = width >= 160 && height >= 80;
    if (!full && !title) {
        if (!seeThrough) {
            fit.picture = CardFit::Picture::Fill;
            fit.texMaxU = 0.0f;
            fit.texMaxV = 0.0f;
        }
        return fit;
    }
    fit.picture = full ? CardFit::Picture::Full : CardFit::Picture::Title;
    // the picture's size on the panel, in the panel's pixels
    float fittedWidth = std::min((float)width, (float)height * PICTURE_ASPECT);
    if (seeThrough) {
        fittedWidth = std::min(fittedWidth, SEE_THROUGH_MAX_WIDTH);
    }
    const float fittedHeight = fittedWidth / PICTURE_ASPECT;
    if (seeThrough) {
        fit.quadHalfWidth = 0.5f * fittedWidth / (float)width;
        fit.quadHalfHeight = 0.5f * fittedHeight / (float)height;
    } else {
        const float overU = 0.5f * (float)width / fittedWidth;
        const float overV = 0.5f * (float)height / fittedHeight;
        fit.texMinU = 0.5f - overU;
        fit.texMaxU = 0.5f + overU;
        fit.texMinV = 0.5f - overV;
        fit.texMaxV = 0.5f + overV;
    }
    return fit;
}

}  // namespace webpanel

#endif // hifi_WebPanelFailedStart_h
