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
// Write access is tested by making and removing one empty file in <root>.
InstallPlace findInstallPlace(const QString& exePath);

struct Folder {
    bool ok { false };
    bool refused { false };   // a reparse point on the way, or not exactly the owner-only descriptor: Refused
    QString path;
    QString why;              // for the log line only, never a path
};

// %LOCALAPPDATA%\Darkride\updates (never %TEMP%), made with an owner-only protected DACL given at CreateDirectory
// (O:<user>D:P(A;OICI;FA;;;<user>)), read back and compared whole; no folder from LocalAppData down may be a reparse
// point, each looked at without following it (security's S2). Leftover files in it are removed.
Folder makePrivateFolder();

// Removes the plain files in the private folder (never through a link); the folder stays.
void clearFolder(const QString& folder);

struct Staged {
    bool ok { false };
    QString why;   // the check that decided, for the log line only
};

// After both files were downloaded and verified (UpdaterFetch): the folder holds exactly those two files and nothing
// else; releases.win.json lists exactly ONE full package, that file name, with the signed package version, size and
// SHA-256; the package's own manifest (its .nuspec) says the signed package version (security's M5; windowsLab 07:44:
// Velopack never compares these itself). Deltas never come into it: the folder holds no other package.
Staged stage(const QString& folder, const UpdaterFeed::Result& found);

// Velopack's releases.win.json read on its own (unit-tested on the Mac): true only when it lists exactly one asset,
// of type Full, named nupkgName, with version package, size and SHA-256 (hex, any case) as signed.
bool releasesListMatches(const QByteArray& json, const QString& nupkgName, const QString& package, qint64 size,
                         const QByteArray& sha256, QString* why);

// Both staged files hashed again, each its signed size and SHA-256 (security's M5: Ready can last days). Unit-tested on
// the Mac. false: why says which file changed (its kind, never a path).
bool stagedFilesUnchanged(const QString& folder, const UpdaterFeed::Result& found, QString* why);

enum class HandOver {
    Started,        // Update.exe is running: it applies the package once Darkride has quit
    FilesChanged,   // a staged file isn't what was checked: nothing started; the caller clears the folder (code read 1, item 4)
    NotStarted      // nothing started (Update.exe couldn't start); the update stays staged for the next quit
};

// The hand-over, at the app's quit: stagedFilesUnchanged, then Velopack's Update.exe, started by the full path
// findInstallPlace found (never a search, never a shell), applies the package once Darkride has quit, and opens the new
// version only when relaunch. Its arguments are compiled constants and the staged folder's path; nothing from the feed
// reaches it (security's M6, S6).
HandOver handOver(const QString& root, const QString& folder, const UpdaterFeed::Result& found, bool relaunch);

} // namespace UpdaterWinPlace
