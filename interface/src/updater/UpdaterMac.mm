//
//  UpdaterMac.mm
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The Mac's Updater (1.1.5.3): Sparkle 2.10.1 behind a custom user driver, so Sparkle never shows a window, a web view
// or a prompt of its own; Settings shows everything through the Updater's state. Built only when CMake sets
// DARKRIDE_UPDATER_SPARKLE (PRODUCTION Mac builds that embed Sparkle.framework); every other build uses UpdaterNone.cpp.
//
// Terms this file keeps (team/release/AUTO-UPDATE-1153-PLAN.md):
//  security (a) the feed address comes only from feedURLStringForUpdater:, from the constants below; no SUFeedURL;
//    (b) SUPublicEDKey, SUVerifyUpdateBeforeExtraction and SURequireSignedFeed are Info.plist keys set by packaging;
//    (c) no system profile; (d) no Sparkle UI, informational updates ignored; (e) notes link filtered here;
//    (f) the test feed only from a private/ key read once at start.
//  performance R1 a download starts only after the gate has been open 60 s unbroken; R2 once started it isn't cancelled
//    for a ride or a load; R4 the bytes callback only adds to a number; R5 a log line with a time for each step; P2/P6
//    Sparkle's own scheduled and launch checks off, one daily check from here at the next gate-open.

#include "Updater.h"
#include "UpdaterCommon.h"

#ifdef DARKRIDE_UPDATER_SPARKLE

#import <Foundation/Foundation.h>
#include <Block.h>
#include <algorithm>
#include <limits>
#import <Sparkle/Sparkle.h>

#include <QtCore/QElapsedTimer>
#include <QtCore/QLoggingCategory>
#include <QtCore/QTimeZone>
#include <QtCore/QTimer>

#include <BuildInfo.h>
#include <SettingHandle.h>

Q_LOGGING_CATEGORY(updaterLog, "darkride.updater")

namespace {
// security (a): compiled in, never read from user defaults. metaverse's layout (team/metaverse/UPDATES-FEED-STEPS.md).
NSString* const FEED_STABLE = @"https://updates.darkride.ai/mac/stable/appcast.xml";
NSString* const FEED_TEST = @"https://updates.darkride.ai/test/mac/stable/appcast.xml";

const int SETTLE_MS = 60 * 1000;               // R1: the gate open this long, unbroken, before a download starts
const qint64 DAY_MS = 24LL * 60 * 60 * 1000;   // P6: one check a day
const qint64 PROGRESS_EVERY_MS = 1000;         // P5: progress at most once a second

// The Updater's own state, under private/ (world scripts can't write it; SettingsScriptingInterface.cpp).
Setting::Handle<bool> testChannelSetting(UpdaterCommon::TEST_CHANNEL_KEY, false);
Setting::Handle<qint64> lastCheckedSetting(UpdaterCommon::LAST_CHECKED_KEY, 0);
Setting::Handle<QString> pendingInstallSetting(UpdaterCommon::PENDING_INSTALL_KEY, QString());

// security (e) and n1: the shared filter (UpdaterCommon.cpp, unit-tested in tests/updater-common), from Sparkle's NSURL.
QUrl filteredNotesUrl(NSURL* url) {
    return url ? UpdaterCommon::filteredNotesUrl(QUrl::fromNSURL(url)) : QUrl();
}
} // namespace

@class DarkrideUpdaterDriver;

// The Mac updater's state; Updater::Private is this (a plain struct, so the Objective-C driver can reach it).
struct MacUpdaterState {
    using State = Updater::State;
    using FailureKind = Updater::FailureKind;

    Updater* q { nullptr };
    DarkrideUpdaterDriver* driver { nil };
    SPUUpdater* sparkle { nil };
    bool started { false };

    State state { State::NotChecked };
    FailureKind failure { FailureKind::None };
    int progress { 0 };
    bool testChannel { false };
    bool cannotWriteHere { false };   // #514: CannotUpdateHere because this account can't write the app's folder
    QString updateVersion;
    QUrl notesUrl;
    QDateTime lastChecked;
    qint64 lastAttemptMs { 0 };   // when the last check began, answered or not: the next automatic one waits a day

