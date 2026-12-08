//
//  UpdaterWin.cpp
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The Windows updater (1.1.5.3): the state machine of UpdaterMac.mm (the same states, failure kinds and gate; the 60 s
// settle before automatic work; one check a day, no retry loop while offline), with our own network and checks
// (UpdaterFetch, UpdaterFeed) and Velopack only applying a local folder of verified files (UpdaterWinPlace). Design:
// team/release/drafts/updater/WINDOWS-UPDATER-DESIGN-2.md (042bc126, read FINE by physics, performance and security).
//
// The main thread changes states, reads the three gate facts (the ride fact only at the moments below, never per
// frame) and writes the settings. Everything that touches the network or a file runs on a low-priority thread of its
// own: UpdaterFetch's jobs, and offMain() for the install place, the private folder, the package checks and the
// hand-over's checks; each result comes back queued. Update.exe itself is started at the very end of the quit
// (ApplicationShutdown.cpp calls UpdaterWinPlace::startPreparedHandOver), after the Updater is gone.

#include "Updater.h"

#ifdef DARKRIDE_UPDATER_VELOPACK

#include <algorithm>
#include <limits>
#include <vector>

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QLoggingCategory>
#include <QtCore/QPointer>
#include <QtCore/QRegularExpression>
#include <QtCore/QThread>
#include <QtCore/QTimeZone>
#include <QtCore/QTimer>

#include <BuildInfo.h>
#include <SettingHandle.h>

#include "UpdaterCommon.h"
#include "UpdaterFeed.h"
#include "UpdaterFetch.h"
#include "UpdaterWinPlace.h"

#ifndef DARKRIDE_WIN_PUBLIC_ED_KEY
#error "DARKRIDE_UPDATER_VELOPACK needs DARKRIDE_WIN_PUBLIC_ED_KEY, the Windows feed's Ed25519 public key (CMake)"
#endif
#ifndef DARKRIDE_WIN_PACK_ID
#error "DARKRIDE_UPDATER_VELOPACK needs DARKRIDE_WIN_PACK_ID, the install's Velopack package id (CMake)"
#endif

Q_LOGGING_CATEGORY(updaterLog, "darkride.updater")

namespace {
const int SETTLE_MS = 60 * 1000;               // R1, S1: the gate open this long, unbroken, before automatic work
const qint64 DAY_MS = 24LL * 60 * 60 * 1000;   // P6: one check a day
const int GATE_LOOK_MS = 1000;                 // physics' T2 and N-a: the coarse look while a download runs, never faster

// The Updater's own state, under private/ (world scripts can't write private/: SettingsScriptingInterface.cpp; they can
// read it, so nothing secret is kept here: a known limit security named).
Setting::Handle<bool> testChannelSetting(UpdaterCommon::TEST_CHANNEL_KEY, false);
Setting::Handle<qint64> lastCheckedSetting(UpdaterCommon::LAST_CHECKED_KEY, 0);
Setting::Handle<QString> pendingInstallSetting(UpdaterCommon::PENDING_INSTALL_KEY, QString());
Setting::Handle<QString> notInstalledSetting(UpdaterCommon::NOT_INSTALLED_KEY, QString());   // security's read 2, Q2

QString newestSeenKey(const QString& channel) {
    return QStringLiteral("private/updater/newestSeen/") + channel;
}

// The Windows feed's key, compiled in (CMake refuses an all-zero key and the compile tests' stand-in).
QByteArray windowsKey() {
    return QByteArray::fromBase64(QByteArrayLiteral(DARKRIDE_WIN_PUBLIC_ED_KEY));
}

// The install's package id, compiled in: DarkrideApp, or DarkrideLab in a lab build (CMake pairs it with the key, so
// a lab build never takes a real package or touches a real install's updates folder).
QString packId() {
    return QStringLiteral(DARKRIDE_WIN_PACK_ID);
}

QString now() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}
} // namespace

struct Updater::Private {
    Updater* q { nullptr };
    bool started { false };   // start() ran
    bool ready { false };     // the install place is known and right: checks may run

