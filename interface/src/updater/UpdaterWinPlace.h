//
//  UpdaterWinPlace.h
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The Windows updater's file side (1.1.5.3): where Darkride is installed, the private folder a download goes into,
// the checks of the staged package, and the hand-over to Velopack. Every function here blocks on files: UpdaterWin.cpp
// calls each one on a low-priority thread of its own, never on the main thread (physics' T3). No path is ever logged
// (a folder under the home folder names the person's account; security's n1).

#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include "UpdaterFeed.h"

namespace UpdaterWinPlace {

enum class Place {
    CanUpdate,      // Velopack's layout, and this account can write it
    NotInstalled,   // not Velopack's layout: a copied folder, a zip, a build tree (Settings: "can't update here")
    NoWriteAccess   // the layout is right, but this account can't write the install folder (#514's kind)
};

struct InstallPlace {
    Place place { Place::NotInstalled };
    QString root;   // the install folder (holds Update.exe and current\), when the layout is right
};

// Velopack's layout: this program is <root>\current\Darkride.exe and <root>\Update.exe is a plain file beside current.
// Write access is tested as rootWritable() tests it.
InstallPlace findInstallPlace(const QString& exePath);

// True when this account can make and remove one empty file in root: Velopack's own test. Where it fails, Update.exe
// would start itself again as administrator (a UAC prompt), so the hand-over never happens there (security's read 2, Q4).
bool rootWritable(const QString& root);

struct Folder {
    bool ok { false };
    bool refused { false };   // a reparse point on the way, a descriptor that can't be made owner-only again, or
                              // something inside that can't be removed: Refused
    QString path;
    QString why;              // for the log line only, never a path; where the person can act, it says what to do
};

// %LOCALAPPDATA%\<packId>\updates (Darkride's, or DarkrideLab's in a lab build; UpdaterFeed::packIdOk; never %TEMP%),
// made with an owner-only protected DACL given at CreateDirectory
// (O:<user>D:P(A;OICI;FA;;;<user>)), read back and compared whole; no folder from LocalAppData down may be a reparse
// point, each looked at without following it (security's S2). Leftovers in it are removed: plain files, links (never
// what they name) and empty folders. An existing folder this account owns whose descriptor isn't the owner-only one (a
// profile restore) is emptied, given the owner-only descriptor again through a handle opened without following links,
// and read back (security's code read 1, item 5); a folder owned by another account, or a non-empty folder inside, is
// refused with a line that says what to do. A package id packIdOk refuses is Refused.
Folder makePrivateFolder(const QString& packId);

// Removes the plain files in the private folder (never through a link); the folder stays.
void clearFolder(const QString& folder);

// At the start after a hand-over: the staged package (as big as the app) isn't needed any more, installed or not, so
// the private folder is emptied as clearFolder empties it, if it is there and no folder on the way is a reparse point.
void clearPrivateFolder(const QString& packId);

struct Staged {
    bool ok { false };
    QString why;   // the check that decided, for the log line only
};

// After both files were downloaded and verified (UpdaterFetch): the folder holds exactly those two files and nothing
// else; releases.win.json lists exactly ONE full package, that file name, with the signed package version, size and
// SHA-256; the package's own manifest (its .nuspec) says the signed package version (security's M5; windowsLab 07:44:
// Velopack never compares these itself) and names no runtime to install first: Update.exe would download and run those
// installers itself, from a source nothing of ours checks (security's read 2, Q4; windowsLab's facts 4). Deltas never
// come into it: the folder holds no other package.
Staged stage(const QString& folder, const UpdaterFeed::Result& found);

// Velopack's releases.win.json read on its own (unit-tested on the Mac): true only when it lists exactly one asset,
// of type Full, named nupkgName, with version package, size and SHA-256 (hex, any case) as signed.
bool releasesListMatches(const QByteArray& json, const QString& nupkgName, const QString& package, qint64 size,
                         const QByteArray& sha256, QString* why);

// Both staged files hashed again, each its signed size and SHA-256 (security's M5: Ready can last days). Unit-tested on
// the Mac. false: why says which file changed (its kind, never a path).
bool stagedFilesUnchanged(const QString& folder, const UpdaterFeed::Result& found, QString* why);

enum class HandOver {
    Prepared,         // every check passed: Update.exe starts at the very end of the quit (startPreparedHandOver)
    FilesChanged,     // a staged file, or its private folder, isn't what was checked: nothing prepared; the caller
                      // clears the folder (code read 1, items 4 and 6)
    CannotWriteHere,  // this account can't write the install folder any more: Update.exe would ask for administrator
                      // rights, so nothing is prepared; the caller clears the folder (security's read 2, Q4)
    NotStarted        // nothing prepared for another reason (Update.exe gone, not Windows): the update didn't install
};

// The hand-over's checks, at the app's quit (aboutToQuit, the Updater still alive), on a thread of its own: the install
// folder still writable by this account; the private folder and both staged files opened with no write or delete
// sharing, kept open until the process ends, so nothing can change them from here on while Darkride runs; then the
// private folder looked at again (no reparse point, the owner-only descriptor) and both files hashed again (security's
// M5, code read 1 items 4 and 6). Passed: Velopack's command line is made and kept for startPreparedHandOver(). Its
// arguments are compiled constants, this process's id and the staged package's path; nothing from the feed reaches it
// (security's M6, S6). packId: the build's package id, which names the private folder. why: the check that decided, for
// the log line only, never a path.
HandOver prepareHandOver(const QString& root, const QString& folder, const QString& packId,
                         const UpdaterFeed::Result& found, bool relaunch, QString* why);

// At the very end of the quit (ApplicationShutdown.cpp: after the settings' last save, right before the process ends):
// starts what prepareHandOver() made: <root>\Update.exe by its full path (never a search, never a shell), in <root> (not
// current\, which Velopack renames), with 'apply --silent --waitPid <this process> --package "<staged package>"' and
// '--norestart' unless relaunch. Velopack waits for this process to end (60 s at most; then it applies anyway), so it
// is started as late as possible. It is started outside any job Darkride was started in (CREATE_BREAKAWAY_FROM_JOB:
// a launcher's job may end its processes when the launcher closes), and inside it only when that job doesn't allow
// leaving it (one retry, on ERROR_ACCESS_DENIED). why says which, for the log. false with why when nothing was
// prepared (why empty) or it didn't start.
bool startPreparedHandOver(QString* why);

} // namespace UpdaterWinPlace