    // the gate (P1): two edges from Application, and the ride fact read only at the moments below
    bool worldShown { false };
    bool loading { false };
    std::function<bool()> rideInView;
    QTimer dailyTimer;    // single shot, armed for the next due check; idle otherwise
    QTimer settleTimer;   // single shot, 60 s, armed only while an automatic step waits for the gate to settle: the daily
                          // check (performance's S1) or a found update's download start (R1)

    bool checkRunning { false };
    bool byHand { false };
    void (^foundReply)(SPUUserUpdateChoice) { nil };   // held until the download may start (R1)
    void (^readyReply)(SPUUserUpdateChoice) { nil };   // held until restartToUpdate(); else Sparkle installs at quit
    void (^retryQuit)(void) { nil };                    // Sparkle's 'ask the app to quit again', after a cancelled quit
    bool restarting { false };                          // restartToUpdate() asked; the quit hasn't happened yet

    // R4: the bytes callback only adds here; progress is made from it at most once a second
    uint64_t expectedBytes { 0 };
    uint64_t receivedBytes { 0 };
    QElapsedTimer sinceProgress;

    bool gateOpen(bool forByHand) const {
        if (loading || (!forByHand && !worldShown)) {
            return false;
        }
        return !(rideInView && rideInView());   // read once, at this moment (performance's (a))
    }
    void setState(State s, FailureKind f = FailureKind::None) {
        const bool wasReady = state == State::Ready;
        state = s;
        failure = f;
        if (s != State::Downloading) {
            progress = 0;
        }
        emit q->stateChanged();
        if (wasReady != (s == State::Ready)) {
            emit q->readyChanged(s == State::Ready);
        }
    }
    void markChecked() {
        lastChecked = QDateTime::currentDateTimeUtc();
        lastCheckedSetting.set(lastChecked.toMSecsSinceEpoch());
        armDailyTimer();
    }
    qint64 lastTryMs() const { return qMax(lastAttemptMs, lastChecked.isValid() ? lastChecked.toMSecsSinceEpoch() : 0); }
    void armDailyTimer() {
        const qint64 due = lastTryMs() > 0 ? lastTryMs() + DAY_MS : 0;
        const qint64 wait = due - QDateTime::currentMSecsSinceEpoch();
        dailyTimer.start(int(std::clamp<qint64>(wait, 0, std::numeric_limits<int>::max())));
    }
    void runCheck(bool hand) {
        if (!started || checkRunning || state == State::Unavailable || state == State::CannotUpdateHere ||
            state == State::Available || state == State::Downloading || state == State::Ready) {
            return;
        }
        checkRunning = true;
        byHand = hand;
        lastAttemptMs = QDateTime::currentMSecsSinceEpoch();
        qCInfo(updaterLog) << "check" << (hand ? "(by hand)" : "(daily)") << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        setState(State::Checking);
        if (hand) {
            [sparkle checkForUpdates];
        } else {
            [sparkle checkForUpdatesInBackground];
        }
    }
    // A day after the last try, answered or failed (docs' Q4: no retry loop while offline), with nothing else under way.
    bool dailyCheckDue() const {
        if (dailyTimer.isActive() || checkRunning ||
            !(state == State::NotChecked || state == State::UpToDate || state == State::Failed)) {
            return false;
        }
        return lastTryMs() == 0 || QDateTime::currentMSecsSinceEpoch() - lastTryMs() >= DAY_MS;
    }
    // Called on every gate edge and when the daily timer fires: starts what is due, and nothing else. An automatic step
    // (the daily check, a found update's download) waits for the gate to be open 60 s unbroken (R1; performance's S1:
    // never in an arrival's busiest second): a load or a gone world stops the 60 s and the next edge starts it again;
    // the ride fact is read when the settle timer fires (no edge when a ride ends), and a ride in view arms it once
    // more. By hand: a found update downloads at once when nothing loads and no ride is in view. No shorter timer.
    void gateChanged() {
        if (foundReply) {
            if (loading || (!byHand && !worldShown)) {
                settleTimer.stop();   // the 60 s must be unbroken (R1)
            } else if (byHand && gateOpen(true)) {
                startDownload();      // by hand: no 60 s, only no load and no ride
            } else if (!settleTimer.isActive()) {
                settleTimer.start(SETTLE_MS);   // the ride fact is read when it fires
            }
            return;
        }
        if (loading || !worldShown) {
            settleTimer.stop();       // the daily check's 60 s must be unbroken too
        } else if (dailyCheckDue() && !settleTimer.isActive()) {
            settleTimer.start(SETTLE_MS);
        }
    }
    void startDownload() {
        if (!foundReply) {
            return;
        }
        auto reply = foundReply;
        foundReply = nil;
        settleTimer.stop();
        qCInfo(updaterLog) << "download start" << updateVersion << (byHand ? "(by hand)" : "(gate open 60 s)")
                           << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        setState(State::Downloading);   // before the reply: an error Sparkle sends from it is a download failure
        reply(SPUUserUpdateChoiceInstall);
        Block_release(reply);
    }
};