    State state { State::NotChecked };
    FailureKind failure { FailureKind::None };
    int progress { 0 };
    bool testChannel { false };
    bool cannotWriteHere { false };
    QString updateVersion;
    QUrl notesUrl;
    QDateTime lastChecked;
    qint64 lastAttemptMs { 0 };   // when the last check began, answered or not: the next automatic one waits a day

    // the gate (P1): two edges from Application, and the ride fact read only at the moments below
    bool worldShown { false };
    bool loading { false };
    std::function<bool()> rideInView;
    QTimer dailyTimer;    // single shot, armed for the next due check; idle otherwise
    QTimer settleTimer;   // single shot, 60 s, only while automatic work waits for the gate to settle
    QTimer gateLook;      // 1 s, only while a download or its staging waits or runs (T2)

    bool checkRunning { false };
    bool rechecking { false };   // the running check began in Ready: the state stays Ready while it runs (code read 1, item 1)
    bool byHand { false };
    UpdaterFetch::Job* job { nullptr };   // the check or the file being fetched
    UpdaterFeed::Result found;            // the update, from Available to Ready
    QString root;                         // the install folder (findInstallPlace)
    QString folder;                       // the private folder, once made
    bool downloading { false };           // from the download's start to Ready or a failure
    int fileIndex { 0 };
    qint64 doneBytes { 0 };
    qint64 totalBytes { 0 };
    bool stageWaiting { false };          // both files in; the staging waits for the gate

    // security's S4: the newest published time is held here from the moment checks 1-3 pass; the settings get it at
    // the next gate-open moment (max of this and the stored one), or at the quit
    QDateTime newestSeen;
    bool newestSeenDirty { false };
    bool lastCheckedDirty { false };
    bool restarting { false };            // restartToUpdate() asked; the quit hasn't happened yet
    bool prechecking { false };           // restartToUpdate()'s check of the staged update is running (security's Q2)
    bool quitStarted { false };           // atQuit() has run: restartApproved() is never sent after it (editor-ui's read)

    std::vector<QPointer<QThread>> helpers;

    QString channel() const { return testChannel ? QStringLiteral("test") : QStringLiteral("stable"); }

    // read on the main thread only, at the moments the comments name (physics' T1)
    bool rideNow() const { return rideInView && rideInView(); }
    bool gateOpen(bool forByHand) const {
        if (loading || (!forByHand && !worldShown)) {
            return false;
        }
        return !rideNow();
    }

