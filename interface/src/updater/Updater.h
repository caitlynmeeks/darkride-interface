//
//  Updater.h
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The app's software updater (1.1.5.3): one object the Settings section reads and drives.
//
// Behind it: Sparkle 2 on the Mac (UpdaterMac.mm, a custom user driver, so Sparkle never shows a window of its own;
// Sparkle's own scheduled and launch checks OFF: this object's gate decides when a check runs) and
// Velopack on Windows (UpdaterWin.cpp: our own fetch and checks, then Velopack applies a local folder of verified files).
// Every other build (Linux, developer and PR builds) gets the stub (UpdaterNone.cpp): state Unavailable, no timer, no
// network, no cost.
//
// Who may reach it (security's MUST (g)): only the Settings dock's own context (QmlDock::setContextObject in Panels.cpp)
// and C++. Never a shared QML root context, a script engine global (QtScript or the WebAssembly guest) or a web channel.
// The bars' dot gets the plain bool from readyChanged(bool), never the object. From QML only check() can be called;
// every other public function is plain C++ (not a slot, not Q_INVOKABLE) on purpose. restartToUpdate() is C++ only, so
// the one path to it is editor-ui's helper, which writes the come-back marker under private/ first (QML can't write
// private/). The Settings code registers the type for QML as uncreatable (enum names only), in editor-ui's UI code.
//
// All signals are sent on the main thread. Nothing here is polled per frame, and no timer runs while it is idle.

#pragma once

#include <functional>

#include <QtCore/QDateTime>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUrl>

#include <DependencyManager.h>

class Updater : public QObject, public Dependency {
    Q_OBJECT
    SINGLETON_DEPENDENCY

    // What the status line shows. See State below.
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    // Why, when state is Failed. None otherwise.
    Q_PROPERTY(FailureKind failureKind READ failureKind NOTIFY stateChanged)
    // 0-100 while Downloading, else 0. Sent at most once a second (performance's P5).
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)

    // This app's version as people see it, e.g. "1.1.5.3". Never changes while the app runs.
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    // True when this app reads the test feed (a hidden key under private/, read once at start; security's MUST (f);
    // never a key a script can write). The version line then says "Darkride 1.1.5.3 · test updates" (mary's words).
    // Never changes while the app runs.
    Q_PROPERTY(bool testChannel READ testChannel CONSTANT)
    // #514: true only in CannotUpdateHere when the reason is a folder this account can't write (on the Mac: e.g. a
    // Standard account, and Darkride put in Applications by an administrator). Settings then shows the can't-write line
    // instead of "drag it into Applications", which wouldn't help. False in every other state and on other platforms.
    Q_PROPERTY(bool cannotWriteHere READ cannotWriteHere NOTIFY stateChanged)

    // The version the current state is about, e.g. "1.1.5.4": the one found, downloading, ready, refused or that failed
    // to download or install. Empty when there is none, or when the feed gave none (mary's words without a version).
    Q_PROPERTY(QString updateVersion READ updateVersion NOTIFY stateChanged)
    // The update's notes. Only an https link on our own hosts (darkride.ai, updates.darkride.ai, our GitHub releases);
    // anything else is dropped here and this is empty (security's MUST (e)). Show "What's New" only when not empty.
    Q_PROPERTY(QUrl notesUrl READ notesUrl NOTIFY stateChanged)
    // When the last check finished with an answer (up to date, or an update found). Invalid before the first one.
    // Kept across starts. The status line turns it into mary's time words.
    Q_PROPERTY(QDateTime lastChecked READ lastChecked NOTIFY stateChanged)

