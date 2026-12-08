//
//  UpdaterFeed.h
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The signed Windows update feed (1.1.5.3): reading one feed file and deciding what it means, with no network and no
// files, so the Mac's unit tests (tests/updater-common) run every refusal row. The format and the order of the checks:
// team/release/drafts/updater/WINDOWS-FEED-SPEC.md (draft 3, security's SOUND DESIGN of 02:17:48). Compiled in only
// where CMake sets DARKRIDE_UPDATER_FEED (the Windows app and the test); OpenSSL checks the Ed25519 signature.

#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QUrl>

namespace UpdaterFeed {

inline constexpr qint64 MAX_FEED_BYTES = 256 * 1024;                  // security m4: refused before anything is parsed
inline constexpr qint64 MAX_PACKAGE_BYTES = 2LL * 1024 * 1024 * 1024; // both files together
inline constexpr const char* PLATFORM = "win-x64";

struct File {
    QString name;          // exactly one of the two names format 1 allows (security M3)
    qint64 size { 0 };     // bytes, as signed: a byte past it stops the download
    QByteArray sha256;     // 32 raw bytes
};

enum class Verdict {
    Update,    // all eight checks passed: the Updater's Available state
    UpToDate,  // quiet: the version isn't higher than the running one (equal, or our own rollback; security M1)
    Expired,   // quiet: the feed's expiry has passed (logged; never the safety-check line)
    Stopped,   // quiet: a signed stop entry (the kill switch)
    Refused    // the safety check: Updater::FailureKind::Refused; why says which check
};

struct Result {
    Verdict verdict { Verdict::Refused };
    QString why;           // the check that decided, for the log line only (never shown, never holds a path)
    QDateTime published;   // valid once checks 1-3 passed, whatever came after: store it as this channel's newest seen
                           // (security M2: so a signed stop entry can't be undone by replaying an older feed)
    QDateTime expires;     // valid with published: a found update is never handed over after it (security's code
                           // read 1, item 1: Ready can last days)
    QString version;       // the feed's version and package number, once check 6 read them
    QString package;
    QUrl notesUrl;         // UpdaterCommon::filteredNotesUrl's answer (may be empty)
    QList<File> files;     // Update only: the nupkg first, then releases.win.json
};

// Plain Ed25519 (RFC 8032, no pre-hash): publicKey 32 bytes, signature 64 bytes. An all-zero key is refused here
// (32 zero bytes is a degenerate key some verifiers mishandle; security 02:08:35).
bool verifyEd25519(const QByteArray& publicKey, const QByteArray& message, const QByteArray& signature);

// The Windows install's package id, compiled in (CMake's DARKRIDE_WIN_PACK_ID): "DarkrideApp", or "DarkrideLab" in a
// lab build. Velopack installs into %LOCALAPPDATA%\<id> and names the package <id>-<package>-full.nupkg; the private
// updates folder is %LOCALAPPDATA%\<id>\updates. So a lab build never takes a real feed's package or touches a real
// install's folder. True for 1 to 32 ASCII letters and digits.
bool packIdOk(const QString& packId);

// Reads one feed file. publicKey: the app's built-in key (32 bytes); packId: the package id above (the package's file
// name must be <packId>-<package>-full.nupkg); channel: "stable" or "test"; newestSeen: this channel's newest published
// time seen before (invalid if none); now: the current UTC time; runningVersion: this app's version ("1.1.5.3").
Result readFeed(const QByteArray& feed, const QByteArray& publicKey, const QString& packId, const QString& channel,
                const QDateTime& newestSeen, const QDateTime& now, const QString& runningVersion);

} // namespace UpdaterFeed