    // Work that blocks on files, on a low-priority thread made for it; done() runs on the main thread. The Updater's
    // destructor waits for any still running, so a result never reaches a gone Updater.
    template <typename Result>
    void offMain(std::function<Result()> work, std::function<void(const Result&)> done) {
        Updater* context = q;
        QThread* thread = QThread::create([context, work, done] {
            const Result result = work();
            QMetaObject::invokeMethod(context, [done, result] { done(result); }, Qt::QueuedConnection);
        });
        thread->setObjectName(QStringLiteral("Updater files"));
        QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        helpers.erase(std::remove_if(helpers.begin(), helpers.end(), [](const QPointer<QThread>& t) { return !t; }),
                      helpers.end());
        helpers.emplace_back(thread);
        thread->start(QThread::LowPriority);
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

    // ---- settings: one value per finished check, written only while nothing loads and no ride is in view ----

    void markChecked() {
        lastChecked = QDateTime::currentDateTimeUtc();
        lastCheckedDirty = true;
        armDailyTimer();
    }
    void writeIfGateOpen() {
        if ((lastCheckedDirty || newestSeenDirty) && !loading && !rideNow()) {
            writeNow();
        }
    }
    void writeNow() {
        if (lastCheckedDirty) {
            lastCheckedSetting.set(lastChecked.toMSecsSinceEpoch());
            lastCheckedDirty = false;
        }
        writeNewestSeen();
    }
    void writeNewestSeen() {
        if (newestSeenDirty) {   // only when a newer feed was published: rare
            Setting::Handle<qint64> stored(newestSeenKey(channel()), 0);
            stored.set(std::max(stored.get(), newestSeen.toMSecsSinceEpoch()));
            newestSeenDirty = false;
        }
    }

    // ---- the daily check ----

    qint64 lastTryMs() const { return qMax(lastAttemptMs, lastChecked.isValid() ? lastChecked.toMSecsSinceEpoch() : 0); }
    void armDailyTimer() {
        const qint64 due = lastTryMs() > 0 ? lastTryMs() + DAY_MS : 0;
        const qint64 wait = due - QDateTime::currentMSecsSinceEpoch();
        dailyTimer.start(int(std::clamp<qint64>(wait, 0, std::numeric_limits<int>::max())));
    }
    bool dailyCheckDue() const {
        if (dailyTimer.isActive() || checkRunning || restarting ||
            !(state == State::NotChecked || state == State::UpToDate || state == State::Failed || state == State::Ready)) {
            return false;   // Ready too: the staged update is checked against the feed each day (code read 1, item 1)
        }
        return lastTryMs() == 0 || QDateTime::currentMSecsSinceEpoch() - lastTryMs() >= DAY_MS;
    }

    void runCheck(bool hand) {
        if (!ready || checkRunning || downloading || restarting || state == State::Unavailable ||
            state == State::CannotUpdateHere || state == State::Available || state == State::Downloading) {
            return;
        }
        checkRunning = true;
        rechecking = state == State::Ready;   // Ready stays on screen (Restart to Update stays) while it runs
        byHand = hand;
        lastAttemptMs = QDateTime::currentMSecsSinceEpoch();
        qCInfo(updaterLog) << "check" << (hand ? "(by hand)" : "(daily)") << (rechecking ? "(staged update)" : "") << now();
        if (!rechecking) {
            setState(State::Checking);
        }
        UpdaterFetch::CheckRequest request;
        request.testChannel = testChannel;
        request.runningVersion = BuildInfo::VERSION;
        request.publicKey = windowsKey();
        request.packId = packId();
        request.channel = channel();
        request.newestSeen = newestSeen;   // S4: the value in memory, never only the stored one
        request.byHand = hand;
        job = new UpdaterFetch::Job(q);
        job->onFinished = [this](const UpdaterFetch::Outcome& outcome) { checkDone(outcome); };
        job->startCheck(request);
    }

    void checkDone(const UpdaterFetch::Outcome& outcome) {
        job->deleteLater();
        job = nullptr;
        checkRunning = false;
        const UpdaterFeed::Result& r = outcome.feed;
        if (outcome.failure == UpdaterFetch::Failure::None && r.published.isValid() &&
            (!newestSeen.isValid() || r.published > newestSeen)) {
            newestSeen = r.published;   // S4: in memory now, whatever the verdict
            newestSeenDirty = true;
            writeNewestSeen();          // and stored at once (code read 1, item 2): a crash before the next gate-open
                                        // moment must not let an older signed feed in again. Rare: a newer feed only.
        }
        if (rechecking) {
            rechecking = false;
            return recheckDone(outcome);
        }
        if (outcome.failure != UpdaterFetch::Failure::None) {
            const FailureKind kind = outcome.failure == UpdaterFetch::Failure::Offline ? FailureKind::CheckOffline
                                     : outcome.failure == UpdaterFetch::Failure::Refused ? FailureKind::Refused
                                                                                          : FailureKind::CheckServer;
            qCWarning(updaterLog).noquote() << "check failed:" << int(kind) << outcome.why << now();
            updateVersion.clear();
            notesUrl.clear();
            setState(State::Failed, kind);
            armDailyTimer();
        } else if (r.verdict == UpdaterFeed::Verdict::Update) {
            found = r;
            updateVersion = r.version;
            notesUrl = r.notesUrl;
            markChecked();
            qCInfo(updaterLog) << "found" << updateVersion << now();
            setState(State::Available);   // waits for the gate; startDownload() makes it Downloading
        } else if (r.verdict == UpdaterFeed::Verdict::Refused) {
            qCWarning(updaterLog).noquote() << "the feed didn't pass its safety check:" << r.why << now();
            updateVersion = r.version;
            notesUrl.clear();
            setState(State::Failed, FailureKind::Refused);
            armDailyTimer();
        } else {   // up to date, expired, a stop entry: quiet (security 01:25:43)
            updateVersion.clear();
            notesUrl.clear();
            markChecked();
            qCInfo(updaterLog).noquote() << "up to date:" << r.why << now();
            setState(State::UpToDate);
        }
        writeIfGateOpen();   // the ride fact, read once now
        gateChanged();
    }

    // The daily check while Ready (security's code read 1, item 1): the staged update stays only while the feed still
    // signs that same update. Another update replaces it (a new download, through the gate); a stop entry, an expired
    // feed or no newer version withdraws it; a failed or refused check leaves it (its files passed every check against a
    // feed that passed every check, and are hashed again at the hand-over), and the next try waits a day.
    static bool sameUpdate(const UpdaterFeed::Result& a, const UpdaterFeed::Result& b) {
        if (a.version != b.version || a.package != b.package || a.files.size() != b.files.size()) {
            return false;
        }
        for (int i = 0; i < a.files.size(); ++i) {
            if (a.files[i].name != b.files[i].name || a.files[i].size != b.files[i].size ||
                a.files[i].sha256 != b.files[i].sha256) {
                return false;
            }
        }
        return true;
    }
    void recheckDone(const UpdaterFetch::Outcome& outcome) {
        const UpdaterFeed::Result& r = outcome.feed;
        if (state != State::Ready) {   // (Ready only ends at the quit; kept for safety)
            armDailyTimer();
        } else if (outcome.failure != UpdaterFetch::Failure::None || r.verdict == UpdaterFeed::Verdict::Refused) {
            qCWarning(updaterLog).noquote() << "check while an update is staged: no answer or not passed; the staged"
                                            << updateVersion << "stays:" << (outcome.why.isEmpty() ? r.why : outcome.why)
                                            << now();
            armDailyTimer();
        } else if (r.verdict == UpdaterFeed::Verdict::Update && sameUpdate(r, found)) {
            found.expires = r.expires;   // a re-signed feed may give it longer
            found.published = r.published;
            notesUrl = r.notesUrl;
            markChecked();
            qCInfo(updaterLog) << "the staged update is still the signed one:" << updateVersion << now();
        } else {
            // the staged files go first; the state moves on only once they are gone, so a download (a by-hand one
            // included) never writes into the folder while it is being cleared (security's code read 2, i1). Until
            // then Ready stays: a quit in between hands over nothing usable (the staging hash refuses it)
            const QString where = folder;
            const UpdaterFeed::Result next = r;
            markChecked();
            offMain<bool>([where] { UpdaterWinPlace::clearFolder(where); return true; }, [this, next](const bool&) {
                if (state != State::Ready) {   // the quit came first
                    return;
                }
                if (next.verdict == UpdaterFeed::Verdict::Update) {
                    qCInfo(updaterLog) << "a newer update" << next.version << "replaces the staged" << updateVersion
                                       << now();
                    found = next;
                    updateVersion = next.version;
                    notesUrl = next.notesUrl;
                    byHand = false;
                    setState(State::Available);   // its own download, when the gate is open 60 s
                } else {
                    qCInfo(updaterLog).noquote() << "the staged update" << updateVersion << "was withdrawn:" << next.why
                                                 << now();
                    updateVersion.clear();
                    notesUrl.clear();
                    setState(State::UpToDate);
                }
                writeIfGateOpen();
                gateChanged();
            });
            return;
        }
        writeIfGateOpen();
        gateChanged();
    }

    // ---- the gate ----

    // Every gate edge and every timer that fires comes here: it starts what is due and nothing else. Automatic work
    // (the daily check, a found update's download) waits for the gate open 60 s unbroken (R1, S1); a ride in view when
    // the 60 s end arms them once more. By hand: a found update downloads as soon as nothing loads and no ride is in
    // view. While a download runs, the flag is set here at once on every edge, and the 1 s look covers a ride's start,
    // which is no edge (physics' N-a).
    void gateChanged() {
        writeIfGateOpen();
        if (downloading) {
            lookWhileDownloading();
            return;
        }
        if (state == State::Available) {
            if (loading || (!byHand && !worldShown)) {
                settleTimer.stop();   // the 60 s must be unbroken
            } else if (byHand && gateOpen(true)) {
                startDownload();
            } else if (!settleTimer.isActive()) {
                settleTimer.start(SETTLE_MS);   // the ride fact is read when it fires
            }
            return;
        }
        if (loading || !worldShown) {
            settleTimer.stop();
        } else if (dailyCheckDue() && !settleTimer.isActive()) {
            settleTimer.start(SETTLE_MS);
        }
    }

    void settleFired() {
        writeIfGateOpen();
        if (state == State::Available && !downloading) {
            if (gateOpen(byHand)) {
                startDownload();
            } else if (!loading && (byHand || worldShown)) {
                settleTimer.start(SETTLE_MS);   // a ride is in view: look again in 60 s
            }
            return;
        }
        if (worldShown && !loading && dailyCheckDue()) {
            if (!rideNow()) {
                runCheck(false);
            } else {
                settleTimer.start(SETTLE_MS);
            }
        }
    }

    // ---- the download: the private folder, then each signed file, then the staging ----

    void startDownload() {
        settleTimer.stop();
        downloading = true;
        fileIndex = 0;
        doneBytes = 0;
        totalBytes = 0;
        for (const UpdaterFeed::File& f : found.files) {
            totalBytes += f.size;
        }
        qCInfo(updaterLog) << "download start" << updateVersion << (byHand ? "(by hand)" : "(gate open 60 s)") << now();
        setState(State::Downloading);
        gateLook.start();
        offMain<UpdaterWinPlace::Folder>([] { return UpdaterWinPlace::makePrivateFolder(packId()); },
                                         [this](const UpdaterWinPlace::Folder& f) {
                                             if (!downloading) {
                                                 return;
                                             }
                                             if (!f.ok) {
                                                 return downloadFailed(f.refused ? UpdaterFetch::Failure::Refused
                                                                                 : UpdaterFetch::Failure::NoSpace,
                                                                       QStringLiteral("folder: ") + f.why);
                                             }
                                             folder = f.path;
                                             startFile();
                                         });
    }

    void startFile() {
        UpdaterFetch::DownloadRequest request;
        request.testChannel = testChannel;
        request.runningVersion = BuildInfo::VERSION;
        request.version = found.version;
        request.file = found.files[fileIndex];
        request.folder = folder;
        request.byHand = byHand;
        job = new UpdaterFetch::Job(q);
        job->onProgress = [this](qint64 bytes) { setProgress(doneBytes + bytes); };
        job->onFinished = [this](const UpdaterFetch::Outcome& outcome) { fileDone(outcome); };
        job->setPaused(!gateOpen(byHand));   // the ride fact, read as a download begins; the first byte waits too
        job->startDownload(request);
    }

    void setProgress(qint64 bytes) {
        const int p = totalBytes > 0 ? int(std::min<qint64>(100, bytes * 100 / totalBytes)) : 0;
        if (p != progress) {
            progress = p;
            emit q->progressChanged();
        }
    }

    void lookWhileDownloading() {
        const bool open = gateOpen(byHand);   // the one read of this look
        if (job) {
            job->setPaused(!open);
        }
        if (stageWaiting && open) {
            startStaging();
        }
    }

    void fileDone(const UpdaterFetch::Outcome& outcome) {
        job->deleteLater();
        job = nullptr;
        if (outcome.failure != UpdaterFetch::Failure::None) {
            return downloadFailed(outcome.failure, outcome.why);
        }
        doneBytes += found.files[fileIndex].size;
        setProgress(doneBytes);
        if (++fileIndex < found.files.size()) {
            return startFile();
        }
        stageWaiting = true;   // automatic work: the staging starts when the gate is open
        lookWhileDownloading();
    }

    void startStaging() {
        stageWaiting = false;
        qCInfo(updaterLog) << "verify" << updateVersion << now();
        const QString where = folder;
        const UpdaterFeed::Result what = found;
        offMain<UpdaterWinPlace::Staged>([where, what] { return UpdaterWinPlace::stage(where, what); },
                                         [this](const UpdaterWinPlace::Staged& s) {
                                             if (!downloading) {
                                                 return;
                                             }
                                             if (!s.ok) {
                                                 return downloadFailed(UpdaterFetch::Failure::Refused, s.why);
                                             }
                                             downloading = false;
                                             gateLook.stop();
                                             qCInfo(updaterLog) << "ready" << updateVersion << now();
                                             setState(State::Ready);
                                         });
    }

    void downloadFailed(UpdaterFetch::Failure f, const QString& why) {
        downloading = false;
        stageWaiting = false;
        gateLook.stop();
        const FailureKind kind = f == UpdaterFetch::Failure::Offline   ? FailureKind::DownloadOffline
                                 : f == UpdaterFetch::Failure::Refused ? FailureKind::Refused
                                                                       : FailureKind::DownloadServer;
        if (f == UpdaterFetch::Failure::NoSpace) {
            qCWarning(updaterLog).noquote() << "download failed: no space or can't write:" << why << now();   // own line
        } else {
            qCWarning(updaterLog).noquote() << "download failed:" << int(kind) << why << now();
        }
        if (!folder.isEmpty()) {
            const QString where = folder;
            offMain<bool>([where] { UpdaterWinPlace::clearFolder(where); return true; }, [](const bool&) {});
        }
        setState(State::Failed, kind);   // the next check starts again from byte 0
        armDailyTimer();
    }

    // ---- the quit ----

    // Runs at QCoreApplication::aboutToQuit, which is connected here (the Updater is made among the app's services,
    // before Application's constructor connects its own quit work), so it runs before the app saves its settings for
    // the last time (ApplicationShutdown.cpp, cleanupBeforeQuit). Only a quit that QuitCheck let through gets here.
    void atQuit() {
        quitStarted = true;
        if (job) {   // a check or a file under way: stopped (its half-written file goes with it)
            delete job;
            job = nullptr;
        }
        downloading = false;
        gateLook.stop();
        settleTimer.stop();
        dailyTimer.stop();
        writeNow();   // S4: a write still pending is made now, whatever the gate
        if (state != State::Ready) {
            return;
        }
        // installs at restartToUpdate() (relaunch) or at any other quit. Here, on a thread of its own waited for (the
        // app is quitting; nothing else runs), every check is made and the installer's line prepared; Update.exe itself
        // starts at the very end of the quit, after the settings' last save (ApplicationShutdown.cpp,
        // startPreparedHandOver), since Velopack waits only 60 s for Darkride to end and then applies anyway. Never after
        // the feed's expiry (code read 1, item 1); a staged file or folder that changed is refused (items 4, 6); an
        // install folder this account can't write any more is never handed over (Update.exe would ask for administrator
        // rights: security's read 2, Q4). In those three cases its files are removed.
        using UpdaterWinPlace::HandOver;
        HandOver result = HandOver::NotStarted;
        QString why;
        const QString where = folder;
        const QString place = root;
        const UpdaterFeed::Result what = found;
        const bool relaunch = restarting;
        const bool expired = !found.expires.isValid() || QDateTime::currentDateTimeUtc() > found.expires;
        QThread* thread = QThread::create([&result, &why, place, where, what, relaunch, expired] {
            if (!expired) {
                result = UpdaterWinPlace::prepareHandOver(place, where, packId(), what, relaunch, &why);
            }
            if (expired || result == HandOver::FilesChanged || result == HandOver::CannotWriteHere) {
                UpdaterWinPlace::clearFolder(where);
            }
        });
        thread->start(QThread::LowPriority);
        thread->wait();
        delete thread;
        const char* how = relaunch ? "(restart)" : "(at quit)";
        if (expired) {
            qCWarning(updaterLog) << "the update" << updateVersion << "expired before it installed: not handed over;"
                                  << "its files are removed; the next check finds what is current" << how << now();
            notInstalledSetting.set(QStringLiteral("Expired|") + updateVersion);   // the next start says once why
        } else if (result == HandOver::FilesChanged) {
            qCWarning(updaterLog).noquote() << "the safety check refused the hand-over of" << updateVersion << ":" << why
                                            << "; its files are removed; the next check downloads it again" << how
                                            << now();
            notInstalledSetting.set(QStringLiteral("Refused|") + updateVersion);
        } else if (result == HandOver::CannotWriteHere) {
            // no marker: the next start finds the folder it can't write and says so itself (CannotUpdateHere)
            qCWarning(updaterLog).noquote() << "not handed over:" << why << "(the installer would ask for administrator"
                                            << "rights); the update" << updateVersion << "is removed" << how << now();
        } else if (result == HandOver::NotStarted) {
            qCWarning(updaterLog).noquote() << "the installer can't be prepared:" << why << "; the update"
                                            << updateVersion << "didn't install; the next check downloads it again"
                                            << how << now();
            pendingInstallSetting.set(updateVersion);   // the next start says it didn't install (InstallFailed)
        } else {
            qCInfo(updaterLog).noquote() << "the installer's checks passed for" << updateVersion << ":" << why
                                         << "; it starts at the very end of the quit" << how << now();
            pendingInstallSetting.set(updateVersion);   // the next start checks that it installed
        }
    }
};

Updater::Updater() : _d(new Private) {
    _d->q = this;
    _d->testChannel = testChannelSetting.get();   // the one setting read here (MUST (f), performance's N2)
    _d->dailyTimer.setSingleShot(true);
    _d->settleTimer.setSingleShot(true);
    _d->gateLook.setInterval(GATE_LOOK_MS);
    _d->gateLook.setTimerType(Qt::VeryCoarseTimer);
    QObject::connect(&_d->dailyTimer, &QTimer::timeout, this, [this] { _d->gateChanged(); });
    QObject::connect(&_d->settleTimer, &QTimer::timeout, this, [this] { _d->settleFired(); });
    QObject::connect(&_d->gateLook, &QTimer::timeout, this, [this] {
        _d->writeIfGateOpen();
        _d->lookWhileDownloading();
    });
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { _d->atQuit(); });
}