public:
    enum class State {
        Unavailable,      // this build doesn't update itself (Linux, developer and PR builds): show the version only
        CannotUpdateHere, // set at start, before any check: Mac run from the disk image or translocated (still in
                          // Downloads); Windows exe not in its Velopack install (a copied folder, a zip, a test copy).
                          // check() does nothing; nothing downloads.
        NotChecked,       // no check yet in this run and none on record
        Checking,
        UpToDate,         // also after a signed stop entry, an expired feed (quiet; security 01:25:43), and a feed whose
                          // version isn't higher than this one: equal, or our own rollback (security's M1, 02:17:48)
        Available,        // an update was found (updateVersion) and waits for the gate below before its download starts
                          // (automatic: a shown world settled 60 s, nothing loading, no ride in view; by hand: nothing
                          // loading, no ride). check() does nothing. Becomes Downloading when the download really
                          // starts (mary's wait line, her draft 5).
        Downloading,      // see progress
        Ready,            // installs at restartToUpdate() or at the next quit
        Failed            // see failureKind
    };
    Q_ENUM(State)

    enum class FailureKind {
        None,
        CheckOffline,     // "Couldn't check for updates: no internet connection."
        CheckServer,      // "...: Darkride's update server didn't answer." (any answer we can't use: 5xx, 404, timeout)
        DownloadOffline,  // "Couldn't download Darkride <updateVersion>: no internet connection."
        DownloadServer,   // "Couldn't download Darkride <updateVersion>: Darkride's update server didn't answer."
        Refused,          // "Couldn't install Darkride <updateVersion>: it didn't pass its safety check, ..." (bad
                          // signature or hash, an older feed than one seen before, a feed for another channel, a
                          // package whose own version isn't the signed one, a file the feed doesn't name, a redirect
                          // to another host). Never shown as up to date. The log line says which check.
        InstallFailed,    // "Couldn't install Darkride <updateVersion>, so nothing changed. Darkride will try again
                          // by itself." Set at start when the last
                          // run quit with <updateVersion> ready and this run is still older; or when restartToUpdate()
                          // can't hand over to the installer.
        Expired           // Windows: the staged update passed its signed feed's expiry before it could install, so
                          // nothing changed and its files are removed; Check for Updates gets the current one (mary's
                          // line). Set by restartToUpdate()'s check, or at the next start after a quit that refused it.
                          // Kept last so the values before it keep their numbers.
    };
    Q_ENUM(FailureKind)

    // From QML (the Settings section) and C++.

    // Check now. byHand = the person pressed Check for Updates: the check (one small file) runs at once, even when the
    // daily check isn't due and no world is shown; a download it starts isn't held to the 1 MB/s cap (P4) but still waits
    // while a load or a ride is under way (the gate below). Does nothing in Unavailable, CannotUpdateHere, Checking,
    // Available, Downloading or Ready. byHand = false is for tests; the daily check is the Updater's own.
    Q_INVOKABLE void check(bool byHand);

    // C++ only.

    // Ready only: quit through the app's normal quit (the shutdown order, P9) and let the installer put the new version in
    // place and open it. Called only by editor-ui's helper. Does nothing in any other state. On Windows it first checks,
    // off the main thread, that the staged update is still good (not past its feed's expiry, its files unchanged):
    // restartApproved() then, and the helper writes the come-back marker (D5) and asks the quit; or Failed (Expired or
    // Refused) with its files removed, and Darkride stays open. On the Mac it marks the restart at once.
    void restartToUpdate();

    // True where restartToUpdate() itself makes the app quit (macOS: Sparkle sends the app a quit event, which QuitCheck
    // asks about as the Dock's Quit); false where the caller must ask for the quit (Windows: restartToUpdate() only
    // marks the restart, and the hand-over to the installer happens at the quit itself). editor-ui's SoftwareUpdate
    // reads it, so it never needs to know which updater it has.
    bool quitsByItself() const;

    // Called by the app's quit check (QuitCheck) when the person keeps Darkride open at its unsaved-work question
    // (Cancel). If a restartToUpdate() was under way, the update stays Ready and restartCancelled() is sent; a later
    // restartToUpdate() asks the installer again. Does nothing otherwise.
    void quitWasCancelled();

    State state() const;
    FailureKind failureKind() const;
    int progress() const;
    QString currentVersion() const;
    bool testChannel() const;
    bool cannotWriteHere() const;
    QString updateVersion() const;
    QUrl notesUrl() const;
    QDateTime lastChecked() const;

    // performance's P1 gate (its terms of 01:29 12-06). Three facts from Application, none read per frame:
    //   setWorldShown / setLoading: the edges the app already has, set in the ApplicationStartup.cpp world-shown lambda
    //     (physicsEnabledChanged false/true) and at the arrival's begin; loading clears when the world shows or the
    //     arrival is given up. DomainSession.cpp is untouched.
    //   setRidingSource: handed over once at start, in ApplicationStartup.cpp beside the pipeline build-ahead's hand-over
    //     (graphics::startBuildAhead), as Application::isRideInView (this avatar seated or on a frame or vehicle, a moving
    //     assembly in view in the last second, or another avatar riding in view). That function is FROZEN: the Updater
    //     only calls it, never changes it, and the hand-over line is not in ApplicationFrame.cpp (frozen-files.sh and
    //     physics' word on the commit).
    // When riding is read, ALWAYS on the main thread (physics' T1: isRideInView reads main-thread state; a worker asks
    // through a queued call): (a) once at each moment automatic work would start (the daily check coming due, a download
    // or verify about to begin); (b) on Windows, while a download or verify runs, by one main-thread timer of 1 s or
    // slower that exists only for that time, to pause and resume (T2: never faster); on the Mac only when the 60 s settle
    // timer fires (before the daily check or an automatic download; performance's S1), and for a by-hand update at a
    // gate edge and when it's found (physics' wording, 10:30 12-06); (c) never per frame, no timer while idle.
    // physics' T3 (heavy steps off the main thread at low priority, pausing for a ride): Windows' fetch, verify and unpack
    // pause while a ride is in view. The Mac can't pause Sparkle once its download starts (performance's R2 accepts it):
    // the start waits for the gate open 60 s, and M2 times an unpack that lands inside a ride.
    // Automatic work (the daily check, a download's start, verify, unpack) runs only when the world is shown, nothing is
    // loading and no ride is in view. By-hand work waits only for no load and no ride. The Updater logs each check,
    // download start, pause, resume and verify with a time (P8).
    void setWorldShown(bool shown);
    void setLoading(bool loading);
    void setRidingSource(std::function<bool()> rideInView);

    // Starts the daily timer (or the next gate-open after 24 hours, P6). Called once after the main window is up; no
    // network before it, none at launch (P2).
    void start();

signals:
    void stateChanged();
    void progressChanged();
    // For the bars' dot (security's MUST (g)): true while state is Ready, false otherwise. Sent only when it changes.
    void readyChanged(bool ready);
    // After restartToUpdate(), the quit was cancelled (see quitWasCancelled()): Darkride stays open, still Ready. The
    // Settings section puts Restart to Update back and its helper clears the come-back marker.
    void restartCancelled();
    // Windows: restartToUpdate()'s check passed and the restart is marked; editor-ui's helper asks the quit now
    // (quitsByItself() false). Never sent on the Mac.
    void restartApproved();

protected:
    Updater();
    ~Updater() override;

private:
    struct Private;
    Private* const _d;
};