struct Updater::Private : MacUpdaterState {};

@interface DarkrideUpdaterDriver : NSObject <SPUUserDriver, SPUUpdaterDelegate>
@end

@implementation DarkrideUpdaterDriver {
@public
    MacUpdaterState* _d;
}

// SPUUpdaterDelegate

- (nullable NSString*)feedURLStringForUpdater:(SPUUpdater*)updater {
    return _d->testChannel ? FEED_TEST : FEED_STABLE;
}

// SPUUserDriver

- (void)showUpdatePermissionRequest:(SPUUpdatePermissionRequest*)request reply:(void (^)(SUUpdatePermissionResponse*))reply {
    // never asked: the app decides when to check (P2/P6) and sends no system profile (c)
    reply([[[SUUpdatePermissionResponse alloc] initWithAutomaticUpdateChecks:NO sendSystemProfile:NO] autorelease]);
}

- (void)showUserInitiatedUpdateCheckWithCancellation:(void (^)(void))cancellation {
}

- (void)showUpdateFoundWithAppcastItem:(SUAppcastItem*)item state:(SPUUserUpdateState*)state reply:(void (^)(SPUUserUpdateChoice))reply {
    MacUpdaterState* d = _d;
    d->checkRunning = false;
    d->markChecked();
    if (item.informationOnlyUpdate) {   // (d): never followed
        qCInfo(updaterLog) << "found an information-only entry: ignored";
        reply(SPUUserUpdateChoiceDismiss);
        d->setState(Updater::State::UpToDate);
        return;
    }
    d->updateVersion = QString::fromNSString(item.displayVersionString);
    d->notesUrl = filteredNotesUrl(item.fullReleaseNotesURL ?: item.releaseNotesURL);
    qCInfo(updaterLog) << "found" << d->updateVersion << "stage" << int(state.stage)
                       << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    if (state.stage == SPUUserUpdateStageInstalling) {
        // already downloaded and handed to the installer in an earlier run: Install here would quit and relaunch at
        // once, so hold the reply as the ready one; quitting installs it anyway
        d->readyReply = Block_copy(reply);
        pendingInstallSetting.set(d->updateVersion);
        d->setState(Updater::State::Ready);
        return;
    }
    d->foundReply = Block_copy(reply);
    d->setState(Updater::State::Available);   // waits for the gate; startDownload() makes it Downloading
    d->gateChanged();
}

- (void)showUpdateReleaseNotesWithDownloadData:(SPUDownloadData*)downloadData {
}

- (void)showUpdateReleaseNotesFailedToDownloadWithError:(NSError*)error {
}

- (void)showUpdateNotFoundWithError:(NSError*)error acknowledgement:(void (^)(void))acknowledgement {
    _d->checkRunning = false;
    _d->markChecked();
    _d->updateVersion.clear();
    _d->notesUrl.clear();
    qCInfo(updaterLog) << "up to date" << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    _d->setState(Updater::State::UpToDate);
    acknowledgement();
}