Updater::~Updater() {
    delete _d->job;   // normally gone at the quit already
    for (const QPointer<QThread>& thread : _d->helpers) {
        if (thread) {
            thread->wait();
        }
    }
    delete _d;
}

void Updater::start() {
    if (_d->started) {
        return;
    }
    _d->started = true;
    // a stored time later than now (a clock set back, or an edited setting) would hold the daily check until then: read
    // as never checked (security's code read 1, item 3)
    const qint64 last = lastCheckedSetting.get();
    if (last > 0 && last <= QDateTime::currentMSecsSinceEpoch()) {
        _d->lastChecked = QDateTime::fromMSecsSinceEpoch(last, QTimeZone::UTC);
    } else if (last > 0) {
        qCInfo(updaterLog) << "a stored last check later than now was ignored";
    }
    const qint64 seen = Setting::Handle<qint64>(newestSeenKey(_d->channel()), 0).get();
    if (seen > 0) {
        _d->newestSeen = QDateTime::fromMSecsSinceEpoch(seen, QTimeZone::UTC);
    }
    const QString exe = QCoreApplication::applicationFilePath();
    // the last run handed an update to the installer: its staged package (as big as the app) isn't needed any more,
    // installed or not (Ready never lasts across starts), so it goes first, before any check can start a download
    const bool handedOver = !pendingInstallSetting.get().isEmpty();
    _d->offMain<UpdaterWinPlace::InstallPlace>(
        [exe, handedOver] {
            if (handedOver) {
                UpdaterWinPlace::clearPrivateFolder(packId());
            }
            return UpdaterWinPlace::findInstallPlace(exe);
        },
        [this](const UpdaterWinPlace::InstallPlace& place) {
            if (place.place != UpdaterWinPlace::Place::CanUpdate) {
                // the kind only, never the path (security's n1)
                _d->cannotWriteHere = place.place == UpdaterWinPlace::Place::NoWriteAccess;
                qCInfo(updaterLog) << "can't update from here:"
                                   << (_d->cannotWriteHere ? "a folder this account can't write"
                                                           : "not an installed Darkride (a copied folder, a zip, a build)");
                _d->setState(State::CannotUpdateHere);
                return;
            }
            _d->root = place.root;
            _d->ready = true;
            // the last run handed an update to the installer: did it install?
            const QString pending = pendingInstallSetting.get();
            if (!pending.isEmpty()) {
                pendingInstallSetting.remove();
                if (UpdaterCommon::versionLess(BuildInfo::VERSION, pending)) {
                    _d->updateVersion = pending;
                    _d->setState(State::Failed, FailureKind::InstallFailed);
                    qCWarning(updaterLog) << "the update to" << pending << "didn't install; still" << BuildInfo::VERSION;
                }
            }
            // the last quit refused to hand a staged update over: said once, here (security's read 2, Q2). The value is
            // read as data: a kind this code wrote and a plain version, else it is dropped unshown
            const QString refused = notInstalledSetting.get();
            if (!refused.isEmpty()) {
                notInstalledSetting.remove();
                const QString kind = refused.section(QLatin1Char('|'), 0, 0);
                const QString version = refused.section(QLatin1Char('|'), 1);
                static const QRegularExpression plainVersion(QStringLiteral("^[0-9]{1,4}(\\.[0-9]{1,6}){1,3}$"));
                if ((kind == QLatin1String("Expired") || kind == QLatin1String("Refused")) &&
                    plainVersion.match(version).hasMatch() && _d->state != State::Failed) {
                    _d->updateVersion = version;
                    _d->setState(State::Failed, kind == QLatin1String("Expired") ? FailureKind::Expired : FailureKind::Refused);
                    qCInfo(updaterLog) << "the last quit didn't install" << version << "(" << kind << ")";
                }
            }
            qCInfo(updaterLog) << "started" << BuildInfo::VERSION << (_d->testChannel ? "(test feed)" : "");
            _d->armDailyTimer();
            _d->gateChanged();
        });
}

