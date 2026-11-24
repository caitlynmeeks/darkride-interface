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
// retry that fails twice as long, up to 32 s. A retry that works puts the wait back to 1 s. So failed panels can ask
// for about one build a second at most, however many there are and however fast their sizes change.
class RetryBackoff {
public:
    static constexpr uint64_t FIRST_WAIT_MS = 1000;
    static constexpr uint64_t LONGEST_WAIT_MS = 32000;
    static constexpr int64_t NOT_ARMED = -1;

    bool allows(uint64_t nowMs) const { return nowMs >= _nextAllowedMs; }

    // the wait the next retry build will be followed by
    uint64_t waitMs() const { return _waitMs; }

    void retryStarted(uint64_t nowMs) {
        _lastStartMs = nowMs;
        _nextAllowedMs = nowMs + _waitMs;
    }

    void retryFailed() { _waitMs = std::min(_waitMs * 2, LONGEST_WAIT_MS); }

    // the wait goes back to 1 s, and so does the wait running now: the panels still waiting are not held for what is
    // left of a long wait earned by failures that are over
    void retrySucceeded() {
        _waitMs = FIRST_WAIT_MS;
        _nextAllowedMs = std::min(_nextAllowedMs, _lastStartMs + FIRST_WAIT_MS);
    }

    // How many panels wait for the clock with a retry wanted. The one single-shot timer is armed only while this is
    // not 0.
    int waiting() const { return _waiting; }
    void waitingChanged(bool nowWaiting) { _waiting += nowWaiting ? 1 : -1; }

    // NOT_ARMED when no panel waits; else how long the single-shot timer runs before it asks the waiting panels
    int64_t timerDelayMs(uint64_t nowMs) const {
        if (_waiting == 0) {
            return NOT_ARMED;
        }
        return allows(nowMs) ? 0 : (int64_t)(_nextAllowedMs - nowMs);
    }

private:
    uint64_t _waitMs { FIRST_WAIT_MS };
    uint64_t _nextAllowedMs { 0 };
    uint64_t _lastStartMs { 0 };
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
    ~FailedStart() { setWaiting(false); }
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
            _backoff.retryFailed();
        }
        _phase = Phase::Failed;
        _width = width;
        _height = height;
        _address = address;
    }

    // a first picture has arrived
    void started() {
        if (_phase == Phase::Retrying) {
            _backoff.retrySucceeded();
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
    // starts with it, so of many panels asking at one moment one builds and the others wait.
    Ask retryAsk(int width, int height, const QString& address, uint64_t nowMs) {
        if (_phase != Phase::Failed) {
            return Ask::Today;
        }
        if (silences(width, height, address)) {
            setWaiting(false);
            return Ask::Nothing;
        }
        if (!_backoff.allows(nowMs)) {
            setWaiting(true);
            return Ask::Wait;
        }
        setWaiting(false);
        _backoff.retryStarted(nowMs);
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