- (void)showUpdaterError:(NSError*)error acknowledgement:(void (^)(void))acknowledgement {
    MacUpdaterState* d = _d;
    // about the found version (keep updateVersion, say "Couldn't download Darkride <v>"), not a failed check
    const bool downloading = d->state == Updater::State::Downloading || d->state == Updater::State::Available;
    d->checkRunning = false;
    NSError* under = error.userInfo[NSUnderlyingErrorKey];
    const bool offline = [under.domain isEqualToString:NSURLErrorDomain] &&
        (under.code == NSURLErrorNotConnectedToInternet || under.code == NSURLErrorNetworkConnectionLost ||
         under.code == NSURLErrorDataNotAllowed || under.code == NSURLErrorInternationalRoamingOff);
    Updater::FailureKind kind;
    if ([error.domain isEqualToString:SUSparkleErrorDomain] &&
        (error.code == SUSignatureError || error.code == SUValidationError || error.code == SUDowngradeError ||
         error.code == SUNotValidUpdateError || error.code == SUInsecureFeedURLError)) {
        kind = Updater::FailureKind::Refused;
    } else if ([error.domain isEqualToString:SUSparkleErrorDomain] && error.code >= SUFileCopyFailure && error.code < SUIncorrectAPIUsageError) {
        kind = Updater::FailureKind::InstallFailed;
    } else if (downloading) {
        kind = offline ? Updater::FailureKind::DownloadOffline : Updater::FailureKind::DownloadServer;
    } else {
        kind = offline ? Updater::FailureKind::CheckOffline : Updater::FailureKind::CheckServer;
    }
    // the detail goes to the log, never to the status line
    qCWarning(updaterLog) << "failed" << int(kind) << QString::fromNSString(error.domain) << error.code
                          << QString::fromNSString(under.domain ?: @"") << under.code
                          << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    if (d->state == Updater::State::CannotUpdateHere) {
        acknowledgement();
        return;
    }
    if (!downloading) {
        d->updateVersion.clear();
        d->notesUrl.clear();
    }
    d->setState(Updater::State::Failed, kind);
    d->armDailyTimer();
    acknowledgement();
}

- (void)showDownloadInitiatedWithCancellation:(void (^)(void))cancellation {
    // R2: never cancelled for a ride or a load; only a quit ends it
    _d->expectedBytes = 0;
    _d->receivedBytes = 0;
    _d->sinceProgress.start();
}

- (void)showDownloadDidReceiveExpectedContentLength:(uint64_t)expectedContentLength {
    _d->expectedBytes = expectedContentLength;
}

- (void)showDownloadDidReceiveDataOfLength:(uint64_t)length {
    // R4: main thread, once per chunk: add, and make the progress signal only when a second has passed
    MacUpdaterState* d = _d;
    d->receivedBytes += length;
    if (d->expectedBytes > 0 && d->sinceProgress.elapsed() >= PROGRESS_EVERY_MS) {
        d->sinceProgress.restart();
        const int p = int(qMin<uint64_t>(100, d->receivedBytes * 100 / d->expectedBytes));
        if (p != d->progress) {
            d->progress = p;
            emit d->q->progressChanged();
        }
    }
}