void Updater::check(bool byHand) {
    _d->runCheck(byHand);
}

// Ready only. First the staged update is checked off the main thread (security's read 2, Q2): not past its feed's
// expiry, its files unchanged (a full hash, 1-3 s). Passed: the restart is marked and restartApproved() asks editor-ui's
// helper (SoftwareUpdate) for the app's normal quit, through QuitCheck, which may still keep Darkride open
// (quitWasCancelled); the hand-over happens at the quit itself (atQuit). Refused: its files are removed, Failed (Expired
// or Refused) says why in one line, and Darkride stays open; nothing is ever shown as up to date.
void Updater::restartToUpdate() {
    if (_d->state != State::Ready || _d->restarting || _d->prechecking) {
        return;
    }
    _d->prechecking = true;
    qCInfo(updaterLog) << "restart to update" << _d->updateVersion << ": checking the staged update first" << now();
    const QString where = _d->folder;
    const UpdaterFeed::Result what = _d->found;
    _d->offMain<QString>(
        [where, what] {
            if (!what.expires.isValid() || QDateTime::currentDateTimeUtc() > what.expires) {
                return QStringLiteral("Expired");
            }
            QString why;
            return UpdaterWinPlace::stagedFilesUnchanged(where, what, &why) ? QString() : QStringLiteral("Refused: ") + why;
        },
        [this](const QString& refused) {
            _d->prechecking = false;
            if (_d->quitStarted || _d->state != State::Ready) {   // the quit, or a check that replaced the update, came first
                return;
            }
            const bool expired = !_d->found.expires.isValid() || QDateTime::currentDateTimeUtc() > _d->found.expires;
            if (refused.isEmpty() && !expired) {
                _d->restarting = true;
                qCInfo(updaterLog) << "the staged update" << _d->updateVersion << "still checks: asking the quit" << now();
                emit restartApproved();
                return;
            }
            const bool isExpired = expired || refused == QLatin1String("Expired");
            qCWarning(updaterLog).noquote() << "restart to update" << _d->updateVersion << "refused:"
                                            << (isExpired ? QStringLiteral("past its feed's expiry") : refused)
                                            << "; its files are removed; Darkride stays open" << now();
            const QString where = _d->folder;
            _d->offMain<bool>([where] { UpdaterWinPlace::clearFolder(where); return true; }, [](const bool&) {});
            _d->setState(State::Failed, isExpired ? FailureKind::Expired : FailureKind::Refused);
            _d->armDailyTimer();
        });
}

bool Updater::quitsByItself() const {
    return false;   // the caller asks for the quit (SoftwareUpdate, through QuitCheck)
}

void Updater::quitWasCancelled() {
    if (!_d->restarting) {
        return;
    }
    _d->restarting = false;
    qCInfo(updaterLog) << "restart cancelled at the quit check" << now();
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

#endif // DARKRIDE_UPDATER_VELOPACK
