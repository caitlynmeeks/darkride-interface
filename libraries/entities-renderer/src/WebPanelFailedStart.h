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
// (tests/web-panel-failed-start). Nothing uses these types yet.
//
// Every call is made on the main thread, from the Web entity renderer's own update. Nothing here locks.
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
// late first picture still puts the wait back to 1 s. The limit is 10 s (performance's ruling, 11-24). NOT MEASURED:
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

}  // namespace webpanel

#endif // hifi_WebPanelFailedStart_h