- (void)showDownloadDidStartExtractingUpdate {
    qCInfo(updaterLog) << "download ended, unpack begun" << _d->updateVersion << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

- (void)showExtractionReceivedProgress:(double)progress {
}

- (void)showReadyToInstallAndRelaunch:(void (^)(SPUUserUpdateChoice))reply {
    MacUpdaterState* d = _d;
    qCInfo(updaterLog) << "ready" << d->updateVersion << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    if (d->readyReply) {
        Block_release(d->readyReply);
    }
    d->readyReply = Block_copy(reply);
    pendingInstallSetting.set(d->updateVersion);
    // may land during a ride (R2: the download ran through it): one stateChanged + one readyChanged, a small redraw of
    // the line and the dot; nothing else hangs on it (no notes fetch, no window, no sound; performance 01:5x)
    d->setState(Updater::State::Ready);
}

- (void)showInstallingUpdateWithApplicationTerminated:(BOOL)applicationTerminated retryTerminatingApplication:(void (^)(void))retryTerminatingApplication {
    qCInfo(updaterLog) << "installing" << (applicationTerminated ? "(app gone)" : "(asking the app to quit)");
    if (!applicationTerminated) {
        // kept in case the person cancels the quit at the unsaved-work question: the next Restart to Update asks again
        if (_d->retryQuit) {
            Block_release(_d->retryQuit);
        }
        _d->retryQuit = Block_copy(retryTerminatingApplication);
    }
}

- (void)showUpdateInstalledAndRelaunched:(BOOL)relaunched acknowledgement:(void (^)(void))acknowledgement {
    acknowledgement();
}

- (void)dismissUpdateInstallation {
    // Sparkle's end of every cycle: drop a held found-reply if any; the shown state stays as it is
    _d->checkRunning = false;
    if (_d->foundReply) {
        Block_release(_d->foundReply);
        _d->foundReply = nil;
        _d->settleTimer.stop();
        if (_d->state == Updater::State::Available) {   // a held reply = the download never started
            _d->setState(Updater::State::UpToDate);
        }
    }
}

@end

Updater::Updater() : _d(new Private) {
    _d->q = this;
    _d->testChannel = testChannelSetting.get();
    // a stored time later than now (a clock set back, or an edited setting) would hold the daily check until then: read
    // as never checked (security's code read 1 of the Windows updater, item 3: the same here)
    const qint64 last = lastCheckedSetting.get();
    if (last > 0 && last <= QDateTime::currentMSecsSinceEpoch()) {
        _d->lastChecked = QDateTime::fromMSecsSinceEpoch(last, QTimeZone::UTC);
    } else if (last > 0) {
        qCInfo(updaterLog) << "a stored last check later than now was ignored";
    }
    _d->dailyTimer.setSingleShot(true);
    _d->settleTimer.setSingleShot(true);
    QObject::connect(&_d->dailyTimer, &QTimer::timeout, this, [this] { _d->gateChanged(); });
    QObject::connect(&_d->settleTimer, &QTimer::timeout, this, [this] {
        if (!_d->foundReply) {
            // the daily check, once the gate has been open 60 s unbroken (S1); a ride in view: look again in 60 s
            if (_d->worldShown && !_d->loading && _d->dailyCheckDue()) {
                if (!(_d->rideInView && _d->rideInView())) {   // the ride fact, read once at this moment
                    _d->runCheck(false);
                } else {
                    _d->settleTimer.start(SETTLE_MS);
                }
            }
            return;
        }
        if (_d->gateOpen(_d->byHand)) {
            _d->startDownload();
        } else if (_d->foundReply && !_d->loading && (_d->byHand || _d->worldShown)) {
            _d->settleTimer.start(SETTLE_MS);   // a ride is in view: look again in 60 s, while the update waits
        }
    });

    // can't update from here: the disk image, a translocated copy, or a folder we can't write (Sparkle would refuse)
    NSString* bundlePath = [[NSBundle mainBundle] bundlePath];
    NSString* parent = [bundlePath stringByDeletingLastPathComponent];
    // the log says which KIND only, never the path: a folder under the home folder names the person's account, and
    // logs get shared (security's n1, 02:13 12-06)
    const UpdaterCommon::MacPlace place = UpdaterCommon::macPlace(QString::fromNSString(bundlePath),
                                                                  [[NSFileManager defaultManager] isWritableFileAtPath:parent]);
    if (place != UpdaterCommon::MacPlace::CanUpdate) {
        _d->state = State::CannotUpdateHere;
        // #514: Settings tells the can't-write kind apart (dragging into Applications doesn't help there)
        _d->cannotWriteHere = (place == UpdaterCommon::MacPlace::NoWriteAccess);
        qCInfo(updaterLog) << "can't update from here:"
                           << ([bundlePath hasPrefix:@"/Volumes/"] ? "a disk image or another volume"
                               : place == UpdaterCommon::MacPlace::NotInApplications ? "translocated (still where it was downloaded)"
                               : "a folder this account can't write");
        return;
    }
    // the last run quit with an update ready: did it install?
    const QString pending = pendingInstallSetting.get();
    if (!pending.isEmpty()) {
        pendingInstallSetting.remove();
        if (UpdaterCommon::versionLess(BuildInfo::VERSION, pending)) {
            _d->updateVersion = pending;
            _d->state = State::Failed;
            _d->failure = FailureKind::InstallFailed;
            qCWarning(updaterLog) << "the update to" << pending << "didn't install; still" << BuildInfo::VERSION;
        }
    }
}

Updater::~Updater() {
    if (_d->foundReply) {
        Block_release(_d->foundReply);
    }
    if (_d->readyReply) {
        Block_release(_d->readyReply);   // not answered: Sparkle installs after the app has quit
    }
    if (_d->retryQuit) {
        Block_release(_d->retryQuit);
    }
    [_d->sparkle release];
    [_d->driver release];
    delete _d;
}

void Updater::start() {
    if (_d->started || _d->state == State::CannotUpdateHere) {
        return;
    }
    _d->driver = [[DarkrideUpdaterDriver alloc] init];
    _d->driver->_d = _d;
    NSBundle* bundle = [NSBundle mainBundle];
    _d->sparkle = [[SPUUpdater alloc] initWithHostBundle:bundle applicationBundle:bundle userDriver:_d->driver delegate:_d->driver];
    _d->sparkle.automaticallyChecksForUpdates = NO;    // P2/P6: the gate decides
    _d->sparkle.automaticallyDownloadsUpdates = NO;
    _d->sparkle.sendsSystemProfile = NO;               // (c)
    _d->sparkle.userAgentString = [NSString stringWithFormat:@"Darkride/%@", BuildInfo::VERSION.toNSString()];
    NSError* error = nil;
    if (![_d->sparkle startUpdater:&error]) {
        // domain and code only: Sparkle's own words can hold a path (security's n1)
        qCWarning(updaterLog) << "Sparkle didn't start:" << QString::fromNSString(error.domain) << error.code;
        _d->setState(State::Unavailable);
        return;
    }
    _d->started = true;
    qCInfo(updaterLog) << "started" << BuildInfo::VERSION << (_d->testChannel ? "(test feed)" : "");
    _d->armDailyTimer();
}

void Updater::check(bool byHand) {
    _d->runCheck(byHand);
}

void Updater::restartToUpdate() {
    if (_d->state != State::Ready || _d->restarting) {
        return;
    }
    qCInfo(updaterLog) << "restart to update" << _d->updateVersion << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    if (_d->readyReply) {
        auto reply = _d->readyReply;
        _d->readyReply = nil;
        _d->restarting = true;
        reply(SPUUserUpdateChoiceInstall);   // Sparkle sends the app a quit event: the normal quit (P9), then the install
        Block_release(reply);
    } else if (_d->retryQuit) {
        _d->restarting = true;
        _d->retryQuit();                     // after a cancelled quit: Sparkle asks the app to quit again
    }
}

bool Updater::quitsByItself() const {
    return true;   // Sparkle's quit event (restartToUpdate's reply), which QuitCheck sees as an outside request
}

void Updater::quitWasCancelled() {
    if (!_d->restarting) {
        return;
    }
    _d->restarting = false;
    qCInfo(updaterLog) << "restart cancelled at the quit check" << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    emit restartCancelled();
}

Updater::State Updater::state() const { return _d->state; }
Updater::FailureKind Updater::failureKind() const { return _d->failure; }
int Updater::progress() const { return _d->progress; }
QString Updater::currentVersion() const { return BuildInfo::VERSION; }
bool Updater::testChannel() const { return _d->testChannel; }
bool Updater::cannotWriteHere() const { return _d->cannotWriteHere; }
QString Updater::updateVersion() const { return _d->updateVersion; }
QUrl Updater::notesUrl() const { return _d->notesUrl; }
QDateTime Updater::lastChecked() const { return _d->lastChecked; }

void Updater::setWorldShown(bool shown) {
    if (_d->worldShown != shown) {
        _d->worldShown = shown;
        _d->gateChanged();
    }
}

void Updater::setLoading(bool loading) {
    if (_d->loading != loading) {
        _d->loading = loading;
        _d->gateChanged();
    }
}

void Updater::setRidingSource(std::function<bool()> rideInView) {
    _d->rideInView = std::move(rideInView);
}

#endif // DARKRIDE_UPDATER_SPARKLE
